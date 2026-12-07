#include "MixMarkers.h"
#include <map>

namespace mixmarkers
{
// =====================================================================  live log
void Log::update (double t, const juce::String& key, const juce::String& artist, const juce::String& title)
{
    if (key.isEmpty() || key == current) { candidate = {}; candidateSince = -1; return; }
    if (key != candidate)
    {
        candidate = key; candidateSince = t; candArtist = artist; candTitle = title;
        if (! markers.empty()) return;
    }
    if (markers.empty() || t - candidateSince >= holdSeconds)
    {
        markers.push_back ({ markers.empty() ? 0.0 : candidateSince, candArtist, candTitle });
        current = candidate;
        candidate = {}; candidateSince = -1;
    }
}

// =====================================================================  RIFF helpers
namespace
{
    juce::uint32 rd32 (juce::InputStream& in) { return (juce::uint32) in.readInt(); }   // little endian

    struct Chunk { juce::String id; juce::int64 start = 0; juce::uint32 size = 0; };

    std::vector<Chunk> chunks (juce::FileInputStream& in, bool& isRiff)
    {
        std::vector<Chunk> out;
        isRiff = false;
        char hdr[12] {};
        if (in.read (hdr, 12) != 12 || std::memcmp (hdr + 8, "WAVE", 4) != 0) return out;
        isRiff = std::memcmp (hdr, "RIFF", 4) == 0;
        const juce::int64 total = in.getTotalLength();
        while (in.getPosition() + 8 <= total)
        {
            char id[5] {};
            Chunk c;
            c.start = in.getPosition();
            if (in.read (id, 4) != 4) break;
            c.id = juce::String (id, 4);
            c.size = rd32 (in);
            out.push_back (c);
            const juce::int64 next = c.start + 8 + c.size + (c.size & 1);
            if (next > total || ! in.setPosition (next)) break;
        }
        return out;
    }

