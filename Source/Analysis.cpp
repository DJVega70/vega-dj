#include "Analysis.h"
#include <juce_dsp/juce_dsp.h>
#include <cmath>
#include <cstring>
#include <algorithm>

namespace analysis
{
std::shared_ptr<Track> decode (const juce::File& f, juce::AudioFormatManager& fm, std::atomic<bool>* cancel)
{
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (f));
    if (reader == nullptr || reader->lengthInSamples <= 0 || reader->sampleRate <= 0)
        return {};

    auto t = std::make_shared<Track>();
    t->file = f;
    t->sampleRate = reader->sampleRate;
    const auto len = reader->lengthInSamples;
    if (len > (juce::int64) reader->sampleRate * 60 * 60)   // > 1 hour: refuse (memory)
        return {};
    t->numFrames = len;
    t->audio.setSize (2, (int) len);

    const int chunk = 1 << 16;
    juce::AudioBuffer<float> tmp ((int) juce::jmax (2u, reader->numChannels), chunk);
    for (juce::int64 pos = 0; pos < len; pos += chunk)
    {
        if (cancel != nullptr && cancel->load())
            return {};
        const int n = (int) juce::jmin ((juce::int64) chunk, len - pos);
        tmp.clear();
        reader->read (&tmp, 0, n, pos, true, true);
        t->audio.copyFrom (0, (int) pos, tmp, 0, 0, n);
        t->audio.copyFrom (1, (int) pos, tmp, reader->numChannels > 1 ? 1 : 0, 0, n);
    }
    t->title = f.getFileNameWithoutExtension();
    return t;
}

void computeWaveform (Track& t)
{
    const int cols = (int) (t.numFrames / Track::waveHop) + 1;
    std::vector<float> lo ((size_t) cols, 0.0f), mi ((size_t) cols, 0.0f), hi ((size_t) cols, 0.0f);
    const float a1 = 1.0f - std::exp (-2.0f * juce::MathConstants<float>::pi * 220.0f / (float) t.sampleRate);
    const float a2 = 1.0f - std::exp (-2.0f * juce::MathConstants<float>::pi * 2600.0f / (float) t.sampleRate);
    float l1 = 0, l1b = 0, l2 = 0, l2b = 0;
    auto* L = t.audio.getReadPointer (0);
    auto* R = t.audio.getReadPointer (1);
    for (juce::int64 i = 0; i < t.numFrames; ++i)
    {
        const float x = 0.5f * (L[i] + R[i]);
        l1 += a1 * (x - l1);  l1b += a1 * (l1 - l1b);
        l2 += a2 * (x - l2);  l2b += a2 * (l2 - l2b);
        const size_t c = (size_t) (i / Track::waveHop);
        lo[c] = juce::jmax (lo[c], std::abs (l1b));
        mi[c] = juce::jmax (mi[c], std::abs (l2b - l1b));
        hi[c] = juce::jmax (hi[c], std::abs (x - l2b));
    }
    // each band normalised to its own loud level (98th percentile), so lows / mids / highs all read on real music
    auto level = [] (std::vector<float> v)
    {
        if (v.empty()) return 1.0e-4f;
        const size_t k = (size_t) (v.size() * 0.98);
        std::nth_element (v.begin(), v.begin() + (long) k, v.end());
        return juce::jmax (1.0e-4f, v[k]);
    };
    const float pl = level (lo), pm = level (mi), ph = level (hi);
    auto q = [] (float v, float ref) { return (uint8_t) juce::jlimit (0, 255, (int) std::lround (255.0f * juce::jlimit (0.0f, 1.0f, v / ref))); };
    t.wLow.resize ((size_t) cols); t.wMid.resize ((size_t) cols); t.wHigh.resize ((size_t) cols);
    for (size_t c = 0; c < (size_t) cols; ++c)
    {
        t.wLow[c] = q (lo[c], pl);
        t.wMid[c] = q (mi[c], pm);
        t.wHigh[c] = q (hi[c], ph);
    }
}

