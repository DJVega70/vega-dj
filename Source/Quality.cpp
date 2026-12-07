#include "Quality.h"
#include "Library.h"

namespace quality
{
juce::String Info::label() const
{
    if (! ok) return codec;
    if (lossless)
    {
        juce::String s = codec;
        if (bits > 0 && sampleRate > 0)
            s << " " << bits << "/" << juce::String (sampleRate / 1000.0, sampleRate % 1000 == 0 ? 0 : 1);
        if (hiRes()) s << " hi-res";
        return s;
    }
    return codec + " " + (vbr ? "VBR ~" : "") + juce::String (kbps);
}

double Info::rank() const
{
    if (! ok) return -1.0;
    if (lossless) return 100000.0 + juce::jmax (16, bits) * juce::jmax (44100, sampleRate) / 1000.0;
    return kbps;
}

namespace
{
    juce::uint32 be32 (const uint8_t* b) { return ((juce::uint32) b[0] << 24) | ((juce::uint32) b[1] << 16) | ((juce::uint32) b[2] << 8) | b[3]; }
    int be16 (const uint8_t* b) { return (b[0] << 8) | b[1]; }

    int findTag (const juce::MemoryBlock& m, const char* tag, int from)
    {
        const auto* b = static_cast<const uint8_t*> (m.getData());
        for (int i = juce::jmax (0, from); i + 4 <= (int) m.getSize(); ++i)
            if (std::memcmp (b + i, tag, 4) == 0) return i;
        return -1;
    }

    Info mp4 (const juce::File& f)
    {
        Info q;
        juce::FileInputStream in (f);
        if (! in.openedOk()) return q;
        juce::MemoryBlock moov;
        juce::int64 mdat = 0;
        const auto len = in.getTotalLength();
        while (in.getPosition() + 8 <= len)
        {
            const auto at = in.getPosition();
            uint8_t h[16];
            if (in.read (h, 8) != 8) break;
            juce::int64 size = be32 (h);
            int hdr = 8;
            if (size == 1) { if (in.read (h + 8, 8) != 8) break; size = ((juce::int64) be32 (h + 8) << 32) | be32 (h + 12); hdr = 16; }
            else if (size == 0) size = len - at;
            if (size < hdr) break;
            if (std::memcmp (h + 4, "moov", 4) == 0 && size < 64 * 1024 * 1024) in.readIntoMemoryBlock (moov, (juce::pointer_sized_int) (size - hdr));
            else if (std::memcmp (h + 4, "mdat", 4) == 0) mdat += size - hdr;
            in.setPosition (at + size);
        }
        if (moov.getSize() == 0) return q;
        const auto* b = static_cast<const uint8_t*> (moov.getData());
        const int n = (int) moov.getSize();
        const int sd = findTag (moov, "stsd", 0);
        if (sd < 0 || sd + 24 > n) return q;
        const juce::String entry (reinterpret_cast<const char*> (b + sd + 16), 4);
        const int md = findTag (moov, "mdhd", 0);
        if (md >= 0 && md + 36 <= n)
        {
            const bool v1 = b[md + 4] == 1;
            const double ts = be32 (b + md + (v1 ? 24 : 16));
            const double d = v1 ? (double) (((juce::int64) be32 (b + md + 28) << 32) | be32 (b + md + 32)) : (double) be32 (b + md + 20);
            if (ts > 0) q.seconds = d / ts;
        }
        if (entry == "alac")
        {
            q.ok = true; q.codec = "ALAC"; q.lossless = true;
            const int c = findTag (moov, "alac", sd + 20);    // the ALAC cookie box inside the sample entry
            if (c >= 0 && c + 32 <= n) { q.bits = b[c + 13]; q.sampleRate = (int) be32 (b + c + 28); }
            return q;
        }
        if (entry == "fLaC") { q.ok = true; q.codec = "FLAC"; q.lossless = true; return q; }
        if (entry != "mp4a") return q;
        q.ok = true; q.codec = "AAC";
        if (sd + 16 + 32 <= n) q.sampleRate = be16 (b + sd + 16 + 28);
        juce::uint32 avg = 0;
        int p = findTag (moov, "esds", sd);
        if (p >= 0)
        {
            p += 8;   // version / flags
            auto skipLen = [&] { for (int k = 0; k < 4 && p < n; ++k) if ((b[p++] & 0x80) == 0) break; };
            if (p < n && b[p] == 0x03)
            {
                ++p; skipLen();
                const int flags = p + 2 < n ? b[p + 2] : 0;
                p += 3;
                if (flags & 0x80) p += 2;
                if ((flags & 0x40) && p < n) p += 1 + b[p];
                if (flags & 0x20) p += 2;
            }
            if (p < n && b[p] == 0x04)
            {
                ++p; skipLen();
                if (p + 13 <= n) { const auto mx = be32 (b + p + 5); avg = be32 (b + p + 9); q.vbr = mx != avg; }
            }
        }
        if (avg > 0) q.kbps = (int) std::lround (avg / 1000.0);
        else if (q.seconds > 0) { q.kbps = (int) std::lround (mdat * 8.0 / q.seconds / 1000.0); q.vbr = true; }
        return q;
    }

