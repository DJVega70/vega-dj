#pragma once
#include <mutex>
#include "Deck.h"
#include "Looper.h"
#include "LinkSync.h"
#include "VstRack.h"
#include "CueOut.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>

/** One sampler slot (16 slots, shared by all decks like the DDJ-1000 SAMPLER pads). */
struct SamplerSlot
{
    struct Sample { juce::AudioBuffer<float> audio; double sampleRate = 44100.0; juce::String name; };
    std::shared_ptr<Sample> pending, retired, current;   // current: audio thread
    std::shared_ptr<Sample> ui;                          // message thread
    bool hasPending = false;
    juce::SpinLock lock;
    std::atomic<int> trigger { 0 }, stop { 0 };
    std::atomic<bool> playing { false };
    double pos = 0;
};

class Engine : public juce::AudioIODeviceCallback
{
public:
    Engine();
    ~Engine() override;

    void start (const juce::XmlElement* savedDeviceState);
    void shutdown();

    juce::AudioDeviceManager deviceManager;
    juce::AudioFormatManager formats;
    std::array<std::unique_ptr<Deck>, 4> decks;

    struct Channel
    {
        std::atomic<float> trim { 0.5f }, hi { 0.5f }, mid { 0.5f }, low { 0.5f }, color { 0.5f }, fader { 1.0f }, peak { 0.0f };
        std::atomic<bool> cue { false };
        std::atomic<int> xf { 1 };           // 0 = A, 1 = THRU, 2 = B
        std::atomic<bool> usbSource { true }; // false: channel set to LINE / PHONO / USB B on the controller (hardware plays it)
        fx::DjEq eq;
        fx::ColorFx colorFx;
    };
    std::array<Channel, 4> channels;

    std::atomic<bool> autoGain { true };     // AUTO GAIN: every track at the same loudness (Settings)
    std::atomic<float> crossfader { 0.5f }, headMix { 0.5f }, samplerVol { 0.8f }, masterVol { 1.0f };
    std::atomic<bool> masterCue { false }, samplerCue { false };
    std::atomic<float> headVol { 1.0f };     // HEADPHONES LEVEL (gain)
    std::atomic<float> boothVol { 1.0f };    // BOOTH LEVEL: master copy on outputs 5/6 when the interface has them

    // MIC 1 / MIC 2 (audio inputs 1 and 2), mixed into the master
    std::atomic<int> micMode { 0 };          // 0 OFF, 1 ON, 2 TALKOVER (ducks the music while you talk)
    std::atomic<float> mic1 { 0.0f }, mic2 { 0.0f }, micHi { 0.5f }, micLow { 0.5f }, micPeak { 0.0f };
    std::atomic<int> numInputs { 0 };
    /** Message thread: opens inputs 1+2 on the current device (or the default input). Returns an error, empty on success. */
    juce::String enableMicInput();
    /** Set by start() when the chosen device (e.g. the DDJ-1000 ASIO driver) couldn't be opened and the app fell back
        to the computer's own sound output. Empty when the first choice worked. */
    juce::String fallbackNote;
    /** Headphones (cue) on a second sound device; empty name = off (cue goes with the master device). */
    juce::String setCueDevice (const juce::String& deviceName);
    juce::StringArray cueDeviceNames();
    juce::AudioIODeviceType* cueDeviceType();
    CueOut cueOut;
    /** "Use the Windows default output": follow whatever is picked in the Windows sound menu (shared-mode types only). */
    std::atomic<bool> followDefault { false };
    /** Message thread, every second or two: switches to the system default output if it changed. Returns the new name or empty. */
    juce::String followSystemDefault();
    std::unique_ptr<juce::XmlElement> preferredSetup;   // what the user chose (kept while we play on the fallback)
    juce::String fallbackDevice;                         // the fallback output we opened
    /** Message thread: try the user's device again (e.g. the DDJ was just plugged in). True when it's open now. */
    bool retryPreferred();
    std::atomic<int> colorType { 0 };        // fx::ColorType, FILTER by default
    std::atomic<int> xfCurve { 1 };          // 0 sharp cut, 1 smooth (constant power), 2 slow

    // BEAT FX unit
    std::atomic<int> beatType { 1 }, beatFrac { 5 }, beatChannel { 4 };   // channel: 0-3 CH1-4, 4 MASTER, 5 MIC, 6 SAMPLER
    std::atomic<float> beatLevel { 0.5f };
    std::atomic<bool> beatOn { false };
    std::atomic<int> beatStem { -1 };       // Neural Mix FX: -1 whole channel, 0 VOCAL, 1 INST, 2 DRUMS (when the target is a deck)
    std::atomic<bool> xfFusion { false };   // Crossfader Fusion: the crossfader swaps stems instead of volume
    /** Crossfader Fusion stem gain. d: 0 = crossfader fully on this deck's side, 1 = fully on the other side. */
    static float fusionGain (int stem, float d);
    std::atomic<bool> hardwareMasterFx { false };   // DDJ-1000 connected: it runs BEAT FX on MASTER itself
    /** The DDJ-1000's sound card is the output: it mixes the headphones itself (MASTER CUE, HEADPHONES MIX + LEVEL are
        analogue), so outputs 3/4 carry the pure cue bus. */
    std::atomic<bool> hardwareHeadphones { false };
    std::atomic<int> dropouts { 0 };                 // buffer under-runs the driver reports (glitches you can hear)

