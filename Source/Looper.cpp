#include "Looper.h"
#include <cmath>

void Looper::prepare (double rate)
{
    if (std::abs (rate - sr) < 1.0 && capacity > 0) return;
    sr = rate;
    capacity = (juce::int64) (sr * 60.0 / 70.0 * 32.0);     // 8 bars down to 70 BPM
    for (auto& L : layers)
    {
        L.l.assign ((size_t) capacity, 0.0f);
        L.r.assign ((size_t) capacity, 0.0f);
        L.st.store (empty); L.len = 0; L.recPos = 0; L.gain = 0.0f;
    }
}

void Looper::process (const float* srcL, const float* srcR, float* outL, float* outR, int n, double masterBpm, double phraseBeat)
{
    if (capacity <= 0) return;
    bool anyRecording = false;
    for (auto& L : layers) anyRecording |= L.st.load() == recording;

    // the clock follows the sync master's bars (a hard step only when not recording, e.g. a new master deck)
    if (masterBpm > 0)
    {
        bpm = masterBpm;
        if (! clockRunning.load()) { clock = phraseBeat; clockRunning.store (true); }
        double d = phraseBeat - (clock - std::floor (clock / 32.0) * 32.0);
        while (d >= 16.0) d -= 32.0;
        while (d < -16.0) d += 32.0;
        if (std::abs (d) > 0.25 && ! anyRecording) clock += d;
        else clock += juce::jlimit (-0.01, 0.01, d * 0.1);
    }
    else
    {
        bool any = false;
        for (auto& L : layers) any |= L.st.load() != empty;
        if (! any) clockRunning.store (false);
    }
    const double db = bpm / 60.0 / sr;

    // commands
    const int barsNow = lengthBars.load();
    for (auto& L : layers)
    {
        const int c = L.cmd.exchange (0);
        if (c == 2) { L.st.store (empty); L.muted.store (false); continue; }
        if (c != 1) continue;
        switch (L.st.load())
        {
            case empty:
                if (! clockRunning.load()) break;                 // nothing playing: nothing to lock to
                L.beats = 4.0 * juce::jlimit (1, 8, barsNow);
                L.start = (std::floor (clock / 4.0 + 1.0e-6) + 1.0) * 4.0;   // next bar
                L.barsOut.store (barsNow);
                L.st.store (armed);
                break;
            case armed:
            case recording: L.st.store (empty); break;           // cancel
            case playing: L.muted.store (! L.muted.load()); break;
            default: break;
        }
    }

    const float vol = volume.load();
    for (auto& L : layers)
    {
        int st = L.st.load();
        if (st == empty) { L.gain = 0.0f; L.progress.store (0.0f); continue; }
        const float target = (st == playing && ! L.muted.load()) ? vol : 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const double c = clock + i * db;
            if (st == armed && c >= L.start) { st = recording; L.recPos = 0; }
            if (st == recording)
            {
                if (c >= L.start + L.beats || L.recPos >= capacity)
                {
                    L.len = juce::jmax ((juce::int64) 1, L.recPos);
                    st = playing; L.gain = 0.0f;
                }
                else
                {
                    L.l[(size_t) L.recPos] = srcL[i];
                    L.r[(size_t) L.recPos] = srcR[i];
                    ++L.recPos;
                    continue;
                }
            }
            if (st == playing)
            {
                L.gain += (target - L.gain) * 0.002f;
                if (L.gain < 1.0e-5f && target <= 0.0f) continue;
                double ph = (c - L.start) / L.beats;
                ph -= std::floor (ph);
                const double x = ph * (double) L.len;
                const auto k = (juce::int64) x;
                const float f = (float) (x - (double) k);
                const auto k1 = k + 1 < L.len ? k + 1 : 0;
                outL[i] += L.gain * (L.l[(size_t) k] + f * (L.l[(size_t) k1] - L.l[(size_t) k]));
                outR[i] += L.gain * (L.r[(size_t) k] + f * (L.r[(size_t) k1] - L.r[(size_t) k]));
            }
        }
        L.st.store (st);
        const double c = clock + n * db;
        if (st == recording) L.progress.store ((float) juce::jlimit (0.0, 1.0, (c - L.start) / L.beats));
        else if (st == playing) { double ph = (c - L.start) / L.beats; L.progress.store ((float) (ph - std::floor (ph))); }
        else L.progress.store (0.0f);
    }
    clock += n * db;
}