    Info adts (const juce::File& f)
    {
        Info q;
        juce::MemoryBlock m;
        if (! f.loadFileAsData (m)) return q;
        const auto* b = static_cast<const uint8_t*> (m.getData());
        const auto n = (juce::int64) m.getSize();
        juce::int64 p = 0;
        if (n > 10 && b[0] == 'I' && b[1] == 'D' && b[2] == '3')
            p = 10 + (((juce::int64) (b[6] & 0x7f) << 21) | ((b[7] & 0x7f) << 14) | ((b[8] & 0x7f) << 7) | (b[9] & 0x7f));
        static const int rates[] { 96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350 };
        const auto start = p;
        int frames = 0, rate = 0;
        while (p + 7 <= n && b[p] == 0xFF && (b[p + 1] & 0xF6) == 0xF0)
        {
            const int idx = (b[p + 2] >> 2) & 0x0f;
            if (idx >= 13) break;
            rate = rates[idx];
            const int len = ((b[p + 3] & 3) << 11) | (b[p + 4] << 3) | (b[p + 5] >> 5);
            if (len < 7) break;
            p += len; ++frames;
        }
        if (frames < 10 || rate == 0) return q;
        q.ok = true; q.codec = "AAC"; q.vbr = true; q.sampleRate = rate;
        q.seconds = frames * 1024.0 / rate;
        q.kbps = (int) std::lround ((double) (p - start) * 8.0 / q.seconds / 1000.0);
        return q;
    }

    Info pcm (const juce::File& f, const juce::String& codec)
    {
        Info q;
        static thread_local std::unique_ptr<juce::AudioFormatManager> fm;
        if (fm == nullptr) { fm = std::make_unique<juce::AudioFormatManager>(); fm->registerFormat (new juce::WavAudioFormat(), false);
                             fm->registerFormat (new juce::AiffAudioFormat(), false); fm->registerFormat (new juce::FlacAudioFormat(), false); }
        std::unique_ptr<juce::AudioFormatReader> r (fm->createReaderFor (f));
        if (r == nullptr || r->sampleRate <= 0) return q;
        q.ok = true; q.codec = codec; q.lossless = true;
        q.sampleRate = (int) r->sampleRate; q.bits = (int) r->bitsPerSample;
        q.seconds = (double) r->lengthInSamples / r->sampleRate;
        return q;
    }
}

Info probe (const juce::File& f)
{
    const auto ext = f.getFileExtension().toLowerCase();
    Info q;
    if (ext == ".mp3")
    {
        double secs = 0; int sr = 0;
        if (probeMp3Bitrate (f, q.kbps, q.vbr, &secs, &sr)) { q.ok = true; q.codec = "MP3"; q.seconds = secs; q.sampleRate = sr; }
    }
    else if (ext == ".flac") q = pcm (f, "FLAC");
    else if (ext == ".wav") q = pcm (f, "WAV");
    else if (ext == ".aif" || ext == ".aiff") q = pcm (f, "AIFF");
    else if (ext == ".m4a" || ext == ".mp4" || ext == ".alac") q = mp4 (f);
    else if (ext == ".aac") q = adts (f);
    if (q.codec.isEmpty()) q.codec = ext.substring (1).toUpperCase();
    return q;
}

bool allowed (const Info& q, const juce::File& f, int mp3Min, int aacMin, juce::String& why)
{
    if (! q.ok)
    {
        const auto ext = f.getFileExtension().toLowerCase();
        static const juce::StringArray known { ".mp3", ".m4a", ".mp4", ".aac", ".flac", ".wav", ".aif", ".aiff", ".alac" };
        why = known.contains (ext)
                  ? "couldn't read it (damaged or copy-protected)"
                  : ext.substring (1).toUpperCase() + " isn't on the list (MP3 320, AAC 256+, FLAC, WAV, AIFF, ALAC)";
        return false;
    }
    if (q.lossless) return true;
    if (q.codec == "MP3")
    {
        if (q.kbps >= mp3Min) return true;
        why = "MP3 at " + juce::String (q.kbps) + " kbps" + (q.vbr ? " (VBR average)" : "") + " - only " + juce::String (mp3Min) + " kbps MP3s";
        return false;
    }
    if (q.codec == "AAC")
    {
        if (q.kbps >= (int) std::floor (aacMin * 0.95)) return true;
        why = "AAC at " + juce::String (q.kbps) + " kbps - needs " + juce::String (aacMin) + "+";
        return false;
    }
    why = "format not allowed";
    return false;
}
}
