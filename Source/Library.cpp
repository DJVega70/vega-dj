#include <set>
#include "Library.h"
#include "Theme.h"
#include "Quality.h"

namespace
{
    struct LambdaThread : juce::Thread
    {
        LambdaThread (const juce::String& name, std::function<void()> f) : juce::Thread (name), fn (std::move (f)) {}
        void run() override { fn(); }
        std::function<void()> fn;
    };

    juce::String decodeId3Text (const juce::uint8* d, int size)
    {
        if (size <= 1) return {};
        const int enc = d[0];
        ++d; --size;
        if (enc == 0)
        {
            juce::String s;
            for (int i = 0; i < size && d[i] != 0; ++i) s += juce::String::charToString ((juce::juce_wchar) d[i]);
            return s.trim();
        }
        if (enc == 3) return juce::String::fromUTF8 ((const char*) d, size).trim();
        // UTF-16 (with BOM) / UTF-16BE
        bool bigEndian = enc == 2;
        if (enc == 1 && size >= 2)
        {
            bigEndian = d[0] == 0xfe && d[1] == 0xff;
            d += 2; size -= 2;
        }
        juce::String s;
        for (int i = 0; i + 1 < size; i += 2)
        {
            const juce::juce_wchar c = bigEndian ? (juce::juce_wchar) ((d[i] << 8) | d[i + 1]) : (juce::juce_wchar) ((d[i + 1] << 8) | d[i]);
            if (c == 0) break;
            s += juce::String::charToString (c);
        }
        return s.trim();
    }
}

Library::Library()
{
    cache = new juce::DynamicObject();
    auto f = appDataDir().getChildFile ("library.json");
    if (f.existsAsFile())
    {
        auto v = juce::JSON::parse (f);
        if (auto* o = v.getDynamicObject())
        {
            if (auto* c = o->getProperty ("cache").getDynamicObject()) cache = c;
            if (auto* mo = o->getProperty ("meta").getDynamicObject())
                for (auto& kv : mo->getProperties())
                {
                    Meta m;
                    m.title = kv.value["t"].toString(); m.artist = kv.value["a"].toString(); m.album = kv.value["al"].toString();
                    m.year = kv.value["y"].toString(); m.mbid = kv.value["mb"].toString(); m.checked = true;
                    meta[kv.name.toString()] = m;
                }
            if (auto* arr = o->getProperty ("folders").getArray())
                for (auto& p : *arr) folders.add (juce::File (p.toString()));
            if (auto* pls = o->getProperty ("playlists").getArray())
                for (auto& pv : *pls)
                    if (auto* po = pv.getDynamicObject())
                    {
                        Playlist pl;
                        pl.name = po->getProperty ("name").toString();
                        pl.crate = po->getProperty ("crate");
                        if (auto* fl = po->getProperty ("files").getArray())
                            for (auto& fv : *fl) pl.files.push_back (juce::File (fv.toString()));
                        playlists.push_back (std::move (pl));
                    }
        }
    }
    if (folders.isEmpty())
        folders.add (juce::File::getSpecialLocation (juce::File::userMusicDirectory));
    rescan();
}

Library::~Library()
{
    stopFlag.store (true);
    if (scanThread) scanThread->stopThread (3000);
    if (analyseThread) analyseThread->stopThread (5000);
    save();
}

juce::File Library::appDataDir() const { return dataDir(); }

juce::File Library::dataDir()
{
    auto d = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Vega Productions").getChildFile ("DJ");
    d.createDirectory();
    return d;
}

juce::File Library::coverFileFor (const juce::File& f)
{
    return dataDir().getChildFile ("Covers").getChildFile (juce::String::toHexString (f.getFullPathName().hashCode64()) + ".img");
}

void Library::setMeta (const juce::File& f, const Meta& m)
{
    {
        const juce::ScopedLock sl (cacheLock);
        meta[keyFor (f)] = m;
    }
    juce::MessageManager::callAsync ([this, f] { updateTrackInfo (infoFor (f)); });
}

Library::Meta Library::metaFor (const juce::File& f) const
{
    const juce::ScopedLock sl (cacheLock);
    if (auto it = meta.find (keyFor (f)); it != meta.end()) return it->second;
    return {};
}

void Library::applyMeta (const juce::File& f, juce::String& title, juce::String& artist) const
{
    const auto m = metaFor (f);
    if (m.title.isNotEmpty()) title = m.title;
    if (m.artist.isNotEmpty()) artist = m.artist;
}

TrackInfo Library::infoFor (const juce::File& f) const
{
    auto t = infoFromFile (f);
    const auto m = metaFor (f);
    if (m.title.isNotEmpty()) t.title = m.title;
    if (m.artist.isNotEmpty()) t.artist = m.artist;
    if (m.album.isNotEmpty()) t.album = m.album;
    if (m.year.isNotEmpty()) t.year = m.year;
    if (t.album.isEmpty() && f.hasFileExtension ("mp3")) { juce::String a, b; readTags (f, a, b, &t.album); }
    return t;
}

bool Library::isAudioFile (const juce::File& f)
{
    return f.hasFileExtension ("mp3;wav;aif;aiff;flac;ogg;m4a;aac;wma");
}

void Library::addFolder (const juce::File& f)
{
    if (! folders.contains (f)) folders.add (f);
    save();
    rescan();
}

void Library::removeFolder (int i)
{
    folders.remove (i);
    save();
    rescan();
}

void Library::rescan()
{
    if (scanThread) { stopFlag.store (true); scanThread->stopThread (3000); }
    stopFlag.store (false);
    scanning.store (true);
    scanThread = std::make_unique<LambdaThread> ("Vega DJ library scan", [this] { scanThreadBody(); });
    scanThread->startThread();
}

void Library::scanThreadBody()
{
    std::vector<TrackInfo> found;
    std::set<juce::String> seen;   // overlapping music folders: list each file once
    for (auto& folder : folders)
    {
        for (const auto& entry : juce::RangedDirectoryIterator (folder, true, "*", juce::File::findFiles))
        {
            if (stopFlag.load()) { scanning.store (false); return; }
            const auto& f = entry.getFile();
            if (! isAudioFile (f)) continue;
            if (f.getFullPathName().contains ("_Duplicates removed")) continue;   // set aside by the duplicate / import tools
            if (! seen.insert (f.getFullPathName()).second) continue;
            found.push_back (infoFor (f));
            if (found.size() > 50000) break;
        }
    }
    std::sort (found.begin(), found.end(), [] (const TrackInfo& a, const TrackInfo& b)
               { return a.artist.compareNatural (b.artist) < 0 || (a.artist == b.artist && a.title.compareNatural (b.title) < 0); });
    juce::MessageManager::callAsync ([this, found = std::move (found)]() mutable
    {
        tracks = std::move (found);
        scanning.store (false);
        sendChangeMessage();
        if (analyseFormats != nullptr) analyseAll (*analyseFormats);
    });
}

