#include "UsbExport.h"
#include "Library.h"

namespace usb
{
// ---------------------------------------------------------------- analysis folder (rekordbox's path hash)
static std::vector<juce::uint16> utf16 (const juce::String& s)
{
    std::vector<juce::uint16> u;
    const auto* p = reinterpret_cast<const juce::uint16*> (s.toUTF16().getAddress());
    while (*p != 0) u.push_back (*p++);
    return u;
}

juce::String anlzFolder (const juce::String& devicePath)
{
    juce::uint32 hash = 0;
    for (auto unit : utf16 (devicePath))   // UTF-16 code units, like rekordbox
    {
        const juce::uint32 mid = hash * 0x5BC9u + unit;
        hash = mid * 0x93B5u + unit;
    }
    hash %= 200003u;
    const juce::uint32 pv = (hash & 0x01) | ((hash >> 1) & 0x02) | ((hash >> 4) & 0x04) | ((hash >> 4) & 0x08)
                          | ((hash >> 5) & 0x10) | ((hash >> 8) & 0x20) | ((hash >> 10) & 0x40);
    return "P" + juce::String::toHexString ((int) pv).toUpperCase().paddedLeft ('0', 3) + "/" + juce::String::toHexString ((int) hash).toUpperCase().paddedLeft ('0', 8);
}

// ---------------------------------------------------------------- analysis data
Analysis analyse (const Track& t, const juce::String& devicePath)
{
    Analysis a;
    a.devicePath = devicePath;
    a.lengthSec = t.lengthSeconds();
    if (t.bpm > 0)
    {
        for (double b = std::ceil (t.beatAt (0.0) - 1.0e-9);; b += 1.0)
        {
            const double s = t.timeAtBeat (b);
            if (s >= a.lengthSec) break;
            if (s < 0) continue;
            const int inBar = (((int) std::lround (b) % 4) + 4) % 4;
            a.beats.push_back ({ (juce::uint32) std::lround (s * 1000.0), (juce::uint16) (inBar + 1),
                                 (juce::uint16) juce::jlimit (0, 65535, (int) std::lround (t.bpmAt (s) * 100.0)) });
        }
    }
    for (int i = 0; i < 8 && i < (int) t.hotCues.size(); ++i)
        if (t.hotCues[(size_t) i] >= 0) a.cues.push_back ({ i + 1, t.hotCues[(size_t) i] });
    for (auto m : t.memoryCues) a.cues.push_back ({ 0, m });
    a.columnsPerSecond = t.sampleRate / Track::waveHop;
    const auto n = t.wLow.size();
    a.low.resize (n); a.mid.resize (n); a.high.resize (n);
    for (size_t i = 0; i < n; ++i)
    {
        a.low[i] = t.wLow[i] / 255.0f;
        a.mid[i] = i < t.wMid.size() ? t.wMid[i] / 255.0f : 0.0f;
        a.high[i] = i < t.wHigh.size() ? t.wHigh[i] / 255.0f : 0.0f;
    }
    return a;
}

// ---------------------------------------------------------------- big-endian tag writer
namespace
{
    struct Out
    {
        std::vector<uint8_t> b;
        void u8 (int v) { b.push_back ((uint8_t) v); }
        void u16 (juce::uint32 v) { u8 ((int) (v >> 8) & 0xff); u8 ((int) v & 0xff); }
        void u32 (juce::uint32 v) { u16 (v >> 16); u16 (v & 0xffff); }
        void tag (const char* four) { for (int i = 0; i < 4; ++i) u8 (four[i]); }
        void zeros (size_t n) { b.insert (b.end(), n, 0); }
        size_t begin (const char* four, juce::uint32 lenHeader) { const auto at = b.size(); tag (four); u32 (lenHeader); u32 (0); return at; }
        void end (size_t at) { patch (at + 8, (juce::uint32) (b.size() - at)); }
        void patch (size_t at, juce::uint32 v) { b[at] = (uint8_t) (v >> 24); b[at + 1] = (uint8_t) (v >> 16); b[at + 2] = (uint8_t) (v >> 8); b[at + 3] = (uint8_t) v; }
    };

