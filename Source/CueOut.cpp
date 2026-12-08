#include "CueOut.h"

void CueOut::push (const float* l, const float* r, int n)
{
    const int w = writePos.load (std::memory_order_relaxed), rd = readPos.load (std::memory_order_acquire);
    if (w - rd + n > ringSize - 16) { ++overruns; return; }   // reader stalled: drop this block rather than overwrite
    for (int i = 0; i < n; ++i)
    {
        const int idx = (w + i) & (ringSize - 1);
        ring.setSample (0, idx, l[i]);
        ring.setSample (1, idx, r != nullptr ? r[i] : l[i]);
    }
    writePos.store (w + n, std::memory_order_release);
}

namespace
{
    // 4-point cubic (Catmull-Rom) between y1 and y2
    inline float cubic (float y0, float y1, float y2, float y3, float t)
    {
        const float a = -0.5f * y0 + 1.5f * y1 - 1.5f * y2 + 0.5f * y3;
        const float b = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
        const float c = -0.5f * y0 + 0.5f * y2;
        return ((a * t + b) * t + c) * t + y1;
    }
}

void CueOut::pull (float* l, float* r, int n, double outRate)
{
    if (outRate != outRateNow) { outRateNow = outRate; primed = false; }
    // keep about 2.5 blocks (of the larger side) plus 8 ms in the buffer
    targetFill = juce::jmax (512, (int) (n * 2.5 * sourceRate.load() / outRate) + (int) (0.008 * sourceRate.load()));

    int rd = readPos.load (std::memory_order_relaxed);
    const int avail = writePos.load (std::memory_order_acquire) - rd;
    if (! primed)
    {
        if (avail < targetFill) { juce::FloatVectorOperations::clear (l, n); juce::FloatVectorOperations::clear (r, n); return; }
        // start with exactly the target amount buffered
        rd += avail - targetFill;
        frac = 0.0; ratioSmooth = 1.0; primed = true;
        for (int k = 0; k < 4; ++k) { lastL[k] = lastR[k] = 0.0f; }
    }

    // drift control: read a touch faster when too full, slower when too empty (at most +-0.5 %)
    const double nominal = sourceRate.load() / outRate;
    const double err = (double) ((writePos.load (std::memory_order_acquire) - rd) - targetFill) / (double) targetFill;
    ratioSmooth += (juce::jlimit (-0.005, 0.005, err * 0.01) - (ratioSmooth - 1.0)) * 0.05;
    const double ratio = nominal * ratioSmooth;
    currentRatio.store (ratioSmooth);

    const int need = (int) std::ceil (frac + n * ratio) + 2;
    if (writePos.load (std::memory_order_acquire) - rd < need)
    {
        ++underruns;
        primed = false;
        juce::FloatVectorOperations::clear (l, n); juce::FloatVectorOperations::clear (r, n);
        readPos.store (rd, std::memory_order_release);
        return;
    }

    auto at = [this, rd] (int ch, int i) -> float
    {
        // i = -1 .. : sample i relative to the read position; i < 0 comes from the history kept from the last block
        if (i < 0) return ch == 0 ? lastL[3 + i + 1] : lastR[3 + i + 1];
        return ring.getSample (ch, (rd + i) & (ringSize - 1));
    };
    double pos = frac;
    for (int i = 0; i < n; ++i)
    {
        const int p = (int) pos;
        const float t = (float) (pos - p);
        l[i] = cubic (at (0, p - 1), at (0, p), at (0, p + 1), at (0, p + 2), t);
        r[i] = cubic (at (1, p - 1), at (1, p), at (1, p + 1), at (1, p + 2), t);
        pos += ratio;
    }
    const int used = (int) pos;
    frac = pos - used;
    float hl[4], hr[4];
    for (int k = 0; k < 4; ++k) { hl[k] = at (0, used - 4 + k); hr[k] = at (1, used - 4 + k); }   // history for the next block
    for (int k = 0; k < 4; ++k) { lastL[k] = hl[k]; lastR[k] = hr[k]; }
    readPos.store (rd + used, std::memory_order_release);
}

void CueOut::audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int numOut, int n,
                                               const juce::AudioIODeviceCallbackContext&)
{
    if (numOut <= 0 || out[0] == nullptr) return;
    float* r = numOut > 1 && out[1] != nullptr ? out[1] : nullptr;
    if (r == nullptr) { monoTmp.resize ((size_t) juce::jmax ((int) monoTmp.size(), n)); pull (out[0], monoTmp.data(), n, outRateNow); }
    else pull (out[0], r, n, outRateNow);
    for (int c = 2; c < numOut; ++c) if (out[c] != nullptr) juce::FloatVectorOperations::clear (out[c], n);
}

void CueOut::audioDeviceAboutToStart (juce::AudioIODevice* d)
{
    outRateNow = d->getCurrentSampleRate();
    primed = false;
}

juce::String CueOut::open (juce::AudioIODeviceType& type, const juce::String& name, double preferredRate)
{
    close();
    type.scanForDevices();
    device.reset (type.createDevice (name, {}));
    if (device == nullptr) return "Couldn't find \"" + name + "\"";
    double rate = 0;
    for (auto sr : device->getAvailableSampleRates()) if (std::abs (sr - preferredRate) < 1.0) rate = sr;
    if (rate == 0 && ! device->getAvailableSampleRates().isEmpty()) rate = device->getAvailableSampleRates()[0];
    monoTmp.assign (16384, 0.0f);
    juce::BigInteger outs; outs.setRange (0, 2, true);
    const auto err = device->open ({}, outs, rate, device->getDefaultBufferSize());
    if (err.isNotEmpty()) { device.reset(); return "Couldn't open \"" + name + "\": " + err; }
    underruns = 0; overruns = 0;
    readPos.store (writePos.load());
    device->start (this);
    running = true;
    return {};
}

void CueOut::close()
{
    running = false;
    if (device != nullptr) { device->stop(); device->close(); device.reset(); }
}
