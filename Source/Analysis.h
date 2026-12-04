#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <atomic>
#include <memory>
#include <vector>

/** A phrase section (8-bar blocks merged): what rekordbox calls Intro / Up / Down / Chorus / Outro. */
struct Phrase
{
    enum Kind { intro = 0, up, down, chorus, outro, count };
    int kind = intro;
    double start = 0, end = 0;     // seconds
    static const char* name (int k) { static const char* n[] { "INTRO", "UP", "DOWN", "CHORUS", "OUTRO" }; return n[k < 0 || k >= count ? 0 : k]; }
};

/** Separated stems for a loaded track: vocals + drums, interleaved stereo 16-bit at the track's rate.
    Instrumental = mix - vocals - drums, so muting is exact when nothing is muted. */
struct StemAudio
{
    std::vector<int16_t> vocals, drums;
    juce::int64 frames = 0;
};

/** A decoded track in memory, with its analysis (beat grid, key, coloured waveform). */
struct Track
{
    juce::File file;
    juce::String title, artist;
    double sampleRate = 44100.0;
    juce::AudioBuffer<float> audio;          // always 2 channels
    juce::int64 numFrames = 0;

    static constexpr int waveHop = 256;      // frames per waveform column
    std::vector<uint8_t> wLow, wMid, wHigh;  // 0..255 per column

    double bpm = 0.0;          // detected (or cached) tempo
    double firstBeat = 0.0;    // seconds, first downbeat of the grid
    int key = -1;              // 0..11 major (C = 0), 12..23 minor, -1 unknown
    int energy = 0;            // 1..10 (0 = unknown)

    std::vector<double> hotCues = std::vector<double> (16, -1.0);   // seconds, -1 = empty
    std::vector<double> memoryCues;                                 // seconds
    std::vector<Phrase> phrases;                                    // filled by detectPhrases (message thread)

    // stems arrive after loading (message thread sets them once; the audio thread only reads the pointer)
    std::atomic<StemAudio*> stems { nullptr };
    std::unique_ptr<StemAudio> stemsOwner;

    double lengthSeconds() const { return numFrames / sampleRate; }
    double beatFrames() const { return bpm > 0 ? 60.0 / bpm * sampleRate : 0.0; }
};

namespace analysis
{
    /** Decodes a whole file to stereo float. Returns null on failure or when cancelled. */
    std::shared_ptr<Track> decode (const juce::File&, juce::AudioFormatManager&, std::atomic<bool>* cancel = nullptr);

    void computeWaveform (Track&);
    /** Finds tempo + grid phase. range: tempos are folded into [minBpm, 2 * minBpm). */
    void detectBeats (Track&, double minBpm = 78.0);
    void detectKey (Track&);
    void computeEnergy (Track&);
    /** 8-bar phrase analysis on the beat grid. Needs bpm + firstBeat. Cheap: rerun after a grid edit. */
    std::vector<Phrase> detectPhrases (const Track&);

    juce::String keyName (int key);       // "Am", "C#"
    juce::String camelot (int key);       // "8A"
    int shiftKey (int key, int semitones);
}