    size_t fileHeader (Out& o)
    {
        const auto at = o.begin ("PMAI", 28);
        static const uint8_t h[16] { 0, 0, 0, 1, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0 };
        o.b.insert (o.b.end(), h, h + 16);
        return at;
    }

    void pathTag (Out& o, const juce::String& path)
    {
        const auto at = o.begin ("PPTH", 16);
        const auto units = utf16 (path);
        o.u32 ((juce::uint32) (units.size() + 1) * 2);
        for (auto u : units) o.u16 (u);
        o.u16 (0);
        o.end (at);
    }

    // column values over a time span (max of each band)
    struct Col { float lo = 0, mi = 0, hi = 0; float amp() const { return juce::jmax (lo, mi, hi); } };
    Col span (const Analysis& a, double t0, double t1)
    {
        Col c;
        const auto n = (int64_t) a.low.size();
        if (n == 0 || a.columnsPerSecond <= 0) return c;
        auto i0 = (int64_t) std::floor (t0 * a.columnsPerSecond), i1 = (int64_t) std::ceil (t1 * a.columnsPerSecond);
        i0 = juce::jlimit ((int64_t) 0, n - 1, i0); i1 = juce::jlimit (i0 + 1, n, i1);
        for (auto i = i0; i < i1; ++i)
        {
            c.lo = juce::jmax (c.lo, a.low[(size_t) i]); c.mi = juce::jmax (c.mi, a.mid[(size_t) i]); c.hi = juce::jmax (c.hi, a.high[(size_t) i]);
        }
        return c;
    }
    int whiteness (const Col& c) { const float s = c.lo + c.mi + c.hi; return s > 1.0e-4f ? juce::jlimit (0, 7, (int) std::lround (c.hi / s * 14.0f)) : 0; }

    void cueList (Out& o, const Analysis& a, bool hot)
    {
        std::vector<Analysis::Cue> cues;
        for (auto& c : a.cues) if ((c.hot > 0) == hot) cues.push_back (c);
        std::sort (cues.begin(), cues.end(), [] (auto& x, auto& y) { return x.sec < y.sec; });
        const auto at = o.begin ("PCOB", 24);
        o.u32 (hot ? 1 : 0); o.u16 (0); o.u16 ((juce::uint32) cues.size()); o.u32 (0xffffffffu);
        for (size_t i = 0; i < cues.size(); ++i)
        {
            const auto e = o.begin ("PCPT", 28);
            o.u32 ((juce::uint32) cues[i].hot);
            o.u32 (1);                                  // active
            o.u32 (0x00010000u);
            o.u16 (i == 0 ? 0xffffu : (juce::uint32) (i - 1));           // previous in the list
            o.u16 (i + 1 == cues.size() ? 0xffffu : (juce::uint32) (i + 1));   // next in the list
            o.u8 (1); o.u8 (0); o.u16 (1000);         // point cue
            o.u32 ((juce::uint32) std::lround (cues[i].sec * 1000.0));
            o.u32 (0xffffffffu);                        // no loop
            o.zeros (16);
            o.end (e);
        }
        o.end (at);
    }

