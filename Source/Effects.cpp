#include "Effects.h"
#include <cmath>
#include <cstring>
#include <algorithm>

namespace fx
{
void SoftLimiter::prepare (double sr)
{
    la = juce::jmax (8, (int) (sr * 0.002));
    dl.assign ((size_t) la + 1, 0.0f); dr.assign ((size_t) la + 1, 0.0f); req.assign ((size_t) la + 1, 1.0f);
    w = 0; env = 1.0f;
    att = 1.0f - std::exp (-7.0f / (float) la);
    rel = 1.0f - std::exp (-1.0f / (float) (0.18 * sr));
}

void SoftLimiter::process (float* L, float* R, int n)
{
    const int size = la + 1;
    for (int i = 0; i < n; ++i)
    {
        const float p = juce::jmax (std::abs (L[i]), std::abs (R[i]));
        const float aim = ceiling * 0.995f;                    // a hair under: the envelope lands before the peak does
        req[(size_t) w] = p > aim ? aim / p : 1.0f;
        dl[(size_t) w] = L[i]; dr[(size_t) w] = R[i];
        float target = 1.0f;
        for (auto g : req) target = juce::jmin (target, g);   // the loudest peak still ahead
        env += (target < env ? att : rel) * (target - env);
        const int r = w + 1 == size ? 0 : w + 1;               // oldest sample = 2 ms ago
        L[i] = juce::jlimit (-ceiling, ceiling, dl[(size_t) r] * env);
        R[i] = juce::jlimit (-ceiling, ceiling, dr[(size_t) r] * env);
        w = r;
    }
}

// ---------------------------------------------------------------- DelayLine
void DelayLine::prepare (int maxFrames)
{
    size = juce::jmax (16, maxFrames);
    buf[0].assign ((size_t) size, 0.0f);
    buf[1].assign ((size_t) size, 0.0f);
    w = 0;
}
void DelayLine::clear()
{
    std::fill (buf[0].begin(), buf[0].end(), 0.0f);
    std::fill (buf[1].begin(), buf[1].end(), 0.0f);
}
void DelayLine::push (float l, float r)
{
    buf[0][(size_t) w] = l;
    buf[1][(size_t) w] = r;
    if (++w >= size) w = 0;
}
float DelayLine::read (int ch, double d) const
{
    d = juce::jlimit (1.0, (double) size - 2.0, d);
    double p = w - d;
    while (p < 0) p += size;
    const int i0 = (int) p;
    const int i1 = (i0 + 1) % size;
    const float f = (float) (p - i0);
    const auto& b = buf[ch];
    return b[(size_t) i0] + f * (b[(size_t) i1] - b[(size_t) i0]);
}

// ---------------------------------------------------------------- PitchShifter
void PitchShifter::prepare (double sr)
{
    window = sr * 0.05;
    dl.prepare ((int) (window * 3));
    phase = 0;
}
void PitchShifter::reset() { dl.clear(); phase = 0; }
void PitchShifter::process (float& l, float& r, double ratio)
{
    dl.push (l, r);
    phase += (1.0 - ratio) / window;
    phase -= std::floor (phase);
    const double p2 = std::fmod (phase + 0.5, 1.0);
    const float g1 = (float) std::sin (juce::MathConstants<double>::pi * phase);
    const float g2 = (float) std::sin (juce::MathConstants<double>::pi * p2);
    const double d1 = 1.0 + phase * window, d2 = 1.0 + p2 * window;
    l = dl.read (0, d1) * g1 + dl.read (0, d2) * g2;
    r = dl.read (1, d1) * g1 + dl.read (1, d2) * g2;
}

// ---------------------------------------------------------------- DjEq
float DjEq::knobToGain (float k)
{
    if (k <= 0.01f) return 0.0f;                                         // kill
    if (k < 0.5f) return juce::Decibels::decibelsToGain (-40.0f * std::pow ((0.5f - k) / 0.5f, 1.3f) * 1.0f);
    return juce::Decibels::decibelsToGain ((k - 0.5f) / 0.5f * 6.0f);
}

void DjEq::prepare (double sr)
{
    juce::dsp::ProcessSpec spec { sr, 4096, 2 };
    for (auto* f : { &lowLP, &lowHP })
    {
        f->prepare (spec); f->setCutoffFrequency (300.0f);
    }
    for (auto* f : { &hiLP, &hiHP })
    {
        f->prepare (spec); f->setCutoffFrequency (4000.0f);
    }
    lowLP.setType (juce::dsp::LinkwitzRileyFilterType::lowpass);
    lowHP.setType (juce::dsp::LinkwitzRileyFilterType::highpass);
    hiLP.setType (juce::dsp::LinkwitzRileyFilterType::lowpass);
    hiHP.setType (juce::dsp::LinkwitzRileyFilterType::highpass);
    for (auto* s : { &gL, &gM, &gH }) { s->reset (sr, 0.02); s->setCurrentAndTargetValue (1.0f); }
}

void DjEq::process (float* L, float* R, int n, float lowK, float midK, float highK)
{
    gL.setTargetValue (knobToGain (lowK));
    gM.setTargetValue (knobToGain (midK));
    gH.setTargetValue (knobToGain (highK));
    float* io[2] { L, R };
    for (int i = 0; i < n; ++i)
    {
        const float a = gL.getNextValue(), b = gM.getNextValue(), c = gH.getNextValue();
        for (int ch = 0; ch < 2; ++ch)
        {
            const float x = io[ch][i];
            const float lo = lowLP.processSample (ch, x);
            const float rest = lowHP.processSample (ch, x);
            const float mid = hiLP.processSample (ch, rest);
            const float hi = hiHP.processSample (ch, rest);
            io[ch][i] = lo * a + mid * b + hi * c;
        }
    }
}

// ---------------------------------------------------------------- ColorFx
void ColorFx::prepare (double s)
{
    sr = s;
    juce::dsp::ProcessSpec spec { sr, 4096, 2 };
    filt.prepare (spec); noiseFilt.prepare (spec); echoFilt.prepare (spec);
    filt.setResonance (1.1f);
    noiseFilt.setResonance (1.4f);
    echoFilt.setResonance (0.8f);
    echo.prepare ((int) (sr * 2.5));
    shifter.prepare (sr);
    amount.reset (sr, 0.03);
    reverb.setSampleRate (sr);
    juce::Reverb::Parameters p; p.roomSize = 0.86f; p.damping = 0.35f; p.wetLevel = 1.0f; p.dryLevel = 0.0f; p.width = 1.0f;
    reverb.setParameters (p);
    wetL.assign (4096, 0.0f); wetR.assign (4096, 0.0f);
}

void ColorFx::process (float* L, float* R, int n, ColorType type, float param, double bpm)
{
    if (type != lastType)
    {
        filt.reset(); noiseFilt.reset(); echoFilt.reset(); echo.clear(); shifter.reset(); reverb.reset(); holdCount = 0;
        lastType = type;
    }
    float x = (param - 0.5f) * 2.0f;                         // -1..+1
    if (std::abs (x) < 0.03f) x = 0.0f;
    amount.setTargetValue (x);
    const bool echoTail = type == ColorType::dubEcho || type == ColorType::space;
    if (x == 0.0f && ! amount.isSmoothing() && ! echoTail)
        return;

    if (type == ColorType::space)
    {
        // SPACE: reverb send, high-passed (right) or low-passed (left) the further the knob turns
        n = juce::jmin (n, (int) wetL.size());
        for (int i = 0; i < n; ++i)
        {
            const float a = amount.getNextValue(), m = std::abs (a);
            filt.setType (a < 0 ? juce::dsp::StateVariableTPTFilterType::lowpass : juce::dsp::StateVariableTPTFilterType::highpass);
            filt.setCutoffFrequency (a < 0 ? 12000.0f * std::pow (300.0f / 12000.0f, m) : 40.0f * std::pow (2500.0f / 40.0f, m));
            wetL[(size_t) i] = filt.processSample (0, L[i] * m);
            wetR[(size_t) i] = filt.processSample (1, R[i] * m);
        }
        reverb.processStereo (wetL.data(), wetR.data(), n);
        for (int i = 0; i < n; ++i) { L[i] += wetL[(size_t) i] * 0.8f; R[i] += wetR[(size_t) i] * 0.8f; }
        return;
    }

    const double beat = 60.0 / (bpm > 0 ? bpm : 120.0) * sr;
    for (int i = 0; i < n; ++i)
    {
        const float a = amount.getNextValue();
        const float m = std::abs (a);
        float l = L[i], r = R[i];
        switch (type)
        {
            case ColorType::filter:
            {
                if (m < 0.001f) break;
                if (a < 0) { filt.setType (juce::dsp::StateVariableTPTFilterType::lowpass);  filt.setCutoffFrequency (20000.0f * std::pow (60.0f / 20000.0f, m)); }
                else       { filt.setType (juce::dsp::StateVariableTPTFilterType::highpass); filt.setCutoffFrequency (20.0f * std::pow (9000.0f / 20.0f, m)); }
                l = filt.processSample (0, l); r = filt.processSample (1, r);
                break;
            }
            case ColorType::dubEcho:
            {
                const double d = beat * 0.75;
                const float wl = echo.read (0, d), wr = echo.read (1, d);
                echoFilt.setType (a < 0 ? juce::dsp::StateVariableTPTFilterType::lowpass : juce::dsp::StateVariableTPTFilterType::highpass);
                echoFilt.setCutoffFrequency (a < 0 ? 4000.0f - 3000.0f * m : 200.0f + 1500.0f * m);
                const float fb = 0.35f + 0.5f * m;
                const float fl = echoFilt.processSample (0, wl), fr = echoFilt.processSample (1, wr);
                echo.push (l * m + fl * fb, r * m + fr * fb);
                l += wl; r += wr;
                break;
            }
            case ColorType::pitch:
            {
                if (m < 0.001f) break;
                const double semis = a * 12.0;
                float pl = l, pr = r;
                shifter.process (pl, pr, std::pow (2.0, semis / 12.0));
                const float wet = juce::jmin (1.0f, m * 4.0f);
                l = l * (1 - wet) + pl * wet; r = r * (1 - wet) + pr * wet;
                break;
            }
            case ColorType::noise:
            {
                if (m < 0.001f) break;
                const float nz = (rng.nextFloat() * 2.0f - 1.0f) * 0.22f * m;
                noiseFilt.setType (a < 0 ? juce::dsp::StateVariableTPTFilterType::lowpass : juce::dsp::StateVariableTPTFilterType::highpass);
                noiseFilt.setCutoffFrequency (a < 0 ? 16000.0f * std::pow (200.0f / 16000.0f, m) : 30.0f * std::pow (8000.0f / 30.0f, m));
                l = noiseFilt.processSample (0, l + nz);
                r = noiseFilt.processSample (1, r + nz);
                break;
            }
            case ColorType::space: break;
            case ColorType::crush:
            {
                if (m < 0.001f) break;
                // fewer bits + sample-and-hold, then a filter that closes (left) or opens (right)
                const int hold = 1 + (int) (m * m * 24.0f);
                if (holdCount <= 0) { holdL = l; holdR = r; holdCount = hold; }
                --holdCount;
                const float steps = std::pow (2.0f, 16.0f - 12.0f * m);
                const float cl = std::round (holdL * steps) / steps, cr = std::round (holdR * steps) / steps;
                filt.setType (a < 0 ? juce::dsp::StateVariableTPTFilterType::lowpass : juce::dsp::StateVariableTPTFilterType::highpass);
                filt.setCutoffFrequency (a < 0 ? 18000.0f * std::pow (800.0f / 18000.0f, m) : 20.0f * std::pow (1500.0f / 20.0f, m));
                const float wet = juce::jmin (1.0f, m * 3.0f);
                l = l * (1 - wet) + filt.processSample (0, cl) * wet;
                r = r * (1 - wet) + filt.processSample (1, cr) * wet;
                break;
            }
        }
        L[i] = l; R[i] = r;
    }
}

// ---------------------------------------------------------------- BeatFx
const char* beatTypeName (BeatType t)
{
    static const char* names[] { "LOW CUT ECHO", "ECHO", "MT DELAY", "SPIRAL", "REVERB", "TRANS", "ENIGMA JET",
                                 "FLANGER", "PHASER", "PITCH", "SLIP ROLL", "ROLL", "MOBIUS SAW", "MOBIUS TRI" };
    return names[juce::jlimit (0, (int) BeatType::count - 1, (int) t)];
}

double beatFraction (int i)
{
    static const double f[] { 1.0 / 16, 1.0 / 8, 1.0 / 4, 1.0 / 2, 3.0 / 4, 1, 2, 4, 8, 16 };
    return f[juce::jlimit (0, numBeatFractions - 1, i)];
}
juce::String beatFractionName (int i)
{
    static const char* n[] { "1/16", "1/8", "1/4", "1/2", "3/4", "1", "2", "4", "8", "16" };
    return n[juce::jlimit (0, numBeatFractions - 1, i)];
}

void BeatFx::prepare (double s, int)
{
    sr = s;
    dl.prepare ((int) (sr * 9));                       // up to 16 beats at 110 BPM
    shifter.prepare (sr);
    reverb.setSampleRate (sr);
    juce::dsp::ProcessSpec spec { sr, 4096, 2 };
    hp.prepare (spec); lp.prepare (spec);
    hp.setType (juce::dsp::StateVariableTPTFilterType::highpass);
    lp.setType (juce::dsp::StateVariableTPTFilterType::lowpass);
    rollBuf[0].assign ((size_t) (sr * 9), 0.0f);
    rollBuf[1].assign ((size_t) (sr * 9), 0.0f);
    mix.reset (sr, 0.02);
    reset();
}

void BeatFx::reset()
{
    dl.clear(); shifter.reset(); reverb.reset(); hp.reset(); lp.reset();
    rollFill = rollPos = 0; lfo = 0; fbL = fbR = 0;
    std::memset (ap, 0, sizeof (ap));
    wasOn = false;
}

void BeatFx::process (float* L, float* R, int n, BeatType type, double beats, float level, bool on, double bpm)
{
    if (type != lastType) { reset(); lastType = type; }
    const bool tails = type == BeatType::echo || type == BeatType::lowCutEcho || type == BeatType::mtDelay
                    || type == BeatType::spiral || type == BeatType::reverb;
    mix.setTargetValue (on ? level : 0.0f);
    if (! on && ! wasOn && ! mix.isSmoothing() && ! tails)
        return;
    if (on && ! wasOn && (type == BeatType::roll || type == BeatType::slipRoll))
        rollFill = rollPos = 0;
    wasOn = on;

    const double beatLen = 60.0 / (bpm > 0 ? bpm : 120.0) * sr;
    const double period = juce::jmax (64.0, beatLen * beats);
    const double lfoInc = 1.0 / period;

    if (type == BeatType::reverb)
    {
        juce::Reverb::Parameters p;
        p.roomSize = 0.45f + 0.5f * level; p.damping = 0.4f; p.width = 1.0f;
        p.wetLevel = 1.0f; p.dryLevel = 0.0f;
        reverb.setParameters (p);
    }
    hp.setCutoffFrequency (type == BeatType::lowCutEcho ? 300.0f + 1200.0f * level : 40.0f);
    hp.setResonance (0.7f);

    for (int i = 0; i < n; ++i)
    {
        const float m = mix.getNextValue();
        const float inGain = on ? 1.0f : 0.0f;
        float l = L[i], r = R[i];
        lfo += lfoInc; if (lfo >= 1.0) lfo -= 1.0;

        switch (type)
        {
            case BeatType::echo:
            case BeatType::lowCutEcho:
            {
                const double d = juce::jmin (period, (double) dl.size - 4);
                float wl = dl.read (0, d), wr = dl.read (1, d);
                if (type == BeatType::lowCutEcho) { wl = hp.processSample (0, wl); wr = hp.processSample (1, wr); }
                const float fb = 0.5f + 0.15f * level;
                dl.push (l * inGain * level + wl * fb, r * inGain * level + wr * fb);
                l += wl; r += wr;
                break;
            }
            case BeatType::mtDelay:
            {
                const double d = juce::jmin (period, (double) dl.size / 2.5);
                const float wl = 0.6f * dl.read (0, d) + 0.4f * dl.read (0, d * 1.5) + 0.3f * dl.read (0, d * 2.0);
                const float wr = 0.6f * dl.read (1, d) + 0.4f * dl.read (1, d * 1.5) + 0.3f * dl.read (1, d * 2.0);
                dl.push (l * inGain * level + wl * 0.35f, r * inGain * level + wr * 0.35f);
                l += wl; r += wr;
                break;
            }
            case BeatType::spiral:
            {
                const double d = juce::jmin (period, (double) dl.size - 4);
                float wl = dl.read (0, d), wr = dl.read (1, d);
                float sl = wl, sr2 = wr;
                shifter.process (sl, sr2, 1.04);
                dl.push (l * inGain * level + sl * 0.72f, r * inGain * level + sr2 * 0.72f);
                l += wl; r += wr;
                break;
            }
            case BeatType::reverb:
            {
                float wl = l * inGain * m, wr = r * inGain * m;
                reverb.processStereo (&wl, &wr, 1);
                l += wl * 0.7f; r += wr * 0.7f;
                break;
            }
            case BeatType::trans:
            {
                const float gate = lfo < 0.5 ? 1.0f : 1.0f - m;
                l *= gate; r *= gate;
                break;
            }
            case BeatType::flanger:
            case BeatType::enigmaJet:
            {
                const double tri = 1.0 - std::abs (lfo * 2.0 - 1.0);
                const double d = sr * (0.0005 + 0.006 * tri);
                const float fb = type == BeatType::enigmaJet ? 0.85f : 0.6f;
                const float wl = dl.read (0, d), wr = dl.read (1, d);
                dl.push (l + wl * fb * m, r + wr * fb * m);
                float ol = 0.5f * (l + wl), or_ = 0.5f * (r + wr);
                if (type == BeatType::enigmaJet)
                {
                    lp.setCutoffFrequency ((float) (800.0 + 12000.0 * tri)); lp.setResonance (1.6f);
                    ol = lp.processSample (0, ol); or_ = lp.processSample (1, or_);
                }
                l = l * (1 - m) + ol * m; r = r * (1 - m) + or_ * m;
                break;
            }
            case BeatType::phaser:
            {
                const double tri = 1.0 - std::abs (lfo * 2.0 - 1.0);
                const float fc = (float) (200.0 * std::pow (30.0, tri));
                const float t = std::tan (juce::MathConstants<float>::pi * fc / (float) sr);
                const float c = (t - 1.0f) / (t + 1.0f);
                float in[2] { l + fbL * 0.6f, r + fbR * 0.6f };
                for (int ch = 0; ch < 2; ++ch)
                {
                    float x = in[ch];
                    for (int s = 0; s < 6; ++s)
                    {
                        const float y = c * x + ap[ch][s];
                        ap[ch][s] = x - c * y;
                        x = y;
                    }
                    in[ch] = x;
                }
                fbL = in[0]; fbR = in[1];
                l = l * (1 - 0.5f * m) + in[0] * 0.5f * m; r = r * (1 - 0.5f * m) + in[1] * 0.5f * m;
                break;
            }
            case BeatType::pitch:
            {
                float pl = l, pr = r;
                shifter.process (pl, pr, std::pow (2.0, (level - 0.5) * 24.0 / 12.0));
                const float w = on ? 1.0f : 0.0f;
                l = l * (1 - w) + pl * w; r = r * (1 - w) + pr * w;
                break;
            }
            case BeatType::mobiusSaw:
            case BeatType::mobiusTri:
            {
                const double shape = type == BeatType::mobiusSaw ? lfo : 1.0 - std::abs (lfo * 2.0 - 1.0);
                float pl = l, pr = r;
                shifter.process (pl, pr, std::pow (2.0, shape));
                l = l * (1 - m) + pl * m; r = r * (1 - m) + pr * m;
                break;
            }
            case BeatType::roll:
            case BeatType::slipRoll:
            {
                rollLen = (int) juce::jlimit (64.0, (double) rollBuf[0].size() - 1, period);
                if (on)
                {
                    if (rollFill < rollLen)
                    {
                        rollBuf[0][(size_t) rollFill] = l; rollBuf[1][(size_t) rollFill] = r; ++rollFill;
                    }
                    else
                    {
                        if (rollPos >= rollLen) rollPos = 0;
                        const float wl = rollBuf[0][(size_t) rollPos], wr = rollBuf[1][(size_t) rollPos];
                        ++rollPos;
                        l = l * (1 - m) + wl * m; r = r * (1 - m) + wr * m;
                    }
                }
                break;
            }
            case BeatType::count: break;
        }
        L[i] = l; R[i] = r;
    }
}
}