// ---------------------------------------------------------------- beats
namespace
{
    float interp (const std::vector<float>& v, double idx)
    {
        if (idx < 0) return 0.0f;
        const size_t i = (size_t) idx;
        if (i + 1 >= v.size()) return 0.0f;
        const float f = (float) (idx - (double) i);
        return v[i] + f * (v[i + 1] - v[i]);
    }
}

std::atomic<bool> fluidBeatgrids { true };

void detectBeats (Track& t, double minBpm)
{
    // onset envelope from two bands (kick region + full band), log energy flux
    const int hop = juce::jmax (256, (int) std::lround (t.sampleRate / 172.0));  // ~172 frames/s
    const double fps = t.sampleRate / hop;
    const int frames = (int) (t.numFrames / hop);
    if (frames < 200) return;

    std::vector<float> onset ((size_t) frames, 0.0f);
    const float aLow = 1.0f - std::exp (-2.0f * juce::MathConstants<float>::pi * 150.0f / (float) t.sampleRate);
    float lp = 0, lp2 = 0, prevLow = 0, prevFull = 0;
    auto* L = t.audio.getReadPointer (0);
    auto* R = t.audio.getReadPointer (1);
    for (int f = 0; f < frames; ++f)
    {
        double eLow = 0, eFull = 0;
        for (int k = 0; k < hop; ++k)
        {
            const juce::int64 i = (juce::int64) f * hop + k;
            const float x = 0.5f * (L[i] + R[i]);
            lp += aLow * (x - lp);  lp2 += aLow * (lp - lp2);
            eLow += lp2 * lp2;
            eFull += x * x;
        }
        const float lowDb = (float) std::log10 (1.0e-9 + eLow / hop);
        const float fullDb = (float) std::log10 (1.0e-9 + eFull / hop);
        onset[(size_t) f] = 2.0f * juce::jmax (0.0f, lowDb - prevLow) + juce::jmax (0.0f, fullDb - prevFull);
        prevLow = lowDb; prevFull = fullDb;
    }
    // remove the local mean so sustained loud parts don't dominate
    {
        std::vector<float> o2 (onset.size());
        const int w = (int) fps / 2;
        double acc = 0;
        for (int i = 0; i < frames; ++i)
        {
            acc += onset[(size_t) i];
            if (i >= 2 * w) acc -= onset[(size_t) (i - 2 * w)];
            const int centre = i - w;
            if (centre >= 0) o2[(size_t) centre] = juce::jmax (0.0f, onset[(size_t) centre] - (float) (acc / (2 * w)));
        }
        onset.swap (o2);
    }

    auto score = [&] (double bpm)
    {
        const double lag = 60.0 * fps / bpm;
        double s = 0;
        const int step = 2;
        for (int i = 0; i < frames; i += step)
        {
            const float o = onset[(size_t) i];
            if (o <= 0) continue;
            s += o * (interp (onset, i + lag) + 0.5f * interp (onset, i + 2 * lag) + 0.35f * interp (onset, i + 4 * lag));
        }
        return s;
    };

    double best = 0, bestScore = -1;
    for (double bpm = minBpm; bpm < 2 * minBpm; bpm += 0.25)
    {
        // gentle prior around house / club tempos
        const double prior = std::exp (-0.5 * std::pow (std::log2 (bpm / 124.0) / 0.6, 2.0));
        const double s = score (bpm) * (0.75 + 0.25 * prior);
        if (s > bestScore) { bestScore = s; best = bpm; }
    }
    // refine with a whole-track comb: the tempo whose beat grid lines up with the most onsets, at its best phase
    auto comb = [&] (double bpm, double& bestPhaseOut)
    {
        const double period = 60.0 * fps / bpm;
        double bestS = -1;
        for (double ph = 0; ph < period; ph += 0.5)
        {
            double s = 0;
            for (double x = ph; x < frames - 1; x += period)
                s += interp (onset, x);
            if (s > bestS) { bestS = s; bestPhaseOut = ph; }
        }
        return bestS;
    };
    double refined = best, refScore = -1, ph = 0;
    for (double bpm = best - 0.4; bpm <= best + 0.4; bpm += 0.02)
    {
        const double s = comb (bpm, ph);
        if (s > refScore) { refScore = s; refined = bpm; }
    }
    for (double bpm = refined - 0.02; bpm <= refined + 0.02; bpm += 0.002)
    {
        const double s = comb (bpm, ph);
        if (s > refScore) { refScore = s; refined = bpm; }
    }
    if (std::abs (refined - std::round (refined)) < 0.05) refined = std::round (refined);
    else refined = std::round (refined * 100.0) / 100.0;

    // grid phase at the final tempo (sub-frame)
    const double period = 60.0 * fps / refined;
    double bestPhase = 0, bestP = -1;
    for (double p = 0; p < period; p += 0.1)
    {
        double s = 0;
        for (double x = p; x < frames - 1; x += period)
            s += interp (onset, x);
        if (s > bestP) { bestP = s; bestPhase = p; }
    }
    t.bpm = refined;
    t.firstBeat = juce::jmax (0.0, bestPhase / fps);
    if (t.firstBeat > 60.0 / refined - 0.03) t.firstBeat = juce::jmax (0.0, t.firstBeat - 60.0 / refined);

    // ---- Fluid Beatgrid: follow the beat through the track. A live drummer drifts; a programmed track doesn't.
    t.beatMap.clear();
    t.fluid.store (false);
    t.mapShift.store (0);
    if (! fluidBeatgrids.load()) return;
    {
        std::vector<double> beats;          // onset frames
        double per = period;
        double x = t.firstBeat * fps;
        auto local = [&] (double c) { double s = 0; for (int j = 0; j < 4; ++j) s += interp (onset, c + j * per) * (1.0 - 0.15 * j); return s; };
        while (x < frames - 4 * per)
        {
            const double win = 0.08 * per;
            double bestC = x, bestS = -1;
            for (double c = x - win; c <= x + win; c += 0.25)
            {
                const double d = (c - x) / win;
                const double sc = local (c) * (1.0 - 0.35 * d * d);   // prefer the prediction
                if (sc > bestS) { bestS = sc; bestC = c; }
            }
            const double expect = local (x);
            const double c = bestS > 1.15 * expect + 1.0e-6 ? bestC : x;   // weak evidence: keep the prediction
            if (! beats.empty())
                per = juce::jlimit (period * 0.85, period * 1.15, 0.8 * per + 0.2 * (c - beats.back()));
            beats.push_back (c);
            x = c + per;
        }
        const auto n = beats.size();
        if (n >= 64)
        {
            // straight-line fit = constant tempo; residual says how much the tempo really moves
            double sk = 0, sb = 0, skk = 0, skb = 0;
            for (size_t k = 0; k < n; ++k) { sk += (double) k; sb += beats[k]; skk += (double) k * k; skb += (double) k * beats[k]; }
            const double slope = (n * skb - sk * sb) / (n * skk - sk * sk), icpt = (sb - slope * sk) / n;
            // smooth the tracked beats (kills per-hit jitter, keeps drift)
            std::vector<double> sm (n);
            for (size_t k = 0; k < n; ++k)
            {
                const size_t a0 = k >= 4 ? k - 4 : 0, a1 = juce::jmin (n - 1, k + 4);
                double accR = 0;
                for (size_t j = a0; j <= a1; ++j) accR += beats[j] - (icpt + slope * (double) j);
                sm[k] = icpt + slope * (double) k + accR / (double) (a1 - a0 + 1);
            }
            double worst = 0, rms = 0;
            for (size_t k = 0; k < n; ++k)
            {
                const double r = (sm[k] - (icpt + slope * (double) k)) / fps;
                worst = juce::jmax (worst, std::abs (r)); rms += r * r;
            }
            rms = std::sqrt (rms / (double) n);
            // how many tracked beats a straight grid already hits: programmed music is near 100 % even when the tracker wobbles
            int onLine = 0;
            for (size_t k = 0; k < n; ++k) if (std::abs (beats[k] - (icpt + slope * (double) k)) / fps < 0.030) ++onLine;
            const bool straightFits = onLine > (int) (0.6 * (double) n);
            if (worst > 0.05 && rms > 0.02 && ! straightFits)
            {
                t.beatMap.reserve (n);
                for (size_t k = 0; k < n; ++k) t.beatMap.push_back ((sm[k] - sm[0]) / fps);
                t.firstBeat = sm[0] / fps;
                t.bpm = std::round (60.0 * fps / slope * 100.0) / 100.0;   // average tempo for display / suggestions
                t.fluid.store (true);
            }
        }
    }
}