    void extCueList (Out& o, const Analysis& a, bool hot)
    {
        std::vector<Analysis::Cue> cues;
        for (auto& c : a.cues) if ((c.hot > 0) == hot) cues.push_back (c);
        std::sort (cues.begin(), cues.end(), [hot] (auto& x, auto& y) { return hot ? x.hot < y.hot : x.sec < y.sec; });
        const auto at = o.begin ("PCO2", 20);
        o.u32 (hot ? 1 : 0); o.u16 ((juce::uint32) cues.size()); o.u16 (0);
        for (auto& c : cues)
        {
            // laid out like a rekordbox 6 entry without a comment (88 bytes)
            const auto e = o.begin ("PCP2", 16);
            o.u32 ((juce::uint32) c.hot);
            o.u8 (1); o.u8 (0); o.u16 (1000);
            o.u32 ((juce::uint32) std::lround (c.sec * 1000.0));
            o.u32 (0xffffffffu);
            o.u8 (0); o.u8 (1); o.u16 (0);              // colour id (memory cues), unknown
            o.u32 (0);
            o.u16 (0); o.u16 (0);                       // loop numerator / denominator
            o.u32 (0);                                  // no comment
            o.u8 (0); o.u8 (0); o.u8 (0); o.u8 (0);    // hot cue colour: player default
            o.zeros (20);
            o.zeros (14); o.u8 (0x10); o.zeros (5);
            o.end (e);
        }
        o.end (at);
    }
}

std::vector<uint8_t> buildDat (const Analysis& a)
{
    Out o;
    const auto file = fileHeader (o);
    pathTag (o, a.devicePath);
    { const auto at = o.begin ("PVBR", 16); o.u32 (0); o.zeros (1600); o.end (at); }
    {
        const auto at = o.begin ("PQTZ", 24);
        o.u32 (0); o.u32 (0x00080000u); o.u32 ((juce::uint32) a.beats.size());
        for (auto& b : a.beats) { o.u16 (b.number); o.u16 (b.centiBpm); o.u32 (b.ms); }
        o.end (at);
    }
    {
        const auto at = o.begin ("PWAV", 20);
        o.u32 (400); o.u32 (0x00010000u);
        for (int i = 0; i < 400; ++i)
        {
            const auto c = span (a, a.lengthSec * i / 400.0, a.lengthSec * (i + 1) / 400.0);
            o.u8 (juce::jlimit (0, 31, (int) std::lround (c.amp() * 31.0f)) | (whiteness (c) << 5));
        }
        o.end (at);
    }
    {
        const auto at = o.begin ("PWV2", 20);
        o.u32 (100); o.u32 (0x00010000u);
        for (int i = 0; i < 100; ++i)
            o.u8 (juce::jlimit (0, 15, (int) std::lround (span (a, a.lengthSec * i / 100.0, a.lengthSec * (i + 1) / 100.0).amp() * 15.0f)));
        o.end (at);
    }
    cueList (o, a, true);
    cueList (o, a, false);
    o.end (file);
    return o.b;
}

std::vector<uint8_t> buildExt (const Analysis& a)
{
    Out o;
    const auto file = fileHeader (o);
    pathTag (o, a.devicePath);
    const auto n = (juce::uint32) std::ceil (a.lengthSec * 150.0);
    {
        const auto at = o.begin ("PWV3", 24);
        o.u32 (1); o.u32 (n); o.u32 (0x00960000u);
        for (juce::uint32 i = 0; i < n; ++i)
        {
            const auto c = span (a, i / 150.0, (i + 1) / 150.0);
            o.u8 (juce::jlimit (0, 31, (int) std::lround (c.amp() * 31.0f)) | (whiteness (c) << 5));
        }
        o.end (at);
    }
    cueList (o, a, true);
    cueList (o, a, false);
    extCueList (o, a, true);
    extCueList (o, a, false);
    {
        // colour detail: big-endian u16 = rrr ggg bbb hhhhh xx (bass red, mids green, highs blue)
        const auto at = o.begin ("PWV5", 24);
        o.u32 (2); o.u32 (n); o.u32 (0x00960305u);
        for (juce::uint32 i = 0; i < n; ++i)
        {
            const auto c = span (a, i / 150.0, (i + 1) / 150.0);
            const float m = juce::jmax (1.0e-4f, c.amp());
            const int r = juce::jlimit (0, 7, (int) std::lround (c.lo / m * 7.0f)), g = juce::jlimit (0, 7, (int) std::lround (c.mi / m * 7.0f)),
                      bl = juce::jlimit (0, 7, (int) std::lround (c.hi / m * 7.0f)), h = juce::jlimit (0, 31, (int) std::lround (c.amp() * 31.0f));
            o.u16 ((juce::uint32) ((r << 13) | (g << 10) | (bl << 7) | (h << 2)));
        }
        o.end (at);
    }
    {
        const auto at = o.begin ("PWV4", 24);
        o.u32 (6); o.u32 (1200); o.u32 (0);
        for (int i = 0; i < 1200; ++i)
        {
            const auto c = span (a, a.lengthSec * i / 1200.0, a.lengthSec * (i + 1) / 1200.0);
            auto b8 = [] (float v) { return juce::jlimit (0, 255, (int) std::lround (v * 200.0f)); };
            o.u8 (b8 (c.amp())); o.u8 (b8 (c.amp())); o.u8 (b8 (0.5f * (c.lo + c.mi))); o.u8 (b8 (c.lo)); o.u8 (b8 (c.mi)); o.u8 (b8 (c.hi));
        }
        o.end (at);
    }
    o.end (file);
    return o.b;
}

// ---------------------------------------------------------------- export
juce::File helperExecutable()
{
    const auto dir = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
   #if JUCE_WINDOWS
    return dir.getChildFile ("VegaUsbExport.exe");
   #else
    return dir.getChildFile ("VegaUsbExport");
   #endif
}

namespace
{
    juce::String clean (juce::String s, const juce::String& fallback)
    {
        s = s.trim();
        for (auto c : juce::String ("\\/:*?\"<>|")) s = s.replaceCharacter (c, '_');
        while (s.endsWithChar ('.') || s.endsWithChar (' ')) s = s.dropLastCharacters (1);
        if (s.isEmpty()) s = fallback;
        return s.substring (0, 80);
    }

