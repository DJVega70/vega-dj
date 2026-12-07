#pragma once
#include <juce_audio_formats/juce_audio_formats.h>

/** What's really inside a music file: codec, bitrate / resolution, length - read from the file's own headers,
    so a renamed or mislabelled file can't fool it. Safe on any thread. */
namespace quality
{
    struct Info
    {
        bool ok = false;               // readable and playable
        juce::String codec;            // MP3, AAC, ALAC, FLAC, WAV, AIFF (or the extension when unreadable)
        bool lossless = false, vbr = false;
        int kbps = 0, sampleRate = 0, bits = 0;
        double seconds = 0.0;

        bool hiRes() const { return lossless && (bits > 16 || sampleRate > 48000); }
        juce::String label() const;    // "MP3 320", "MP3 VBR ~245", "AAC 256", "FLAC 24/96 hi-res", "WAV 16/44.1"
        double rank() const;           // higher = better: any lossless above any lossy, hi-res above CD
    };

    Info probe (const juce::File&);

    /** The import rule: MP3 >= mp3Min kbps, AAC >= aacMin kbps (5 % leeway - encoders land just under their target),
        any lossless (FLAC / WAV / AIFF / ALAC, hi-res included). why = the reason when not allowed. */
    bool allowed (const Info&, const juce::File&, int mp3Min, int aacMin, juce::String& why);
}
