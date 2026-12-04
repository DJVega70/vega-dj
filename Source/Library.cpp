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
    t.key = o->getProperty ("key");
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
    o->setProperty ("key", t.key);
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
    for (auto& t : tracks) if (t.bpm <= 0) todo.push_back (t.file);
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
                storeAnalysis (*t);
                const auto info = TrackInfo { f, t->title, t->artist, t->bpm, t->lengthSeconds(), t->key };
                juce::MessageManager::callAsync ([this, info]
                {
                    for (auto& x : tracks) if (x.file == info.file) { x = info; break; }
                    sendChangeMessage();
                });
            }
            analysedCount.fetch_add (1);
        }
        juce::MessageManager::callAsync ([this] { save(); sendChangeMessage(); });
    });
    analyseThread->startThread (juce::Thread::Priority::low);
}