    juce::var runHelper (const juce::File& helper, const juce::StringArray& args, juce::String& err)
    {
        juce::ChildProcess p;
        juce::StringArray cmd; cmd.add (helper.getFullPathName()); cmd.addArray (args);
        if (! p.start (cmd, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) { err = "Couldn't start " + helper.getFileName(); return {}; }
        const auto out = p.readAllProcessOutput();
        p.waitForProcessToFinish (120000);
        const auto lines = juce::StringArray::fromLines (out.trim());
        auto v = juce::JSON::parse (lines.isEmpty() ? juce::String() : lines[lines.size() - 1]);
        if (! v.isObject()) err = "Unexpected helper output: " + out.substring (0, 300);
        else if (! (bool) v["ok"] && v["error"].toString().isNotEmpty()) err = v["error"].toString();
        return v;
    }
}

Result exportPlaylists (const juce::File& root, const std::vector<Playlist>& playlists, Library& library, juce::AudioFormatManager& fm,
                        const juce::File& helper, std::function<bool (double, const juce::String&)> progress)
{
    Result res;
    if (! root.isDirectory()) { res.error = "Pick the USB drive (or a folder on it)."; return res; }
    if (! helper.existsAsFile()) { res.error = helper.getFileName() + " is missing next to the app - reinstall Vega Productions DJ."; return res; }
    const auto pioneer = root.getChildFile ("PIONEER");
    const auto stickManifest = pioneer.getChildFile ("VegaDJ").getChildFile ("manifest.json");
    const bool rekordboxStick = pioneer.getChildFile ("rekordbox/export.pdb").existsAsFile() && ! stickManifest.existsAsFile();

    // what is already on the stick from earlier Vega exports
    juce::Array<juce::var> tracks;          // manifest track objects
    std::map<juce::String, int> byPath;     // device path -> index in tracks
    std::vector<std::pair<juce::String, juce::StringArray>> lists;   // playlist name -> device paths
    if (! rekordboxStick)
        if (auto old = juce::JSON::parse (stickManifest); old.isObject())
        {
            if (auto* a = old["tracks"].getArray())
                for (auto& t : *a)
                    if (root.getChildFile (t["file_path"].toString().substring (1)).existsAsFile())
                    { byPath[t["file_path"].toString()] = tracks.size(); tracks.add (t); }
            if (auto* a = old["playlists"].getArray())
                for (auto& p : *a)
                {
                    juce::StringArray paths;
                    if (auto* ps = p["paths"].getArray()) for (auto& x : *ps) if (byPath.count (x.toString())) paths.add (x.toString());
                    lists.push_back ({ p["name"].toString(), paths });
                }
        }

    // unique files, in order
    std::vector<juce::File> files;
    for (auto& pl : playlists) for (auto& f : pl.files) if (std::find (files.begin(), files.end(), f) == files.end()) files.push_back (f);
    std::map<juce::String, juce::String> deviceOf;   // local path -> device path
    std::vector<juce::var> newTracks;
    const auto today = juce::Time::getCurrentTime().formatted ("%Y-%m-%d");

    for (size_t i = 0; i < files.size(); ++i)
    {
        const auto& f = files[i];
        if (progress && ! progress (0.9 * (double) i / juce::jmax ((size_t) 1, files.size()), "Exporting " + f.getFileName())) { res.error = "Cancelled"; return res; }
        if (! f.existsAsFile()) { res.warnings.add ("Missing: " + f.getFullPathName()); continue; }
        auto info = library.infoFor (f);

        // audio -> /Contents/<Artist>/<file>
        juce::String dev = "/Contents/" + clean (info.artist, "Unknown Artist") + "/" + clean (f.getFileNameWithoutExtension(), "Track") + f.getFileExtension().toLowerCase();
        for (int k = 2; root.getChildFile (dev.substring (1)).existsAsFile() && root.getChildFile (dev.substring (1)).getSize() != f.getSize(); ++k)
            dev = "/Contents/" + clean (info.artist, "Unknown Artist") + "/" + clean (f.getFileNameWithoutExtension(), "Track") + " (" + juce::String (k) + ")" + f.getFileExtension().toLowerCase();
        const auto dest = root.getChildFile (dev.substring (1));
        if (! dest.existsAsFile() || dest.getSize() != f.getSize())
        {
            dest.getParentDirectory().createDirectory();
            if (! f.copyFileTo (dest)) { res.warnings.add ("Couldn't copy " + f.getFileName() + " (stick full?)"); continue; }
            ++res.copied;
        }
        deviceOf[f.getFullPathName()] = dev;

        // analysis: the library's grid + cues, or analyse now
        auto t = analysis::decode (f, fm);
        if (t == nullptr) { res.warnings.add ("Couldn't decode " + f.getFileName()); continue; }
        if (! library.applyCache (*t))
        {
            analysis::detectBeats (*t); analysis::detectKey (*t); analysis::computeEnergy (*t);
            library.storeAnalysis (*t);
        }
        analysis::computeWaveform (*t);
        const auto an = analyse (*t, dev);
        const auto dir = pioneer.getChildFile ("USBANLZ").getChildFile (anlzFolder (dev));
        dir.createDirectory();
        const auto dat = buildDat (an), ext = buildExt (an);
        if (! dir.getChildFile ("ANLZ0000.DAT").replaceWithData (dat.data(), dat.size()) || ! dir.getChildFile ("ANLZ0000.EXT").replaceWithData (ext.data(), ext.size()))
        { res.warnings.add ("Couldn't write the analysis for " + f.getFileName()); continue; }

        // database row
        auto* o = new juce::DynamicObject();
        o->setProperty ("title", info.title.isNotEmpty() ? info.title : f.getFileNameWithoutExtension());
        o->setProperty ("artist", info.artist);
        o->setProperty ("key", t->key >= 0 ? analysis::keyName (t->key) : juce::String());
        o->setProperty ("file_path", dev);
        o->setProperty ("tempo", t->bpm);
        o->setProperty ("duration", (int) std::lround (t->lengthSeconds()));
        o->setProperty ("sample_rate", (int) t->sampleRate);
        o->setProperty ("file_size", (juce::int64) f.getSize());
        const auto ext3 = f.getFileExtension().toLowerCase().trimCharactersAtStart (".");
        o->setProperty ("file_type", ext3);
        int depth = 16, kbps = 0;
        if (std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f)); r != nullptr)
        {
            depth = r->bitsPerSample > 0 ? (int) r->bitsPerSample : 16;
            const bool pcm = ext3 == "wav" || ext3 == "aif" || ext3 == "aiff";
            kbps = pcm ? (int) (r->sampleRate * r->numChannels * depth / 1000)
                       : (info.kbps > 0 ? info.kbps : (int) std::lround (f.getSize() * 8.0 / juce::jmax (1.0, t->lengthSeconds()) / 1000.0));
        }
        o->setProperty ("sample_depth", depth);
        o->setProperty ("bitrate", kbps);
        o->setProperty ("rating", info.rating);
        o->setProperty ("color", info.colour);
        o->setProperty ("date_added", today);
        o->setProperty ("comment", "Vega Productions DJ");
        juce::var row (o);
        if (byPath.count (dev)) tracks.set (byPath[dev], row);
        else { byPath[dev] = tracks.size(); tracks.add (row); }
        newTracks.push_back (row);
    }

