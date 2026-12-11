#pragma once
#include <algorithm>
#include <cmath>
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
    float loudness = 0.0f;     // LUFS (integrated, gated), set by computeLoudness
    float gainDb = 0.0f;       // AUTO GAIN: brings the track to the reference loudness
    bool gainKnown = false;

    std::vector<double> hotCues = std::vector<double> (16, -1.0);   // seconds, -1 = empty
    std::vector<double> memoryCues;                                 // seconds
    std::vector<Phrase> phrases;                                    // filled by detectPhrases (message thread)

    // stems arrive after loading (message thread sets them once; the audio thread only reads the pointer)
    std::atomic<StemAudio*> stems { nullptr };
    std::unique_ptr<StemAudio> stemsOwner;

    // Fluid Beatgrid (live-drummer tracks): beat k of the map sits at firstBeat + beatMap[k] seconds (beatMap[0] = 0).
    // The map is written once before the track is shown and never changes; turning fluid off falls back to bpm.
    std::vector<double> beatMap;
    std::atomic<bool> fluid { false };
    std::atomic<int> mapShift { 0 };     // map beat that counts as beat 0 (SET 1.1 on a fluid grid)

    double lengthSeconds() const { return numFrames / sampleRate; }
    bool usesMap() const { return fluid.load (std::memory_order_relaxed) && beatMap.size() >= 4 && bpm > 0; }
    /** Fractional beat number at a time (0 = the grid's 1.1). */
    double beatAt (double sec) const
    {
        if (bpm <= 0) return 0.0;
        const double t = sec - firstBeat;
        if (! usesMap()) return t * bpm / 60.0;
        const auto& m = beatMap;
        const auto n = m.size();
        double raw;
        if (t <= 0) raw = t / (m[1] - m[0]);
        else if (t >= m[n - 1]) raw = (double) (n - 1) + (t - m[n - 1]) / (m[n - 1] - m[n - 2]);
        else
        {
            const auto k = (size_t) (std::upper_bound (m.begin(), m.end(), t) - m.begin());
            raw = (double) (k - 1) + (t - m[k - 1]) / (m[k] - m[k - 1]);
        }
        return raw - mapShift.load (std::memory_order_relaxed);
    }
    /** Time (seconds) of a fractional beat number. */
    double timeAtBeat (double b) const
    {
        if (bpm <= 0) return firstBeat;
        if (! usesMap()) return firstBeat + b * 60.0 / bpm;
        const auto& m = beatMap;
        const auto n = m.size();
        const double raw = b + mapShift.load (std::memory_order_relaxed);
        if (raw <= 0) return firstBeat + raw * (m[1] - m[0]);
        if (raw >= (double) (n - 1)) return firstBeat + m[n - 1] + (raw - (double) (n - 1)) * (m[n - 1] - m[n - 2]);
        const auto k = (size_t) raw;
        return firstBeat + m[k] + (raw - (double) k) * (m[k + 1] - m[k]);
    }
    /** Tempo at a time (fluid grids drift; constant grids return bpm). */
    double bpmAt (double sec) const
    {
        if (! usesMap()) return bpm;
        const double b = beatAt (sec);
        const double len = timeAtBeat (std::floor (b) + 1.0) - timeAtBeat (std::floor (b));
        return len > 1.0e-3 ? 60.0 / len : bpm;
    }
    /** Tempo averaged over 8 beats: what SYNC follows (a live drummer's single beats wobble; matching each one would warble). */
    double bpmSmooth (double sec) const
    {
        if (! usesMap()) return bpm;
        const double b = beatAt (sec);
        const double len = timeAtBeat (b + 4.0) - timeAtBeat (b - 4.0);
        return len > 1.0e-3 ? 8.0 * 60.0 / len : bpm;
    }
    double beatFrames() const { return bpm > 0 ? 60.0 / bpm * sampleRate : 0.0; }
    double beatFramesAt (double frame) const { const double b = bpmAt (frame / sampleRate); return b > 0 ? 60.0 / b * sampleRate : 0.0; }
};

namespace analysis
{
    /** Decodes a whole file to stereo float. Returns null on failure or when cancelled. */
    std::shared_ptr<Track> decode (const juce::File&, juce::AudioFormatManager&, std::atomic<bool>* cancel = nullptr);

    void computeWaveform (Track&);
    /** Finds tempo + grid phase. range: tempos are folded into [minBpm, 2 * minBpm). */
    void detectBeats (Track&, double minBpm = 78.0);
    /** Fluid Beatgrid analysis for tracks whose tempo drifts (live drummers). On by default. */
    extern std::atomic<bool> fluidBeatgrids;
    void detectKey (Track&);
    void computeEnergy (Track&);
    /** Integrated loudness (ITU BS.1770 style: K-weighting, 400 ms blocks, -70 / -10 LU gates) and the AUTO GAIN
        that brings it to referenceLufs (-12 dB cut at most, +6 dB boost at most, never past -1 dBFS peak). */
    void computeLoudness (Track&);
    constexpr float referenceLufs = -12.0f;
    /** 8-bar phrase analysis on the beat grid. Needs bpm + firstBeat. Cheap: rerun after a grid edit. */
    std::vector<Phrase> detectPhrases (const Track&);

    juce::String keyName (int key);       // "Am", "C#"
    juce::String camelot (int key);       // "8A"
    int shiftKey (int key, int semitones);
}