    void w32 (juce::MemoryOutputStream& m, juce::uint32 v) { m.writeInt ((int) v); }
}

std::vector<Marker> readFromWav (const juce::File& wav, double& sampleRate)
{
    std::vector<Marker> out;
    sampleRate = 44100.0;
    juce::FileInputStream in (wav);
    if (! in.openedOk()) return out;
    bool riff = false;
    const auto list = chunks (in, riff);
    std::map<juce::uint32, juce::uint32> cues;          // id -> sample frame
    std::map<juce::uint32, juce::String> labels;
    for (const auto& c : list)
    {
        if (c.id == "fmt " && c.size >= 8)
        {
            in.setPosition (c.start + 8 + 4);
            sampleRate = (double) rd32 (in);
        }
        else if (c.id == "cue " && c.size >= 4)
        {
            in.setPosition (c.start + 8);
            const juce::uint32 n = rd32 (in);
            for (juce::uint32 i = 0; i < n && (i + 1) * 24 + 4 <= c.size; ++i)
            {
                const juce::uint32 id = rd32 (in), position = rd32 (in);
                in.skipNextBytes (12);                   // fccChunk, chunkStart, blockStart
                const juce::uint32 offset = rd32 (in);
                cues[id] = offset != 0 ? offset : position;
            }
        }
        else if (c.id == "LIST" && c.size >= 4)
        {
            in.setPosition (c.start + 8);
            char type[4] {};
            in.read (type, 4);
            if (std::memcmp (type, "adtl", 4) != 0) continue;
            const juce::int64 end = c.start + 8 + c.size;
            while (in.getPosition() + 8 <= end)
            {
                char sid[4] {};
                const auto subStart = in.getPosition();
                in.read (sid, 4);
                const juce::uint32 sz = rd32 (in);
                if (std::memcmp (sid, "labl", 4) == 0 && sz >= 4)
                {
                    const juce::uint32 id = rd32 (in);
                    juce::MemoryBlock text;
                    in.readIntoMemoryBlock (text, (juce::pointer_sized_int) (sz - 4));
                    labels[id] = juce::String::fromUTF8 ((const char*) text.getData(), (int) strnlen ((const char*) text.getData(), text.getSize())).trim();
                }
                in.setPosition (subStart + 8 + sz + (sz & 1));
            }
        }
    }
    for (const auto& [id, frame] : cues)
        out.push_back (parseName (labels.count (id) ? labels[id] : juce::String(), frame / juce::jmax (1.0, sampleRate)));
    std::sort (out.begin(), out.end(), [] (const Marker& a, const Marker& b) { return a.seconds < b.seconds; });
    return out;
}

bool embedInWav (const juce::File& wav, const std::vector<Marker>& markers)
{
    double sr = 44100.0;
    juce::int64 cut = -1, dataEnd = -1;
    {
        juce::FileInputStream in (wav);
        if (! in.openedOk()) return false;
        bool riff = false;
        const auto list = chunks (in, riff);
        if (! riff) return false;                       // RF64 (> 4 GB): the .cue sheet still has the markers
        bool afterData = false;
        for (const auto& c : list)
        {
            if (c.id == "fmt ") { in.setPosition (c.start + 12); sr = (double) rd32 (in); }
            if (c.id == "data") { afterData = true; dataEnd = c.start + 8 + c.size + (c.size & 1); continue; }
            if (! afterData) continue;
            bool adtl = c.id == "cue ";
            if (c.id == "LIST") { in.setPosition (c.start + 8); char t[4] {}; in.read (t, 4); adtl = std::memcmp (t, "adtl", 4) == 0; }
            if (adtl && cut < 0) cut = c.start;          // our old markers: replace them
            else if (! adtl) cut = -1;                   // something else after them: keep everything
        }
        if (dataEnd < 0) return false;
    }

    juce::MemoryOutputStream m;
    m.write ("cue ", 4);
    w32 (m, (juce::uint32) (4 + markers.size() * 24));
    w32 (m, (juce::uint32) markers.size());
    for (size_t i = 0; i < markers.size(); ++i)
    {
        const auto frame = (juce::uint32) juce::jlimit (0.0, 4.0e9, std::round (markers[i].seconds * sr));
        w32 (m, (juce::uint32) i + 1); w32 (m, frame); m.write ("data", 4); w32 (m, 0); w32 (m, 0); w32 (m, frame);
    }
    juce::MemoryOutputStream adtl;
    adtl.write ("adtl", 4);
    for (size_t i = 0; i < markers.size(); ++i)
    {
        const juce::String label = juce::String (i + 1).paddedLeft ('0', 2) + " " + markers[i].name();
        const auto utf8 = label.toRawUTF8();
        const auto len = (juce::uint32) std::strlen (utf8) + 1;
        adtl.write ("labl", 4); w32 (adtl, 4 + len); w32 (adtl, (juce::uint32) i + 1);
        adtl.write (utf8, len);
        if ((4 + len) & 1) adtl.writeByte (0);
    }
    m.write ("LIST", 4);
    w32 (m, (juce::uint32) adtl.getDataSize());
    m.write (adtl.getData(), adtl.getDataSize());

    juce::FileOutputStream out (wav);
    if (! out.openedOk()) return false;
    const juce::int64 at = cut >= 0 ? cut : out.getPosition();
    out.setPosition (at);
    if (cut >= 0) out.truncate();
    out.write (m.getData(), m.getDataSize());
    const juce::int64 riffSize = at + (juce::int64) m.getDataSize() - 8;
    if (riffSize > 0xffffffffLL) return false;
    out.setPosition (4);
    out.writeInt ((int) (juce::uint32) riffSize);
    out.flush();
    return out.getStatus().wasOk();
}

// =====================================================================  text outputs
Marker parseName (const juce::String& label, double seconds)
{
    Marker mk;
    mk.seconds = seconds;
    auto s = label.trim();
    // drop a leading track number ("01 ", "1. ", "01 - ")
    int i = 0;
    while (i < s.length() && juce::CharacterFunctions::isDigit (s[i])) ++i;
    if (i > 0 && i <= 3 && i < s.length() && (s[i] == ' ' || s[i] == '.' || s[i] == '-'))
        s = s.substring (i).trimCharactersAtStart (" .-").trim();
    if (s.contains (" - ")) { mk.artist = s.upToFirstOccurrenceOf (" - ", false, false).trim(); mk.title = s.fromFirstOccurrenceOf (" - ", false, false).trim(); }
    else mk.title = s;
    return mk;
}

namespace
{
    juce::String msf (double sec)
    {
        const long frames = (long) std::llround (juce::jmax (0.0, sec) * 75.0);
        return juce::String (frames / (75 * 60)).paddedLeft ('0', 2) + ":" + juce::String ((frames / 75) % 60).paddedLeft ('0', 2) + ":"
               + juce::String (frames % 75).paddedLeft ('0', 2);
    }
    juce::String q (juce::String s) { return "\"" + s.replaceCharacter ('"', '\'').substring (0, 80) + "\""; }