juce::String Library::keyFor (const juce::File& f) const { return f.getFullPathName(); }

juce::String TrackInfo::format() const
{
    auto ext = file.getFileExtension().trimCharactersAtStart (".").toUpperCase();
    if (ext == "AIF") ext = "AIFF";
    if (alac) ext = "ALAC";
    if (lossless() || kbps <= 0) return ext;
    return ext + " " + (vbr ? "~" : "") + juce::String (kbps);
}

bool probeMp3Bitrate (const juce::File& f, int& kbps, bool& vbr, double* seconds, int* sampleRate)
{
    kbps = 0; vbr = false;
    juce::FileInputStream in (f);
    if (! in.openedOk()) return false;
    juce::MemoryBlock head;
    const auto fileSize = f.getSize();
    juce::int64 start = 0;
    uint8_t id3[10];
    if (in.read (id3, 10) == 10 && id3[0] == 'I' && id3[1] == 'D' && id3[2] == '3')
    {
        start = 10 + (((juce::int64) (id3[6] & 0x7f) << 21) | ((id3[7] & 0x7f) << 14) | ((id3[8] & 0x7f) << 7) | (id3[9] & 0x7f));
        if (id3[5] & 0x10) start += 10;   // footer
    }
    in.setPosition (start);
    in.readIntoMemoryBlock (head, 8 * 1024);
    const auto* b = static_cast<const uint8_t*> (head.getData());
    const int n = (int) head.getSize();
    static const int brV1[16] { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 };
    static const int brV2[16] { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0 };
    static const int srV1[3] { 44100, 48000, 32000 };
    auto parse = [&] (int p, int& br, int& sr, int& len, bool& v1, bool& mono)
    {
        if (p + 4 > n || b[p] != 0xFF || (b[p + 1] & 0xE0) != 0xE0) return false;
        const int ver = (b[p + 1] >> 3) & 3, layer = (b[p + 1] >> 1) & 3, bri = b[p + 2] >> 4, sri = (b[p + 2] >> 2) & 3;
        if (ver == 1 || layer != 1 || bri == 0 || bri == 15 || sri == 3) return false;   // Layer III only
        v1 = ver == 3;
        br = (v1 ? brV1 : brV2)[bri];
        sr = srV1[sri] / (v1 ? 1 : (ver == 2 ? 2 : 4));
        len = (v1 ? 144 : 72) * br * 1000 / sr + ((b[p + 2] >> 1) & 1);
        mono = ((b[p + 3] >> 6) & 3) == 3;
        return len > 20;
    };
    for (int p = 0; p + 4 < n; ++p)
    {
        int br, sr, len; bool v1, mono;
        if (! parse (p, br, sr, len, v1, mono)) continue;
        int br2, sr2, len2; bool v12, mono2;
        if (p + len + 4 <= n && ! parse (p + len, br2, sr2, len2, v12, mono2)) continue;   // two frames in a row, or it isn't a header
        const int side = v1 ? (mono ? 17 : 32) : (mono ? 9 : 17);
        const int x = p + 4 + side;
        const int spf = v1 ? 1152 : 576;
        if (sampleRate != nullptr) *sampleRate = sr;
        auto setSecs = [&] (double s) { if (seconds != nullptr) *seconds = s; };
        setSecs ((double) (fileSize - start - p) * 8.0 / (br * 1000.0));
        auto u32 = [&] (int q) { return q + 4 <= n ? ((juce::uint32) b[q] << 24) | ((juce::uint32) b[q + 1] << 16) | ((juce::uint32) b[q + 2] << 8) | b[q + 3] : 0u; };
        if (x + 16 <= n && (std::memcmp (b + x, "Xing", 4) == 0 || std::memcmp (b + x, "Info", 4) == 0))
        {
            const bool isInfo = std::memcmp (b + x, "Info", 4) == 0;   // LAME writes "Info" for CBR files
            const auto flags = u32 (x + 4);
            int q = x + 8;
            juce::uint32 frames = 0, bytes = 0;
            if (flags & 1) { frames = u32 (q); q += 4; }
            if (flags & 2) { bytes = u32 (q); q += 4; }
            if (! isInfo && frames > 0)
            {
                const double secs = (double) frames * spf / sr;
                setSecs (secs);
                const double audioBytes = bytes > 0 ? (double) bytes : (double) (fileSize - start - p);
                kbps = (int) std::lround (audioBytes * 8.0 / secs / 1000.0);
                vbr = true;
                return kbps > 0;
            }
            if (frames > 0) setSecs ((double) frames * spf / sr);
            kbps = br;
            return true;
        }
        const int vb = p + 4 + 32;
        if (vb + 18 <= n && std::memcmp (b + vb, "VBRI", 4) == 0)
        {
            const auto bytes = u32 (vb + 10), frames = u32 (vb + 14);
            if (frames > 0) { setSecs ((double) frames * spf / sr); kbps = (int) std::lround (bytes * 8.0 / ((double) frames * spf / sr) / 1000.0); vbr = true; return kbps > 0; }
        }
        kbps = br;    // plain CBR
        return true;
    }
    return false;
}

