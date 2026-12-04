#include "Library.h"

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

juce::File Library::appDataDir() const
{
    auto d = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Vega Productions").getChildFile ("DJ");
    d.createDirectory();
    return d;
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
    for (auto& folder : folders)
    {
        for (const auto& entry : juce::RangedDirectoryIterator (folder, true, "*", juce::File::findFiles))
        {
            if (stopFlag.load()) { scanning.store (false); return; }
            const auto& f = entry.getFile();
            if (! isAudioFile (f)) continue;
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

TrackInfo Library::infoFor (const juce::File& f) const
{
    TrackInfo t;
    t.file = f;
    {
        const juce::ScopedLock sl (cacheLock);
        auto v = cache->getProperty (keyFor (f));
        if (auto* o = v.getDynamicObject())
        {
            if ((juce::int64) o->getProperty ("size") == f.getSize())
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

void Library::readTags (const juce::File& f, juce::String& title, juce::String& artist)
{
    title = {}; artist = {};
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

juce::Image ArtworkCache::load (const juce::File& f)
{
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

juce::Image ArtworkCache::get (const juce::File& f, int size)
{
    const auto key = f.getFullPathName() + "|" + juce::String (size);
    if (auto it = cache.find (key); it != cache.end()) return it->second;
    juce::Image img;
    const auto key0 = f.getFullPathName() + "|full";
    juce::Image full;
    if (auto it = cache.find (key0); it != cache.end()) full = it->second;
    else
    {
        full = load (f);
        if (full.isValid()) full = full.rescaled (256, 256, juce::Graphics::highResamplingQuality);
        cache[key0] = full;
        order.push_back (key0);
    }
    if (full.isValid()) img = full.rescaled (size, size, juce::Graphics::mediumResamplingQuality);
    cache[key] = img;
    order.push_back (key);
    while (order.size() > 1200) { cache.erase (order.front()); order.pop_front(); }
    return img;
}