    std::vector<Marker> cdReady (std::vector<Marker> m)
    {
        std::sort (m.begin(), m.end(), [] (const Marker& a, const Marker& b) { return a.seconds < b.seconds; });
        std::vector<Marker> out;
        for (auto& x : m)
        {
            if (! out.empty() && x.seconds - out.back().seconds < 4.0) continue;   // CD tracks are at least 4 s long
            out.push_back (x);
        }
        if (! out.empty()) out.front().seconds = 0.0;   // track 1 starts at the very beginning
        if (out.size() > 99) out.resize (99);           // the CD maximum
        return out;
    }
}

juce::String cueSheet (const juce::File& audio, const std::vector<Marker>& in, const juce::String& albumTitle, const juce::String& albumArtist)
{
    const auto m = cdReady (in);
    juce::String s;
    s << "REM COMMENT \"Vega Productions DJ\"\r\n";
    s << "PERFORMER " << q (albumArtist) << "\r\n";
    s << "TITLE " << q (albumTitle) << "\r\n";
    s << "FILE " << q (audio.getFileName()) << " WAVE\r\n";
    for (size_t i = 0; i < m.size(); ++i)
    {
        s << "  TRACK " << juce::String (i + 1).paddedLeft ('0', 2) << " AUDIO\r\n";
        s << "    TITLE " << q (m[i].title.isNotEmpty() ? m[i].title : "Track " + juce::String (i + 1)) << "\r\n";
        if (m[i].artist.isNotEmpty()) s << "    PERFORMER " << q (m[i].artist) << "\r\n";
        s << "    INDEX 01 " << msf (m[i].seconds) << "\r\n";
    }
    return s;
}

juce::String tracklist (const std::vector<Marker>& in)
{
    const auto m = cdReady (in);
    juce::String s;
    for (size_t i = 0; i < m.size(); ++i)
    {
        const int t = (int) m[i].seconds;
        const juce::String time = t >= 3600 ? juce::String (t / 3600) + ":" + juce::String ((t / 60) % 60).paddedLeft ('0', 2) + ":" + juce::String (t % 60).paddedLeft ('0', 2)
                                            : juce::String (t / 60).paddedLeft ('0', 2) + ":" + juce::String (t % 60).paddedLeft ('0', 2);
        s << juce::String (i + 1).paddedLeft ('0', 2) << ". " << time << "  " << m[i].name() << "\r\n";
    }
    return s;
}

bool writeAll (const juce::File& wav, std::vector<Marker> markers, const juce::String& albumTitle, bool embed)
{
    if (markers.empty()) return false;
    std::sort (markers.begin(), markers.end(), [] (const Marker& a, const Marker& b) { return a.seconds < b.seconds; });
    bool ok = true;
    if (embed) ok &= embedInWav (wav, markers);
    ok &= wav.withFileExtension ("cue").replaceWithText (cueSheet (wav, markers, albumTitle, "Various Artists"));
    ok &= wav.getSiblingFile (wav.getFileNameWithoutExtension() + " Tracklist.txt").replaceWithText (tracklist (markers));
    return ok;
}
}