TrackInfo Library::infoFromFile (const juce::File& f) const
{
    TrackInfo t;
    t.file = f;
    t.size = f.getSize();
    {
        const juce::ScopedLock sl (cacheLock);
        auto v = cache->getProperty (keyFor (f));
        if (auto* o = v.getDynamicObject())
            if ((juce::int64) o->getProperty ("size") == t.size)
            {
                if (o->hasProperty ("kbps")) { t.kbps = o->getProperty ("kbps"); t.vbr = o->getProperty ("vbr"); t.alac = o->getProperty ("alac"); }
                t.duration = o->getProperty ("dur");
            }
    }
    if (f.hasFileExtension ("mp3"))
    {
        if (t.kbps == 0 && probeMp3Bitrate (f, t.kbps, t.vbr))
        {
            // remember it (read once per file)
            const juce::ScopedLock sl (cacheLock);
            auto cur = cache->getProperty (keyFor (f));
            juce::DynamicObject::Ptr o = cur.getDynamicObject() != nullptr && (juce::int64) cur.getDynamicObject()->getProperty ("size") == t.size
                                             ? cur.getDynamicObject() : new juce::DynamicObject();
            o->setProperty ("size", t.size);
            o->setProperty ("kbps", t.kbps);
            o->setProperty ("vbr", t.vbr);
            cache->setProperty (keyFor (f), juce::var (o.get()));
        }
    }
    else if (f.hasFileExtension ("m4a;mp4;aac"))
    {
        // AAC: read from the file (once), like MP3
        if (t.kbps == 0 && ! t.alac)
        {
            const auto q = quality::probe (f);
            if (q.ok)
            {
                t.kbps = q.lossless ? 0 : q.kbps; t.vbr = q.vbr; t.alac = q.lossless;
                const juce::ScopedLock sl (cacheLock);
                auto cur = cache->getProperty (keyFor (f));
                juce::DynamicObject::Ptr o = cur.getDynamicObject() != nullptr && (juce::int64) cur.getDynamicObject()->getProperty ("size") == t.size
                                                 ? cur.getDynamicObject() : new juce::DynamicObject();
                o->setProperty ("size", t.size); o->setProperty ("kbps", t.kbps); o->setProperty ("vbr", t.vbr); o->setProperty ("alac", t.alac);
                cache->setProperty (keyFor (f), juce::var (o.get()));
            }
        }
    }
    else if (! t.lossless() && t.duration > 1.0)
    {
        // OGG / WMA: average from size and length
        t.kbps = (int) std::lround (t.size * 8.0 / t.duration / 1000.0);
        t.vbr = true;
    }
    {
        const juce::ScopedLock sl (cacheLock);
        auto v = cache->getProperty (keyFor (f));
        if (auto* o = v.getDynamicObject())
        {
            if ((juce::int64) o->getProperty ("size") == t.size)
            {
                t.title = o->getProperty ("title").toString();
                t.artist = o->getProperty ("artist").toString();
                t.bpm = o->getProperty ("bpm");
                t.key = o->getProperty ("key");
                t.duration = o->getProperty ("dur");
                t.colour = o->getProperty ("colour");
                t.rating = o->getProperty ("rating");
                t.energy = o->getProperty ("energy");
                if (t.title.isNotEmpty()) return t;
            }
        }
    }
    readTags (f, t.title, t.artist);
    return t;
}

void Library::readTags (const juce::File& f, juce::String& title, juce::String& artist, juce::String* album)
{
    title = {}; artist = {};
    if (album != nullptr) *album = {};
    if (f.hasFileExtension ("mp3"))
    {
        juce::FileInputStream in (f);
        juce::uint8 h[10];
        if (in.openedOk() && in.read (h, 10) == 10 && h[0] == 'I' && h[1] == 'D' && h[2] == '3')
        {
            const int ver = h[3];
            const int size = (h[6] << 21) | (h[7] << 14) | (h[8] << 7) | h[9];
            juce::HeapBlock<juce::uint8> tag ((size_t) juce::jmin (size, 1 << 20));
            const int got = in.read (tag, juce::jmin (size, 1 << 20));
            int p = 0;
            while (p + 10 < got)
            {
                const char id[5] { (char) tag[p], (char) tag[p + 1], (char) tag[p + 2], (char) tag[p + 3], 0 };
                if (id[0] == 0) break;
                int fs = ver >= 4 ? ((tag[p + 4] << 21) | (tag[p + 5] << 14) | (tag[p + 6] << 7) | tag[p + 7])
                                  : ((tag[p + 4] << 24) | (tag[p + 5] << 16) | (tag[p + 6] << 8) | tag[p + 7]);
                if (fs <= 0 || p + 10 + fs > got) break;
                const juce::String sid (id);
                if (sid == "TIT2") title = decodeId3Text (tag + p + 10, fs);
                else if (sid == "TPE1") artist = decodeId3Text (tag + p + 10, fs);
                else if (sid == "TALB" && album != nullptr) *album = decodeId3Text (tag + p + 10, fs);
                p += 10 + fs;
            }
        }
    }
    if (title.isEmpty())
    {
        auto name = f.getFileNameWithoutExtension();
        if (name.contains (" - ")) { artist = name.upToFirstOccurrenceOf (" - ", false, false).trim(); title = name.fromFirstOccurrenceOf (" - ", false, false).trim(); }
        else title = name;
    }
}

bool Library::applyCache (Track& t)
{
    const juce::ScopedLock sl (cacheLock);
    auto v = cache->getProperty (keyFor (t.file));
    auto* o = v.getDynamicObject();
    if (o == nullptr || (juce::int64) o->getProperty ("size") != t.file.getSize() || ! o->hasProperty ("bpm")) return false;
    t.bpm = o->getProperty ("bpm");
    t.firstBeat = o->getProperty ("grid");
    t.beatMap.clear();
    for (auto& x : juce::StringArray::fromTokens (o->getProperty ("map").toString(), ",", {}))
        if (x.isNotEmpty()) t.beatMap.push_back (x.getDoubleValue());
    t.fluid.store ((bool) o->getProperty ("fluid") && t.beatMap.size() >= 4);
    t.mapShift.store ((int) o->getProperty ("shift"));
    t.key = o->getProperty ("key");
    t.energy = o->getProperty ("energy");
    if (o->getProperty ("title").toString().isNotEmpty()) t.title = o->getProperty ("title").toString();
    t.artist = o->getProperty ("artist").toString();
    if (auto* h = o->getProperty ("hot").getArray())
        for (int i = 0; i < h->size() && i < (int) t.hotCues.size(); ++i) t.hotCues[(size_t) i] = (*h)[i];
    if (auto* m = o->getProperty ("mem").getArray())
        for (auto& x : *m) t.memoryCues.push_back (x);
    return t.bpm > 0;
}