// ---------------------------------------------------------------- key
void detectKey (Track& t)
{
    // mono, decimated to ~11 kHz
    const int dec = juce::jmax (1, (int) std::lround (t.sampleRate / 11025.0));
    const double sr = t.sampleRate / dec;
    const juce::int64 n = t.numFrames / dec;
    if (n < 8192) return;
    std::vector<float> mono ((size_t) n);
    auto* L = t.audio.getReadPointer (0);
    auto* R = t.audio.getReadPointer (1);
    float lp = 0;
    const float a = 1.0f - std::exp (-2.0f * juce::MathConstants<float>::pi * 4000.0f / (float) t.sampleRate);
    for (juce::int64 i = 0, j = 0; j < n; ++j)
        for (int k = 0; k < dec; ++k, ++i)
        {
            lp += a * (0.5f * (L[i] + R[i]) - lp);
            if (k == 0) mono[(size_t) j] = lp;
        }

    constexpr int order = 12, size = 1 << order;
    juce::dsp::FFT fft (order);
    juce::dsp::WindowingFunction<float> win (size, juce::dsp::WindowingFunction<float>::hann);
    std::vector<float> buf (2 * size);
    double chroma[12] = {};
    const juce::int64 hop = size;
    for (juce::int64 start = 0; start + size < n; start += hop)
    {
        std::fill (buf.begin(), buf.end(), 0.0f);
        std::copy (mono.begin() + start, mono.begin() + start + size, buf.begin());
        win.multiplyWithWindowingTable (buf.data(), size);
        fft.performFrequencyOnlyForwardTransform (buf.data());
        double frame[12] = {};
        for (int b = 1; b < size / 2; ++b)
        {
            const double f = b * sr / size;
            if (f < 100.0 || f > 2500.0) continue;          // skip the kick / sub region and the hats
            const double midi = 69.0 + 12.0 * std::log2 (f / 440.0);
            if (std::abs (midi - std::round (midi)) > 0.3) continue;
            const int pc = ((int) std::lround (midi) % 12 + 12) % 12;
            frame[pc] += std::sqrt ((double) buf[(size_t) b]);
        }
        double mx = 1.0e-9;
        for (auto v : frame) mx = juce::jmax (mx, v);
        for (int i = 0; i < 12; ++i) chroma[i] += frame[i] / mx;
    }

    static const double major[12] { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
    static const double minor[12] { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };
    auto corr = [&] (const double* prof, int root)
    {
        double mx = 0, my = 0;
        for (int i = 0; i < 12; ++i) { mx += chroma[i]; my += prof[i]; }
        mx /= 12; my /= 12;
        double sxy = 0, sxx = 0, syy = 0;
        for (int i = 0; i < 12; ++i)
        {
            const double x = chroma[(i + root) % 12] - mx, y = prof[i] - my;
            sxy += x * y; sxx += x * x; syy += y * y;
        }
        return sxy / std::sqrt (sxx * syy + 1e-12);
    };
    double best = -2; int key = -1;
    for (int r = 0; r < 12; ++r)
    {
        const double cM = corr (major, r), cm = corr (minor, r);
        if (cM > best) { best = cM; key = r; }
        if (cm > best) { best = cm; key = r + 12; }
    }
    t.key = key;
}

void computeEnergy (Track& t)
{
    // loudness (RMS over 1 s windows, quietest 20 % ignored) + how much of it is low end, mapped to 1..10
    const int win = (int) t.sampleRate;
    std::vector<double> rms;
    auto* L = t.audio.getReadPointer (0);
    auto* R = t.audio.getReadPointer (1);
    for (juce::int64 s = 0; s + win <= t.numFrames; s += win)
    {
        double acc = 0;
        for (int i = 0; i < win; i += 4) { const double x = 0.5 * (L[s + i] + R[s + i]); acc += x * x; }
        rms.push_back (std::sqrt (acc / (win / 4)));
    }
    if (rms.empty()) return;
    std::sort (rms.begin(), rms.end());
    double sum = 0; int n = 0;
    for (size_t i = rms.size() / 5; i < rms.size(); ++i) { sum += rms[i]; ++n; }
    const double db = juce::Decibels::gainToDecibels (sum / juce::jmax (1, n), -80.0);
    t.energy = juce::jlimit (1, 10, (int) std::lround ((db + 24.0) / 16.0 * 9.0 + 1.0));
}

void computeLoudness (Track& t)
{
    t.gainKnown = true;
    t.gainDb = 0.0f;
    if (t.numFrames < (juce::int64) (t.sampleRate * 0.5)) return;
    // K-weighting: high shelf (+4 dB above ~1.5 kHz) then high-pass (~38 Hz)
    juce::IIRFilter shelf[2], hp[2];
    const auto sc = juce::IIRCoefficients::makeHighShelf (t.sampleRate, 1500.0, 0.71, juce::Decibels::decibelsToGain (4.0f));
    const auto hc = juce::IIRCoefficients::makeHighPass (t.sampleRate, 38.0, 0.5);
    for (int c = 0; c < 2; ++c) { shelf[c].setCoefficients (sc); hp[c].setCoefficients (hc); }
    const int block = (int) (t.sampleRate * 0.4), hop = block / 4;   // 400 ms blocks, 75 % overlap
    std::vector<double> sq ((size_t) (t.numFrames / hop + 1), 0.0);
    float peak = 0.0f;
    std::vector<float> tmp ((size_t) hop);
    for (int c = 0; c < 2; ++c)
    {
        const float* x = t.audio.getReadPointer (c);
        size_t k = 0;
        for (juce::int64 s = 0; s + hop <= t.numFrames; s += hop, ++k)
        {
            for (int i = 0; i < hop; ++i) { tmp[(size_t) i] = x[s + i]; peak = juce::jmax (peak, std::abs (x[s + i])); }
            shelf[c].processSamples (tmp.data(), hop);
            hp[c].processSamples (tmp.data(), hop);
            double acc = 0;
            for (auto v : tmp) acc += (double) v * v;
            sq[k] += acc;
        }
    }
    std::vector<double> blocks;   // mean square per 400 ms block (sum of both channels)
    for (size_t k = 0; k + 4 <= sq.size(); ++k) blocks.push_back ((sq[k] + sq[k + 1] + sq[k + 2] + sq[k + 3]) / (double) (hop * 4));
    auto lufs = [] (double ms) { return -0.691 + 10.0 * std::log10 (juce::jmax (1.0e-12, ms)); };
    double sum = 0; int n = 0;
    for (auto b : blocks) if (lufs (b) > -70.0) { sum += b; ++n; }
    if (n == 0) return;
    const double rel = lufs (sum / n) - 10.0;
    sum = 0; n = 0;
    for (auto b : blocks) if (lufs (b) > -70.0 && lufs (b) > rel) { sum += b; ++n; }
    if (n == 0) return;
    t.loudness = (float) lufs (sum / n);
    float g = juce::jlimit (-12.0f, 6.0f, referenceLufs - t.loudness);
    const float peakDb = juce::Decibels::gainToDecibels (peak, -100.0f);
    if (g > 0.0f) g = juce::jmin (g, juce::jmax (0.0f, -1.0f - peakDb));   // a boost never pushes the peaks past -1 dBFS
    t.gainDb = g;
}

std::vector<Phrase> detectPhrases (const Track& t)
{
    std::vector<Phrase> out;
    if (t.bpm <= 0 || t.numFrames <= 0) return out;
    const double len = t.lengthSeconds();
    // phrase lines every 32 beats on the (possibly fluid) grid, first one at/after 0
    double k = std::ceil (t.beatAt (0.0) / 32.0 - 1.0e-6) * 32.0;
    const double first = t.timeAtBeat (k);
    std::vector<double> starts;
    if (first > 0.5) starts.push_back (0.0);
    for (double s0 = first; s0 < len - 1.0; k += 32.0, s0 = t.timeAtBeat (k)) starts.push_back (s0);
    if (starts.size() < 2) return out;

    // per block: full-band RMS and low-band (kick / bass) RMS
    const float a = 1.0f - std::exp (-2.0f * juce::MathConstants<float>::pi * 120.0f / (float) t.sampleRate);
    auto* L = t.audio.getReadPointer (0);
    auto* R = t.audio.getReadPointer (1);
    const size_t n = starts.size();
    std::vector<double> full (n, 0.0), low (n, 0.0);
    for (size_t b = 0; b < n; ++b)
    {
        const auto i0 = (juce::int64) (starts[b] * t.sampleRate);
        const auto i1 = juce::jmin (t.numFrames, (juce::int64) ((b + 1 < n ? starts[b + 1] : len) * t.sampleRate));
        double ef = 0, el = 0; float lp = 0, lp2 = 0; juce::int64 cnt = 0;
        for (juce::int64 i = i0; i < i1; i += 2)
        {
            const float x = 0.5f * (L[i] + R[i]);
            lp += a * (x - lp); lp2 += a * (lp - lp2);
            ef += x * x; el += lp2 * lp2; ++cnt;
        }
        full[b] = std::sqrt (ef / juce::jmax ((juce::int64) 1, cnt));
        low[b] = std::sqrt (el / juce::jmax ((juce::int64) 1, cnt));
    }
    auto median = [] (std::vector<double> v) { std::sort (v.begin(), v.end()); return v[v.size() / 2]; };
    const double medFull = juce::jmax (1.0e-6, median (full)), medLow = juce::jmax (1.0e-6, median (low));
    std::vector<int> kind (n, Phrase::chorus);
    auto isFull = [&] (size_t b) { return low[b] > 0.6 * medLow && full[b] > 0.75 * medFull; };

    size_t firstFull = 0; while (firstFull < n && ! isFull (firstFull)) ++firstFull;
    size_t lastFull = n; while (lastFull > 0 && ! isFull (lastFull - 1)) --lastFull;
    if (firstFull >= lastFull) { firstFull = 0; lastFull = n; }

    // loudest full blocks = CHORUS, other full blocks = UP, kick-less middle blocks = DOWN
    std::vector<double> fullLevels;
    for (size_t b = firstFull; b < lastFull; ++b) if (isFull (b)) fullLevels.push_back (full[b]);
    std::sort (fullLevels.begin(), fullLevels.end());
    const double chorusLevel = fullLevels.empty() ? 0.0 : fullLevels[(size_t) (fullLevels.size() * 0.45)];
    for (size_t b = 0; b < n; ++b)
    {
        if (b < firstFull) kind[b] = Phrase::intro;
        else if (b >= lastFull) kind[b] = Phrase::outro;
        else if (low[b] < 0.45 * medLow) kind[b] = Phrase::down;
        else if (! isFull (b) || full[b] < chorusLevel) kind[b] = Phrase::up;
        else kind[b] = Phrase::chorus;
    }
    // the block right after a breakdown that is not yet full is the build: UP
    for (size_t b = 1; b < n; ++b)
        if (kind[b - 1] == Phrase::down && kind[b] == Phrase::chorus && full[b] < medFull) kind[b] = Phrase::up;

    for (size_t b = 0; b < n; ++b)
    {
        const double e = b + 1 < n ? starts[b + 1] : len;
        if (! out.empty() && out.back().kind == kind[b]) out.back().end = e;
        else out.push_back ({ kind[b], starts[b], e });
    }
    return out;
}

juce::String keyName (int key)
{
    if (key < 0) return "-";
    static const char* names[] { "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    return juce::String (names[key % 12]) + (key >= 12 ? "m" : "");
}

juce::String camelot (int key)
{
    if (key < 0) return "-";
    const int pc = key % 12;
    const bool isMinor = key >= 12;
    const int rel = isMinor ? (pc + 3) % 12 : pc;
    const int num = ((rel * 7) % 12 + 7) % 12 + 1;
    return juce::String (num) + (isMinor ? "A" : "B");
}

int shiftKey (int key, int semitones)
{
    if (key < 0) return -1;
    const int pc = ((key % 12 + semitones) % 12 + 12) % 12;
    return pc + (key >= 12 ? 12 : 0);
}
}