    // playlists: replace same-named ones from earlier exports
    for (auto& pl : playlists)
    {
        juce::StringArray paths;
        for (auto& f : pl.files) if (deviceOf.count (f.getFullPathName())) paths.add (deviceOf[f.getFullPathName()]);
        auto it = std::find_if (lists.begin(), lists.end(), [&] (auto& x) { return x.first == pl.name; });
        if (it != lists.end()) it->second = paths; else lists.push_back ({ pl.name, paths });
    }

    // manifest for the helper: everything (fresh database) or just this export (added to a rekordbox stick)
    if (progress) progress (0.92, "Writing the rekordbox database...");
    juce::Array<juce::var> outTracks;
    std::map<juce::String, int> outIndex;
    auto addOut = [&] (const juce::var& t) { const auto p = t["file_path"].toString(); if (! outIndex.count (p)) { outIndex[p] = outTracks.size(); outTracks.add (t); } };
    if (rekordboxStick) for (auto& t : newTracks) addOut (t);
    else for (auto& t : tracks) addOut (t);
    juce::Array<juce::var> outLists;
    for (auto& [name, paths] : lists)
    {
        const bool thisExport = std::any_of (playlists.begin(), playlists.end(), [&] (auto& p) { return p.name == name; });
        if (rekordboxStick && ! thisExport) continue;
        auto* p = new juce::DynamicObject();
        juce::Array<juce::var> idx;
        for (auto& d : paths) if (outIndex.count (d)) idx.add (outIndex[d]);
        p->setProperty ("name", name);
        p->setProperty ("folders", juce::Array<juce::var> { juce::var ("VEGA DJ") });
        p->setProperty ("tracks", idx);
        outLists.add (juce::var (p));
    }
    auto* m = new juce::DynamicObject();
    m->setProperty ("root", root.getFullPathName());
    m->setProperty ("mode", rekordboxStick ? "append" : "fresh");
    m->setProperty ("tracks", outTracks);
    m->setProperty ("playlists", outLists);
    const auto manifestFile = juce::File::createTempFile (".json");
    manifestFile.replaceWithText (juce::JSON::toString (juce::var (m)));
    juce::String err;
    const auto r = runHelper (helper, { "export", manifestFile.getFullPathName() }, err);
    manifestFile.deleteFile();
    if (err.isNotEmpty()) { res.error = err; return res; }