void Library::storeAnalysis (const Track& t)
{
    const juce::ScopedLock sl (cacheLock);
    auto v = cache->getProperty (keyFor (t.file));
    juce::DynamicObject::Ptr o = v.getDynamicObject() != nullptr ? v.getDynamicObject() : new juce::DynamicObject();
    o->setProperty ("size", t.file.getSize());
    o->setProperty ("bpm", t.bpm);
    o->setProperty ("grid", t.firstBeat);
    if (! t.beatMap.empty())
    {
        juce::String m; m.preallocateBytes (t.beatMap.size() * 9);
        for (size_t i = 0; i < t.beatMap.size(); ++i) { if (i) m << ","; m << juce::String (t.beatMap[i], 4); }
        o->setProperty ("map", m);
    }
    else o->removeProperty ("map");
    o->setProperty ("fluid", t.fluid.load());
    o->setProperty ("shift", t.mapShift.load());
    o->setProperty ("key", t.key);
    if (t.energy > 0) o->setProperty ("energy", t.energy);
    o->setProperty ("dur", t.lengthSeconds());
    o->setProperty ("title", t.title);
    o->setProperty ("artist", t.artist);
    cache->setProperty (keyFor (t.file), juce::var (o.get()));
}

void Library::storeCues (const juce::File& f, const std::vector<double>& hot, const std::vector<double>& memory)
{
    const juce::ScopedLock sl (cacheLock);
    auto v = cache->getProperty (keyFor (f));
    auto* o = v.getDynamicObject();
    if (o == nullptr) return;
    juce::Array<juce::var> h, m;
    for (auto x : hot) h.add (x);
    for (auto x : memory) m.add (x);
    o->setProperty ("hot", h);
    o->setProperty ("mem", m);
}

void Library::save()
{
    auto root = new juce::DynamicObject();
    juce::Array<juce::var> fs;
    for (auto& f : folders) fs.add (f.getFullPathName());
    root->setProperty ("folders", fs);
    juce::Array<juce::var> pls;
    for (auto& pl : playlists)
    {
        auto* po = new juce::DynamicObject();
        po->setProperty ("name", pl.name);
        po->setProperty ("crate", pl.crate);
        juce::Array<juce::var> fl;
        for (auto& f : pl.files) fl.add (f.getFullPathName());
        po->setProperty ("files", fl);
        pls.add (juce::var (po));
    }
    root->setProperty ("playlists", pls);
    {
        const juce::ScopedLock sl (cacheLock);
        root->setProperty ("cache", juce::var (cache.get()));
        auto* mo = new juce::DynamicObject();
        for (auto& [k, m] : meta)
        {
            auto* e = new juce::DynamicObject();
            if (m.title.isNotEmpty()) e->setProperty ("t", m.title);
            if (m.artist.isNotEmpty()) e->setProperty ("a", m.artist);
            if (m.album.isNotEmpty()) e->setProperty ("al", m.album);
            if (m.year.isNotEmpty()) e->setProperty ("y", m.year);
            if (m.mbid.isNotEmpty()) e->setProperty ("mb", m.mbid);
            mo->setProperty (k, juce::var (e));
        }
        root->setProperty ("meta", juce::var (mo));
        appDataDir().getChildFile ("library.json").replaceWithText (juce::JSON::toString (juce::var (root), true));
    }
}

void Library::addToHistory (const TrackInfo& t)
{
    history.insert (history.begin(), t);
    if (history.size() > 500) history.pop_back();
    sendChangeMessage();
}

void Library::analyseAll (juce::AudioFormatManager& fm)
{
    if (analyseThread && analyseThread->isThreadRunning()) return;
    std::vector<juce::File> todo;
    for (auto& t : tracks) if (t.bpm <= 0 || t.energy <= 0) todo.push_back (t.file);
    analyseTotal.store ((int) todo.size());
    analysedCount.store (0);
    analyseThread = std::make_unique<LambdaThread> ("Vega DJ analysis", [this, &fm, todo]
    {
        for (auto& f : todo)
        {
            if (stopFlag.load() || analyseThread->threadShouldExit()) return;
            while (pauseAnalysis.load() && ! stopFlag.load() && ! analyseThread->threadShouldExit())
                juce::Thread::sleep (250);
            if (auto t = analysis::decode (f, fm, &stopFlag))
            {
                readTags (f, t->title, t->artist);
                analysis::detectBeats (*t);
                analysis::detectKey (*t);
                analysis::computeEnergy (*t);
                storeAnalysis (*t);
                juce::MessageManager::callAsync ([this, f] { updateTrackInfo (infoFor (f)); });
            }
            analysedCount.fetch_add (1);
        }
        juce::MessageManager::callAsync ([this] { save(); sendChangeMessage(); });
    });
    analyseThread->startThread (juce::Thread::Priority::low);
}

// ---------------------------------------------------------------- tags, playlists, suggestions
void Library::updateTrackInfo (const TrackInfo& info)
{
    for (auto& x : tracks) if (x.file == info.file) { x = info; break; }
    for (auto& x : history) if (x.file == info.file) { x = info; }
    sendChangeMessage();
}

static void setCacheProp (juce::DynamicObject::Ptr& cache, juce::CriticalSection& lock, const juce::String& key, const juce::File& f,
                          const juce::Identifier& prop, const juce::var& v)
{
    const juce::ScopedLock sl (lock);
    auto cur = cache->getProperty (key);
    juce::DynamicObject::Ptr o = cur.getDynamicObject() != nullptr ? cur.getDynamicObject() : new juce::DynamicObject();
    if (! o->hasProperty ("size")) o->setProperty ("size", f.getSize());
    o->setProperty (prop, v);
    cache->setProperty (key, juce::var (o.get()));
}

void Library::setColour (const juce::File& f, int c)
{
    setCacheProp (cache, cacheLock, keyFor (f), f, "colour", c);
    for (auto& x : tracks) if (x.file == f) x.colour = c;
    for (auto& x : history) if (x.file == f) x.colour = c;
    save();
    sendChangeMessage();
}

void Library::setRating (const juce::File& f, int r)
{
    setCacheProp (cache, cacheLock, keyFor (f), f, "rating", r);
    for (auto& x : tracks) if (x.file == f) x.rating = r;
    for (auto& x : history) if (x.file == f) x.rating = r;
    save();
    sendChangeMessage();
}

int Library::createPlaylist (const juce::String& name, bool crate)
{
    playlists.push_back ({ name, crate, {} });
    save();
    sendChangeMessage();
    return (int) playlists.size() - 1;
}

