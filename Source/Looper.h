#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <atomic>
#include <vector>

/** djay-style 4-layer looper. Layers record 1/2/4/8 bars of the master mix or one channel, starting on the
    next bar of the sync master, and loop in time with it. Control methods: any thread; process(): audio thread. */
class Looper
{
public:
    static constexpr int numLayers = 4;
    enum State { empty = 0, armed, recording, playing };

    void prepare (double sampleRate);
    /** src: the selected source this block. out: added to (the master bus). masterPhraseBeat: master beat inside its
        32-beat phrase (bars line up with the master); masterBpm <= 0 = nothing playing (looper keeps its last tempo). */
    void process (const float* srcL, const float* srcR, float* outL, float* outR, int n, double masterBpm, double masterPhraseBeat);

    // controls
    void press (int layer) { if (layer >= 0 && layer < numLayers) layers[(size_t) layer].cmd.store (1); }
    void clear (int layer) { if (layer >= 0 && layer < numLayers) layers[(size_t) layer].cmd.store (2); }
    void clearAll() { for (int i = 0; i < numLayers; ++i) clear (i); }
    std::atomic<int> lengthBars { 2 };      // 1, 2, 4, 8
    std::atomic<int> source { 0 };          // 0 MASTER, 1-4 CH1-CH4
    std::atomic<float> volume { 0.8f };

    // state for the UI
    int state (int l) const { return layers[(size_t) l].st.load(); }
    bool muted (int l) const { return layers[(size_t) l].muted.load(); }
    float progress (int l) const { return layers[(size_t) l].progress.load(); }
    int bars (int l) const { return layers[(size_t) l].barsOut.load(); }
    bool running() const { return clockRunning.load(); }

private:
    struct Layer
    {
        std::vector<float> l, r;
        std::atomic<int> st { empty }, cmd { 0 }, barsOut { 0 };
        std::atomic<bool> muted { false };
        std::atomic<float> progress { 0.0f };
        juce::int64 len = 0, recPos = 0;
        double start = 0, beats = 8;
        float gain = 0.0f;
    };
    std::array<Layer, numLayers> layers;
    double sr = 48000.0, clock = 0.0, bpm = 120.0;
    std::atomic<bool> clockRunning { false };
    juce::int64 capacity = 0;
};