    // remember what Vega put on the stick (not on a rekordbox stick: that one stays rekordbox's)
    if (! rekordboxStick)
    {
        auto* s = new juce::DynamicObject();
        s->setProperty ("tracks", tracks);
        juce::Array<juce::var> pls;
        for (auto& [name, paths] : lists)
        {
            auto* p = new juce::DynamicObject();
            p->setProperty ("name", name);
            juce::Array<juce::var> ps; for (auto& d : paths) ps.add (d);
            p->setProperty ("paths", ps);
            pls.add (juce::var (p));
        }
        s->setProperty ("playlists", pls);
        stickManifest.getParentDirectory().createDirectory();
        stickManifest.replaceWithText (juce::JSON::toString (juce::var (s)));
    }

    // read it all back the way a player would
    if (progress) progress (0.97, "Checking the export...");
    const auto v = runHelper (helper, { "verify", root.getFullPathName() }, err);
    res.verifyJson = juce::JSON::toString (v, true);
    if (err.isNotEmpty()) { res.error = "Check failed: " + err; return res; }
    if (auto* e = v["errors"].getArray()) for (auto& x : *e) res.warnings.add (x.toString());
    res.tracks = v["tracks"].getArray() != nullptr ? v["tracks"].getArray()->size() : 0;
    res.playlists = v["playlists"].getArray() != nullptr ? v["playlists"].getArray()->size() : 0;
    res.ok = (bool) v["ok"];
    if (progress) progress (1.0, "Done");
    return res;
}
}