void Library::deletePlaylist (int i)
{
    if (i < 0 || i >= (int) playlists.size()) return;
    playlists.erase (playlists.begin() + i);
    save();
    sendChangeMessage();
}

void Library::renamePlaylist (int i, const juce::String& n)
{
    if (i < 0 || i >= (int) playlists.size()) return;
    playlists[(size_t) i].name = n;
    save();
    sendChangeMessage();
}

void Library::addToPlaylist (int i, const juce::Array<juce::File>& files)
{
    if (i < 0 || i >= (int) playlists.size()) return;
    auto& pl = playlists[(size_t) i];
    for (auto& f : files)
        if (std::find (pl.files.begin(), pl.files.end(), f) == pl.files.end()) pl.files.push_back (f);
    save();
    sendChangeMessage();
}

void Library::removeFromPlaylist (int i, const juce::Array<juce::File>& files)
{
    if (i < 0 || i >= (int) playlists.size()) return;
    auto& v = playlists[(size_t) i].files;
    v.erase (std::remove_if (v.begin(), v.end(), [&files] (const juce::File& f) { return files.contains (f); }), v.end());
    save();
    sendChangeMessage();
}

std::vector<Library::Suggestion> Library::suggest (double bpm, int key, int energy, const juce::File& exclude, int max) const
{
    std::vector<Suggestion> out;
    if (bpm <= 0) return out;
    auto camelotNum = [] (int k) { return k < 0 ? 0 : analysis::camelot (k).getIntValue(); };
    const int myNum = camelotNum (key);
    const bool myMinor = key >= 12;
    for (auto& t : tracks)
    {
        if (t.file == exclude || t.bpm <= 0) continue;
        // tempo: closest of x1, x2, /2
        double best = 1e9;
        for (double m : { 1.0, 2.0, 0.5 }) best = juce::jmin (best, std::abs (t.bpm * m - bpm) / bpm * 100.0);
        if (best > 6.0) continue;
        double score = 40.0 * (1.0 - best / 6.0);
        juce::String why = juce::String (best, 1) + "% BPM";
        // harmonic: same key, +/-1 on the wheel, or relative major/minor
        if (key >= 0 && t.key >= 0)
        {
            const int n = camelotNum (t.key);
            const bool minor = t.key >= 12;
            const int d = juce::jmin ((n - myNum + 12) % 12, (myNum - n + 12) % 12);
            if (n == myNum && minor == myMinor) { score += 40; why += ", same key"; }
            else if (d == 1 && minor == myMinor) { score += 32; why += ", key +/-1"; }
            else if (n == myNum) { score += 28; why += ", relative key"; }
            else if (d == 1) { score += 18; why += ", diagonal key"; }
            else if (d == 2 && minor == myMinor) { score += 10; why += ", +2 energy boost"; }
            else { score -= 10; why += ", key clash"; }
        }
        if (energy > 0 && t.energy > 0)
        {
            const int de = std::abs (t.energy - energy);
            score += 15.0 - de * 4.0;
            if (t.energy > energy) why += ", energy up";
            else if (t.energy < energy) why += ", energy down";
        }
        score += t.rating * 2.0;
        bool played = false;
        for (auto& h : history) if (h.file == t.file) { played = true; break; }
        if (played) score -= 30;
        out.push_back ({ t, score, why });
    }
    std::sort (out.begin(), out.end(), [] (const Suggestion& a, const Suggestion& b) { return a.score > b.score; });
    if ((int) out.size() > max) out.resize ((size_t) max);
    return out;
}

// ---------------------------------------------------------------- artwork
namespace
{
    juce::uint32 be32 (const juce::uint8* p) { return ((juce::uint32) p[0] << 24) | ((juce::uint32) p[1] << 16) | ((juce::uint32) p[2] << 8) | p[3]; }

    juce::Image fromBytes (const juce::uint8* d, size_t n)
    {
        if (n < 16) return {};
        return juce::ImageFileFormat::loadFrom (d, n);
    }
}

void ArtworkCache::forget (const juce::File& f)
{
    const auto prefix = f.getFullPathName() + "|";
    for (auto it = cache.begin(); it != cache.end();)
        it = it->first.startsWith (prefix) ? cache.erase (it) : std::next (it);
}

juce::Image ArtworkCache::load (const juce::File& f)
{
    if (const auto cover = Library::coverFileFor (f); cover.existsAsFile())   // looked up (TOOLS > Fix artist, album and cover)
        if (auto img = juce::ImageFileFormat::loadFrom (cover); img.isValid()) return img;
    if (f.hasFileExtension ("mp3"))
    {
        juce::FileInputStream in (f);
        juce::uint8 h[10];
        if (in.openedOk() && in.read (h, 10) == 10 && h[0] == 'I' && h[1] == 'D' && h[2] == '3' && h[3] >= 3)
        {
            const int ver = h[3];
            const int size = juce::jmin ((h[6] << 21) | (h[7] << 14) | (h[8] << 7) | h[9], 16 << 20);
            juce::HeapBlock<juce::uint8> tag ((size_t) size + 16, true);
            const int got = in.read (tag, size);
            int p = 0;
            while (p + 10 < got)
            {
                if (tag[p] == 0) break;
                const juce::String id ((const char*) tag.get() + p, 4);
                const int fs = ver >= 4 ? (int) ((tag[p + 4] << 21) | (tag[p + 5] << 14) | (tag[p + 6] << 7) | tag[p + 7]) : (int) be32 (tag + p + 4);
                if (fs <= 0 || p + 10 + fs > got) break;
                if (id == "APIC")
                {
                    const juce::uint8* d = tag + p + 10;
                    const int enc = d[0];
                    int q = 1;
                    while (q < fs && d[q] != 0) ++q;                 // MIME
                    q += 2;                                          // null + picture type
                    if (enc == 1 || enc == 2) { while (q + 1 < fs && ! (d[q] == 0 && d[q + 1] == 0)) q += 2; q += 2; }
                    else { while (q < fs && d[q] != 0) ++q; ++q; }   // description
                    if (q < fs)
                        if (auto img = fromBytes (d + q, (size_t) (fs - q)); img.isValid()) return img;
                }
                p += 10 + fs;
            }
        }
    }
    else if (f.hasFileExtension ("flac"))
    {
        juce::FileInputStream in (f);
        juce::uint8 h[4];
        if (in.openedOk() && in.read (h, 4) == 4 && h[0] == 'f' && h[1] == 'L' && h[2] == 'a' && h[3] == 'C')
        {
            for (int guard = 0; guard < 64; ++guard)
            {
                juce::uint8 bh[4];
                if (in.read (bh, 4) != 4) break;
                const bool last = (bh[0] & 0x80) != 0;
                const int type = bh[0] & 0x7f;
                const int len = (bh[1] << 16) | (bh[2] << 8) | bh[3];
                if (type == 6 && len > 32 && len < (32 << 20))
                {
                    juce::HeapBlock<juce::uint8> b ((size_t) len);
                    if (in.read (b, len) != len) break;
                    size_t q = 4;
                    const auto mimeLen = be32 (b + q); q += 4 + mimeLen;
                    const auto descLen = be32 (b + q); q += 4 + descLen;
                    q += 16;
                    const auto dataLen = be32 (b + q); q += 4;
                    if (q + dataLen <= (size_t) len)
                        if (auto img = fromBytes (b + q, dataLen); img.isValid()) return img;
                    break;
                }
                in.skipNextBytes (len);
                if (last) break;
            }
        }
    }
    for (auto name : { "cover.jpg", "folder.jpg", "front.jpg", "cover.png", "folder.png", "Cover.jpg", "Folder.jpg" })
    {
        auto c = f.getParentDirectory().getChildFile (name);
        if (c.existsAsFile())
            if (auto img = juce::ImageFileFormat::loadFrom (c); img.isValid()) return img;
    }
    return {};
}

