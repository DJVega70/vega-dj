#pragma once
#include "Analysis.h"
#include "Effects.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>

namespace RubberBand { class RubberBandStretcher; }

/** Beat reference from the sync master, taken at the start of each audio block. */
struct SyncRef
{
    bool valid = false;
    double bpm = 0.0;      // effective (playing) tempo
    double phase = 0.0;    // 0..1 within the beat
    double phraseBeat = 0.0;   // master's beat position inside its 8-bar phrase (0..32)
    bool phraseSync = false;
};

/** One player deck. Control methods are thread-safe (UI + MIDI threads); render() runs on the audio thread. */
class Deck
{
public:
    static constexpr int numHotCues = 16;

    explicit Deck (int index);
    ~Deck();

    void prepare (double deviceRate, int maxBlock);
    void render (float* L, float* R, int n, const SyncRef& ref);   // audio thread

    // ---------- loading (message thread)
    void load (std::shared_ptr<Track>);
    std::shared_ptr<Track> track() const { return uiTrack; }
    std::atomic<float> trackGain { 1.0f };   // AUTO GAIN of the loaded track (linear)
    void releaseRetired();                                          // message thread timer

    // ---------- commands
    enum class Cmd
    {
        playToggle, play, pause, cueDown, cueUp, jumpStart,
        hotDown, hotUp, hotDelete,
        loopIn, loopOut, fourBeatExit, reloop, autoLoop, loopHalve, loopDouble, exitLoop,
        beatJump, seekSeconds, seekRelSeconds,
        reverseDown, reverseUp, reverseLatch,
        searchHold,
        memoryStore, memoryDelete, memoryPrev, memoryNext,
        syncSnap, gridBpm, gridSlide, gridDownbeat, loopAdjust,
        keyboardDown, keyboardUp,
        hotSet, gridScale, memoryClear      // hotSet: i = pad, d = seconds (< 0 clears); gridScale: d = factor (x2, x0.5)
    };
    void post (Cmd c, int i = 0, double d = 0.0);

    // ---------- parameters (any thread)
    std::atomic<float> tempo { 0.0f };          // -1..+1 slider position
    std::atomic<int> tempoRange { 1 };          // 0:6% 1:10% 2:16% 3:WIDE
    std::atomic<bool> keylock { true }, sync { false }, syncMaster { false }, quantize { true }, slip { false }, vinyl { true };
    std::atomic<int> keyShift { 0 };            // semitones
    std::atomic<bool> jogTouch { false };
    std::atomic<int> jogScratchTicks { 0 }, jogBendTicks { 0 }, jogSearchTicks { 0 };
    std::atomic<int> preTrigger { 0 };          // hot cues while playing: 0 instant, 1 on the next beat, 2 on the next bar
    std::atomic<int> loopAdjustMode { 0 };      // 0 off, 1 loop in, 2 loop out (jog moves it)
    std::atomic<float> jogTicksPerRev { 1024.0f };
    // stems: VOCAL / INST / DRUMS on (true) or muted (false)
    std::array<std::atomic<bool>, 3> stemOn { true, true, true };
    enum Stem { vocal = 0, inst, drums };
    // Crossfader Fusion: per-stem gain set by the mixer each block (1 = untouched)
    std::array<std::atomic<float>, 3> stemMul { 1.0f, 1.0f, 1.0f };
    // PART ISO: per-stem level from the mixer's HI / MID / LOW knobs (1 = full)
    std::array<std::atomic<float>, 3> stemLevel { 1.0f, 1.0f, 1.0f };
    // Neural Mix FX: BEAT FX on one stem only (-1 = off). Set by the mixer each block.
    std::atomic<int> fxStem { -1 }, fxStemType { 1 };
    std::atomic<double> fxStemBeats { 1.0 };
    std::atomic<float> fxStemLevel { 0.5f };
    std::atomic<bool> fxStemOn { false };

    // pad FX (deck-local beat FX, momentary)
    std::atomic<bool> padFxOn { false };
    std::atomic<int> padFxType { 0 }, padFxBeats { 5 };
    std::atomic<float> padFxLevel { 1.0f };

    static inline std::atomic<bool> highQualityStretch { true };   // key lock engine, applies to the next track loaded
    static double rangeFor (int idx) { static const double r[] { 0.06, 0.10, 0.16, 1.0 }; return r[juce::jlimit (0, 3, idx)]; }

