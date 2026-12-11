#pragma once
#include <juce_dsp/juce_dsp.h>
#include <vector>

namespace fx
{
/** Master / headphone limiter: 2 ms look-ahead, smooth release, ceiling -1 dBFS. Transparent below the ceiling
    (no compression, no colour) - it only turns the level down where the peaks would go over. */
class SoftLimiter
{
public:
    void prepare (double sampleRate);
    void process (float* L, float* R, int n);
    float ceiling = 0.8913f;            // -1 dBFS
    float reductionDb() const { return juce::Decibels::gainToDecibels (env); }
private:
    int la = 96;
    std::vector<float> dl, dr, req;
    int w = 0;
    float env = 1.0f, att = 0.04f, rel = 0.0001f;
};

/** Stereo circular delay with fractional read. */
struct DelayLine
{
    void prepare (int maxFrames);
    void clear();
    void push (float l, float r);
    float read (int ch, double delayFrames) const;
    std::vector<float> buf[2];
    int size = 0, w = 0;
};

/** Granular two-tap pitch shifter. */
struct PitchShifter
{
    void prepare (double sr);
    void reset();
    void process (float& l, float& r, double ratio);
    DelayLine dl;
    double phase = 0.0, window = 2048.0;
};

/** 3-band isolator EQ (LR4 crossovers at 300 Hz / 4 kHz). Knobs 0..1, 0.5 = 0 dB, 0 = full kill, 1 = +6 dB. */
struct DjEq
{
    void prepare (double sr);
    void process (float* L, float* R, int n, float lowK, float midK, float highK);
    juce::dsp::LinkwitzRileyFilter<float> lowLP, lowHP, hiLP, hiHP;
    juce::SmoothedValue<float> gL, gM, gH;
    static float knobToGain (float k);
};

enum class ColorType { filter = 0, dubEcho, pitch, noise, space, crush };

/** Per-channel SOUND COLOR FX (the DDJ-1000's D-ECHO / PITCH / NOISE / FILTER). param 0..1, 0.5 = off. */
struct ColorFx
{
    void prepare (double sr);
    void process (float* L, float* R, int n, ColorType type, float param, double bpm);
    double sr = 44100.0;
    juce::dsp::StateVariableTPTFilter<float> filt, noiseFilt, echoFilt;
    DelayLine echo;
    PitchShifter shifter;
    juce::Random rng;
    juce::SmoothedValue<float> amount;
    ColorType lastType = ColorType::filter;
    juce::Reverb reverb;                       // SPACE
    std::vector<float> wetL, wetR;
    float holdL = 0, holdR = 0; int holdCount = 0;   // CRUSH sample-and-hold
};

enum class BeatType
{
    lowCutEcho = 0, echo, mtDelay, spiral, reverb, trans, enigmaJet, flanger, phaser, pitch, slipRoll, roll, mobiusSaw, mobiusTri, count
};
const char* beatTypeName (BeatType);
constexpr int numBeatFractions = 10;
double beatFraction (int index);          // 1/16 .. 16
juce::String beatFractionName (int index);

/** One BEAT FX unit (the DDJ-1000 has one; each deck also owns one for PAD FX). */
struct BeatFx
{
    void prepare (double sr, int maxBlock);
    void reset();
    /** level: 0..1. on: effect engaged (echo-type effects keep ringing out after off). */
    void process (float* L, float* R, int n, BeatType type, double beats, float level, bool on, double bpm);

    double sr = 44100.0;
    DelayLine dl;
    PitchShifter shifter;
    juce::Reverb reverb;
    juce::dsp::StateVariableTPTFilter<float> hp, lp;
    std::vector<float> rollBuf[2];
    int rollLen = 0, rollPos = 0, rollFill = 0;
    bool wasOn = false;
    BeatType lastType = BeatType::echo;
    double lfo = 0.0;
    float ap[2][6] {};
    float fbL = 0, fbR = 0;
    juce::SmoothedValue<float> mix;
};
}