ArtworkCache::ArtworkCache() : juce::Thread ("Vega DJ artwork") { startThread (juce::Thread::Priority::low); }
ArtworkCache::~ArtworkCache() { alive->store (false); signalThreadShouldExit(); wake.signal(); stopThread (3000); }

juce::Image ArtworkCache::get (const juce::File& f, int size)
{
    const auto key = f.getFullPathName() + "|" + juce::String (size);
    if (auto it = cache.find (key); it != cache.end()) return it->second;
    {
        const juce::ScopedLock sl (qLock);
        if (queued.insert (key).second)
        {
            queue.push_front ({ f, size });
            // scrolled past: drop the oldest requests
            while (queue.size() > 48) { queued.erase (queue.back().first.getFullPathName() + "|" + juce::String (queue.back().second)); queue.pop_back(); }
        }
    }
    wake.signal();
    return {};
}

void ArtworkCache::run()
{
    while (! threadShouldExit())
    {
        std::pair<juce::File, int> job;
        {
            const juce::ScopedLock sl (qLock);
            if (! queue.empty()) { job = queue.front(); queue.pop_front(); }
        }
        if (job.first == juce::File()) { wake.wait (500); continue; }
        auto full = load (job.first);
        juce::Image img;
        if (full.isValid())
        {
            img = full.rescaled (job.second, job.second, juce::Graphics::mediumResamplingQuality);
            img.duplicateIfShared();
        }
        const auto key = job.first.getFullPathName() + "|" + juce::String (job.second);
        juce::MessageManager::callAsync ([this, key, img, alive = alive]
        {
            if (! alive->load()) return;
            cache[key] = img;
            order.push_back (key);
            while (order.size() > 1500) { cache.erase (order.front()); order.pop_front(); }
            { const juce::ScopedLock sl (qLock); queued.erase (key); }
            if (onLoaded) onLoaded();
        });
    }
}

// =====================================================================  rekordbox import
namespace
{
    juce::File fileFromLocation (const juce::String& loc)
    {
        // file://localhost/C:/Music/a%20b.mp3  or  file://localhost/Users/me/Music/a.mp3
        juce::String p = loc;
        if (p.startsWithIgnoreCase ("file://localhost")) p = p.substring (16);
        else if (p.startsWithIgnoreCase ("file://")) p = p.substring (7);
        p = juce::URL::removeEscapeChars (p.replace ("+", "%2B"));
       #if JUCE_WINDOWS
        if (p.startsWith ("/") && p.length() > 2 && p[2] == ':') p = p.substring (1);
        p = p.replaceCharacter ('/', '\\');
       #endif
        return juce::File::isAbsolutePath (p) ? juce::File (p) : juce::File();
    }