    // ---------- state (published by the audio thread)
    std::atomic<double> posSec { 0.0 }, cueSec { 0.0 }, loopInSec { -1.0 }, loopOutSec { -1.0 }, rate { 1.0 }, effBpm { 0.0 }, phase { 0.0 };
    std::atomic<bool> stemsReady { false };
    std::atomic<bool> playing { false }, looping { false }, reversing { false }, slipExcursion { false }, ended { false };
    std::atomic<double> slipSec { 0.0 }, beatPos { 0.0 };   // beatPos: beats since the grid's 1.1
    std::array<std::atomic<double>, numHotCues> hotSec;
    std::atomic<int> memoryCount { 0 };
    std::atomic<int> pendingCue { -1 };        // pre-triggered hot cue waiting for its beat
    std::atomic<juce::uint32> loadCounter { 0 }, gridCounter { 0 };
    std::atomic<float> peak { 0.0f };

    const int index;

    /** Effective key after key shift / tempo (keylock off). */
    int effectiveKey() const;
    /** Memory cue positions (seconds), copied out by the audio thread. */
    std::vector<double> getMemoryCues() const { const juce::SpinLock::ScopedLockType sl (memLock); return memoryOut; }
    /** Cue + loop points to persist (message thread). */
    void captureCues (std::vector<double>& hot, std::vector<double>& memory) const;

private:
    struct Command { Cmd c; int i; double d; };
    void drainCommands();
    void execute (const Command&);
    double nearestBeat (double frame) const;
    double floorBeat (double frame, double beats) const;
    double beatLen() const;
    double beatOf (double frame) const;     // fractional grid beat at a track frame (fluid-aware)
    double frameOf (double beat) const;
    double myPhase() const;
    void setPos (double f);
    double playPos() const;
    void startAutoLoop (double beats);
    void publish();
    void renderResample (float* L, float* R, int n, double step, double stepEnd = std::numeric_limits<double>::infinity());
    void renderStretch (float* L, float* R, int n, double tempoRatio, double pitch);
    bool readFrames (float* l, float* r, int n);      // forward integer read with loop wrap (stretch feed)

    double deviceRate = 48000.0;
    int maxBlock = 512;

    // command queue (multi-producer via lock, single consumer)
    juce::SpinLock pushLock;
    juce::AbstractFifo fifo { 512 };
    std::array<Command, 512> cmds;

    // track hand-over
    juce::SpinLock trackLock;
    std::shared_ptr<Track> pending, retired, uiTrack;
    std::unique_ptr<RubberBand::RubberBandStretcher> pendingStretcher, retiredStretcher;
    bool hasPending = false;
    std::shared_ptr<Track> cur;    // audio thread only

    // audio-thread state (frames are in track samples)
    double pos = 0, outPos = 0, cue = 0;
    bool isPlaying = false, cueHeld = false, cueWasPaused = false;
    int hotHeld = -1; bool hotHeldWasPaused = false;
    int pendingHot = -1; double pendingAt = 0, pendingTarget = 0;
    std::array<double, numHotCues> hot {};
    std::vector<double> memory; int memoryIndex = -1;
    bool isLooping = false; double loopIn = -1, loopOut = -1;
    bool reverseHeld = false, reverseLatched = false; double reverseStart = 0;
    int searchDir = 0;
    double scratchRate = 0, bend = 0, lastRate = 1.0;
    // vinyl scratch: platter position tracking + speed glide
    bool scratching = false, scratchGlide = false;
    double platterPos = 0, scratchX = 0, scratchV = 0, lastStep = 0, releaseFrom = 0;
    int releaseLeft = 0;
    bool wasExcursion = false; double slipPos = 0;
    bool wasSyncing = false, wasPlaying = false;
    double baseRate = 1.0, corrSmooth = 0.0;
    bool memoryDirty = true;
    float stemGain[3] { 1.0f, 1.0f, 1.0f }, stemTarget[3] { 1.0f, 1.0f, 1.0f };
    inline void mixStems (double p, float& l, float& r, int i);
    void applyStemFx (float* l, float* r, int n, double bpm);
    fx::BeatFx stemFx;
    std::vector<float> sendL, sendR;
    int curFxStem = -1;
    bool keyboardHeld = false;

    // time-stretch
    std::unique_ptr<RubberBand::RubberBandStretcher> rb;
    bool rbActive = false;
    int rbDiscard = 0;
    juce::AudioBuffer<float> feed, discardBuf;

    fx::BeatFx padFx;

    mutable juce::SpinLock memLock;
    std::vector<double> memoryOut;
};