    // output routing
    std::atomic<int> routing { 0 };          // 0 auto (4 outs: master 1/2 + phones 3/4), 1 split mono (phones L / master R)
    std::atomic<float> masterPeakL { 0 }, masterPeakR { 0 }, cpu { 0 };
    std::atomic<int> syncMasterDeck { -1 };
    std::atomic<bool> phraseSync { false };
    std::atomic<int> numOutputs { 0 };

    // Ableton Link
    LinkSync link;
    VstRack vst;
    std::atomic<int> linkRole { 0 };        // 0: a playing deck leads the session, otherwise the session leads; 1: the session always leads
    std::atomic<bool> linkLeading { false };
    std::atomic<double> linkBpm { 0.0 }; // published: Link is the sync reference right now
    std::array<SamplerSlot, 16> sampler;
    Looper looper;
    bool loadSample (int slot, const juce::File&);
    void releaseRetired();                   // message thread timer

    // recording
    bool startRecording (const juce::File&);
    void stopRecording();
    bool isRecording() const { return recording.load(); }
    double recordingSeconds() const { return recordedFrames.load() / juce::jmax (1.0, sampleRate); }
    juce::File recordingFile;

    void setSyncMaster (int deck);           // -1 = automatic
    void keySync (int deck);
    static int keySyncShift (int mineKey, int targetKey);   // semitones, -3..+3                 // message thread: match this deck's key to the sync master
    void toggleSync (int deck);
    double getSampleRate() const { return sampleRate; }
    /** Devices above ~50 kHz (88.2 / 96 / 176.4 / 192 / 352.8 / 384 kHz): the mix is made at 44.1 / 48 kHz and oversampled
        to the device rate at the output, so a 384 kHz DAC doesn't cost 8x the CPU. 0 = runs at the device rate. */
    std::atomic<int> oversampleLog2 { 0 };
    std::atomic<double> deviceRate { 0.0 };

    // AudioIODeviceCallback
    void audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut, int n,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override;

private:
    void processChunk (int n);
    void renderStage (int k);   // processChunk + routing into stage (4 ch: out L/R, phones L/R) + recording
    SyncRef makeSyncRef();
    std::pair<float, float> xfGains() const;

    double sampleRate = 48000.0;
    std::atomic<double> outLatency { 0.0 };   // seconds from processing to the speakers
    static constexpr int chunk = 512;
    juce::AudioBuffer<float> deckBuf[4], masterBuf, cueBuf, samplerBuf, loopSrc;
    juce::AudioBuffer<float> stage, pend;    // routed output at the engine rate; oversampled output waiting for the device
    int pendCount = 0, stageOuts = 0;
    std::unique_ptr<juce::dsp::Oversampling<float>> oversampler;
    fx::BeatFx beatFx;
    fx::SoftLimiter limiter, cueLimiter;
    // mic: input samples (engine rate) wait here until processChunk takes them
    juce::AudioBuffer<float> micRing { 2, 16384 }, micBuf { 2, 512 };
    int micWrite = 0, micRead = 0, micAvail = 0;
    float micDuck = 1.0f;
    juce::dsp::IIR::Filter<float> micLowF, micHiF;
    float micLowSet = -1, micHiSet = -1;
    juce::AudioProcessLoadMeasurer load;
    int xrunBase = 0;
public:
    /** Message thread, ~1/s: dropouts since the device started (-1 when the driver can't tell). */
    void pollDropouts()
    {
        if (auto* d = deviceManager.getCurrentAudioDevice()) { const int x = d->getXRunCount(); dropouts.store (x < 0 ? -1 : x - xrunBase); }
    }
private:

    // keeps decks loading / the UI alive when no audio device is open (e.g. controller unplugged)
    struct NullDriver : juce::Thread
    {
        explicit NullDriver (Engine& e) : juce::Thread ("Vega DJ null audio"), engine (e) {}
        void run() override;
        Engine& engine;
    };
    NullDriver nullDriver { *this };
    std::atomic<bool> realDeviceRunning { false };
    std::mutex nullLock;                              // hand-over between the stand-in driver and a real device

    juce::TimeSliceThread writerThread { "Vega DJ recorder" };
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> writer;
    juce::CriticalSection writerLock;
    std::atomic<bool> recording { false };
    std::atomic<juce::int64> recordedFrames { 0 };
};