    int parseKey (juce::String k)
    {
        k = k.trim();
        if (k.isEmpty()) return -1;
        for (int i = 0; i < 24; ++i)
            if (analysis::camelot (i).equalsIgnoreCase (k) || analysis::keyName (i).equalsIgnoreCase (k)) return i;
        static const char* names[] { "C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B" };
        static const char* sharps[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        const bool minor = k.endsWithIgnoreCase ("m") || k.endsWithIgnoreCase ("min");
        const auto root = k.upToFirstOccurrenceOf ("m", false, true).trim();
        for (int pc = 0; pc < 12; ++pc)
            if (root.equalsIgnoreCase (names[pc]) || root.equalsIgnoreCase (sharps[pc])) return minor ? 12 + pc : pc;
        return -1;
    }

    int nearestColour (juce::Colour c)
    {
        if (c.getAlpha() == 0 || (c.getRed() == 0 && c.getGreen() == 0 && c.getBlue() == 0)) return 0;
        int best = 0; float bestD = 1.0e9f;
        for (int i = 1; i <= 8; ++i)
        {
            const auto t = Theme::trackColour (i);
            const float d = std::abs (t.getHue() - c.getHue());
            const float dh = juce::jmin (d, 1.0f - d) * 4.0f + std::abs (t.getBrightness() - c.getBrightness());
            if (dh < bestD) { bestD = dh; best = i; }
        }
        return best;
    }
}

Library::ImportResult Library::importRekordbox (const juce::File& xmlFile)
{
    ImportResult res;
    auto xml = juce::parseXML (xmlFile);
    if (xml == nullptr || ! xml->hasTagName ("DJ_PLAYLISTS")) { res.error = "This isn't a rekordbox collection XML file."; return res; }
    std::map<juce::String, juce::File> byId;
    juce::Array<juce::File> newFiles;
    if (auto* col = xml->getChildByName ("COLLECTION"))
    {
        for (auto* tr : col->getChildWithTagNameIterator ("TRACK"))
        {
            const auto f = fileFromLocation (tr->getStringAttribute ("Location"));
            if (f == juce::File()) continue;
            byId[tr->getStringAttribute ("TrackID")] = f;
            ++res.tracks;
            if (! f.existsAsFile()) { ++res.missing; continue; }
            newFiles.add (f);

            juce::DynamicObject::Ptr o = new juce::DynamicObject();
            {
                const juce::ScopedLock sl (cacheLock);
                if (auto* old = cache->getProperty (keyFor (f)).getDynamicObject()) o = old;
            }
            o->setProperty ("size", f.getSize());
            if (tr->getStringAttribute ("Name").isNotEmpty()) o->setProperty ("title", tr->getStringAttribute ("Name"));
            o->setProperty ("artist", tr->getStringAttribute ("Artist"));
            if (tr->getDoubleAttribute ("TotalTime") > 0) o->setProperty ("dur", tr->getDoubleAttribute ("TotalTime"));
            const int key = parseKey (tr->getStringAttribute ("Tonality"));
            if (key >= 0) o->setProperty ("key", key);
            if (tr->hasAttribute ("Rating")) o->setProperty ("rating", juce::jlimit (0, 5, (int) std::lround (tr->getIntAttribute ("Rating") / 51.0)));
            if (tr->hasAttribute ("Colour"))
                o->setProperty ("colour", nearestColour (juce::Colour ((juce::uint32) (0xff000000u | (juce::uint32) tr->getStringAttribute ("Colour").getHexValue32()))));

            // beat grid: one TEMPO = constant grid, several with different tempos = fluid grid
            struct Seg { double at, bpm; int beat; };
            std::vector<Seg> segs;
            for (auto* t : tr->getChildWithTagNameIterator ("TEMPO"))
                if (t->getDoubleAttribute ("Bpm") > 0) segs.push_back ({ t->getDoubleAttribute ("Inizio"), t->getDoubleAttribute ("Bpm"), juce::jlimit (1, 4, t->getIntAttribute ("Battito", 1)) });
            std::sort (segs.begin(), segs.end(), [] (const Seg& a, const Seg& b) { return a.at < b.at; });
            if (! segs.empty())
            {
                const double avg = tr->getDoubleAttribute ("AverageBpm") > 0 ? tr->getDoubleAttribute ("AverageBpm") : segs[0].bpm;
                bool varies = false;
                for (auto& sg : segs) varies |= std::abs (sg.bpm - segs[0].bpm) > 0.05;
                const double beat0 = 60.0 / segs[0].bpm;
                double first = segs[0].at - (segs[0].beat - 1) * beat0;
                while (first < -1.0e-6) first += 4.0 * beat0;
                o->setProperty ("bpm", varies ? std::round (avg * 100.0) / 100.0 : segs[0].bpm);
                o->setProperty ("grid", varies ? segs[0].at : first);
                if (varies)
                {
                    const double end = juce::jmax (segs.back().at + 1.0, tr->getDoubleAttribute ("TotalTime"));
                    juce::String m;
                    int n = 0;
                    for (size_t k = 0; k < segs.size(); ++k)
                    {
                        const double until = k + 1 < segs.size() ? segs[k + 1].at : end;
                        for (double t = segs[k].at; t < until - 1.0e-3; t += 60.0 / segs[k].bpm)
                        {
                            if (n++) m << ",";
                            m << juce::String (t - segs[0].at, 4);
                        }
                    }
                    o->setProperty ("map", m);
                    o->setProperty ("fluid", true);
                    o->setProperty ("shift", (5 - segs[0].beat) % 4);
                    ++res.fluid;
                }
                else { o->removeProperty ("map"); o->setProperty ("fluid", false); o->setProperty ("shift", 0); }
                ++res.grids;
            }

            // cues: Num 0-7 = hot cue A-H, -1 = memory cue
            juce::Array<juce::var> hot, mem;
            for (int i = 0; i < 16; ++i) hot.add (-1.0);
            bool anyCue = false;
            for (auto* pm : tr->getChildWithTagNameIterator ("POSITION_MARK"))
            {
                const double at = pm->getDoubleAttribute ("Start", -1.0);
                if (at < 0) continue;
                const int num = pm->getIntAttribute ("Num", -1);
                if (num >= 0 && num < 16) hot.set (num, at); else mem.add (at);
                anyCue = true; ++res.cues;
            }
            if (anyCue) { o->setProperty ("hot", hot); o->setProperty ("mem", mem); }
            const juce::ScopedLock sl (cacheLock);
            cache->setProperty (keyFor (f), juce::var (o.get()));
        }
    }

    // playlists (folders flattened as "Folder / Playlist")
    std::function<void (const juce::XmlElement&, const juce::String&)> walk = [&] (const juce::XmlElement& node, const juce::String& path)
    {
        for (auto* n : node.getChildWithTagNameIterator ("NODE"))
        {
            const auto name = n->getStringAttribute ("Name");
            if (n->getIntAttribute ("Type") == 0) { walk (*n, name == "ROOT" ? path : (path.isEmpty() ? name : path + " / " + name)); continue; }
            Playlist pl;
            pl.name = path.isEmpty() ? name : path + " / " + name;
            for (auto& existing : playlists) if (existing.name == pl.name) { pl.name << " (rekordbox)"; break; }
            const bool byLocation = n->getIntAttribute ("KeyType") == 1;
            for (auto* t : n->getChildWithTagNameIterator ("TRACK"))
            {
                const auto key = t->getStringAttribute ("Key");
                juce::File f = byLocation ? fileFromLocation (key) : (byId.count (key) ? byId[key] : juce::File());
                if (f != juce::File()) pl.files.push_back (f);
            }
            playlists.push_back (std::move (pl));
            ++res.playlists;
        }
    };
    if (auto* pls = xml->getChildByName ("PLAYLISTS")) walk (*pls, {});

    // make sure the tracks show up in the collection: add the folders that hold them
    juce::Array<juce::File> want;
    for (auto& f : newFiles)
    {
        bool covered = false;
        for (auto& d : folders) covered |= f.isAChildOf (d);
        for (auto& d : want) covered |= f.isAChildOf (d);
        if (covered) continue;
        auto dir = f.getParentDirectory();
        // prefer the parent of an album folder when it already holds other candidates
        for (int i = want.size(); --i >= 0;)
            if (want[i].getParentDirectory() == dir.getParentDirectory() && dir.getParentDirectory().getParentDirectory() != dir.getParentDirectory())
            { dir = dir.getParentDirectory(); want.remove (i); }
        for (int i = want.size(); --i >= 0;) if (want[i].isAChildOf (dir)) want.remove (i);
        want.addIfNotAlreadyThere (dir);
    }
    for (auto& d : want) if (d.isDirectory() && ! folders.contains (d)) { folders.add (d); res.addedFolders.add (d); }
    save();
    rescan();
    sendChangeMessage();
    return res;
}

// =====================================================================  library tools
std::vector<std::vector<TrackInfo>> Library::findDuplicates() const
{
    auto norm = [] (const juce::String& s)
    {
        juce::String o;
        for (auto c : s.toLowerCase()) if (juce::CharacterFunctions::isLetterOrDigit (c)) o << c;
        return o;
    };
    std::map<juce::String, std::vector<TrackInfo>> groups;
    std::map<juce::String, juce::String> byFile;   // name+size -> group key
    for (auto& t : tracks)
    {
        juce::String k = t.title.isNotEmpty() ? norm (t.artist) + "|" + norm (t.title) : juce::String();
        const auto fk = t.file.getFileName().toLowerCase() + "|" + juce::String (t.file.getSize());
        if (byFile.count (fk)) k = byFile[fk];
        if (k.isEmpty() || k == "|") k = fk;
        byFile[fk] = k;
        groups[k].push_back (t);
    }
    std::vector<std::vector<TrackInfo>> out;
    for (auto& [k, v] : groups) if (v.size() > 1) out.push_back (v);
    return out;
}

std::vector<TrackInfo> Library::missingFiles() const
{
    std::set<juce::String> seen;
    std::vector<TrackInfo> out;
    auto add = [&] (const juce::String& path)
    {
        if (path.isEmpty() || seen.count (path)) return;
        seen.insert (path);
        const juce::File f (path);
        if (f.existsAsFile()) return;
        TrackInfo t;
        t.file = f;
        const juce::ScopedLock sl (cacheLock);
        if (auto* o = cache->getProperty (keyFor (f)).getDynamicObject())
        {
            t.title = o->getProperty ("title").toString(); t.artist = o->getProperty ("artist").toString();
            t.bpm = o->getProperty ("bpm"); t.key = o->getProperty ("key"); t.duration = o->getProperty ("dur");
        }
        if (t.title.isEmpty()) t.title = f.getFileNameWithoutExtension();
        out.push_back (t);
    };
    for (auto& pl : playlists) for (auto& f : pl.files) add (f.getFullPathName());
    {
        juce::StringArray keys;
        {
            const juce::ScopedLock sl (cacheLock);
            for (auto& p : cache->getProperties()) keys.add (p.name.toString());
        }
        for (auto& k : keys) add (k);
    }
    return out;
}

int Library::relocate (const juce::File& root)
{
    auto missing = missingFiles();
    if (missing.empty() || ! root.isDirectory()) return 0;
    std::multimap<juce::String, juce::File> byName;
    for (const auto& e : juce::RangedDirectoryIterator (root, true, "*", juce::File::findFiles))
        if (isAudioFile (e.getFile())) byName.insert ({ e.getFile().getFileName().toLowerCase(), e.getFile() });
    int fixed = 0;
    for (auto& m : missing)
    {
        juce::int64 wantSize = 0;
        {
            const juce::ScopedLock sl (cacheLock);
            if (auto* o = cache->getProperty (keyFor (m.file)).getDynamicObject()) wantSize = (juce::int64) o->getProperty ("size");
        }
        juce::File found;
        auto range = byName.equal_range (m.file.getFileName().toLowerCase());
        for (auto it = range.first; it != range.second; ++it)
            if (wantSize <= 0 || it->second.getSize() == wantSize) { found = it->second; break; }
        if (found == juce::File()) continue;
        {
            const juce::ScopedLock sl (cacheLock);
            auto v = cache->getProperty (keyFor (m.file));
            if (! v.isVoid()) { cache->removeProperty (keyFor (m.file)); cache->setProperty (keyFor (found), v); }
        }
        for (auto& pl : playlists) for (auto& f : pl.files) if (f == m.file) f = found;
        for (auto& h : history) if (h.file == m.file) h.file = found;
        ++fixed;
    }
    bool covered = false;
    for (auto& d : folders) covered |= root == d || root.isAChildOf (d);
    if (fixed > 0 && ! covered) folders.add (root);
    save();
    rescan();
    sendChangeMessage();
    return fixed;
}

// =====================================================================  import / duplicate tool helpers
bool Library::hasCues (const juce::File& f) const
{
    const juce::ScopedLock sl (cacheLock);
    auto* o = cache->getProperty (keyFor (f)).getDynamicObject();
    if (o == nullptr) return false;
    if (auto* m = o->getProperty ("mem").getArray(); m != nullptr && ! m->isEmpty()) return true;
    if (auto* h = o->getProperty ("hot").getArray()) for (auto& x : *h) if ((double) x >= 0) return true;
    return false;
}

bool Library::isAnalysed (const juce::File& f) const
{
    const juce::ScopedLock sl (cacheLock);
    auto* o = cache->getProperty (keyFor (f)).getDynamicObject();
    return o != nullptr && o->hasProperty ("bpm");
}

int Library::playlistUses (const juce::File& f) const
{
    int n = 0;
    for (auto& pl : playlists) for (auto& x : pl.files) if (x == f) { ++n; break; }
    return n;
}

void Library::relink (const juce::File& from, const juce::File& to, bool moveAnalysis)
{
    for (auto& pl : playlists)
    {
        std::vector<juce::File> out;
        for (auto x : pl.files)
        {
            if (x == from) x = to;
            if (std::find (out.begin(), out.end(), x) == out.end()) out.push_back (x);   // a playlist that had both copies
        }
        pl.files = std::move (out);
    }
    for (auto& h : history) if (h.file == from) h.file = to;
    {
        const juce::ScopedLock sl (cacheLock);
        auto old = cache->getProperty (keyFor (from));
        if (moveAnalysis && ! old.isVoid() && ! hasCues (to))
        {
            if (auto* o = old.getDynamicObject()) o->setProperty ("size", to.getSize());
            cache->setProperty (keyFor (to), old);
        }
        cache->removeProperty (keyFor (from));
    }
}
