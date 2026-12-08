#pragma once
#include <juce_audio_devices/juce_audio_devices.h>
#include <atomic>

/** Headphones (cue) on a second sound device, e.g. master on a MiniFuse 2 and cue on the laptop's own headphone jack.
    The main audio callback pushes the cue bus in; the second device's callback pulls it out. Two devices never run
    on exactly the same clock, so the pull side resamples with a ratio that is nudged to keep the buffer half full
    (no clicks from drift, ~10-20 ms extra latency on the headphones only). */
class CueOut : private juce::AudioIODeviceCallback
{
public:
    CueOut() { ring.setSize (2, ringSize); ring.clear(); }
    ~CueOut() override { close(); }

    // ---- main audio thread
    void setSourceRate (double r) { sourceRate.store (r); }
    void push (const float* l, const float* r, int n);

    // ---- second device's audio thread (public for the self-test)
    void pull (float* l, float* r, int n, double outRate);

    // ---- message thread
    /** Opens deviceName of the given type (output only) and starts it. Returns an error, empty on success. */
    juce::String open (juce::AudioIODeviceType& type, const juce::String& deviceName, double preferredRate);
    void close();
    bool isOpen() const { return running.load(); }
    juce::String deviceName() const { return device != nullptr ? device->getName() : juce::String(); }

    std::atomic<int> underruns { 0 }, overruns { 0 };
    std::atomic<double> currentRatio { 1.0 };

private:
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int numOut, int n,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice* d) override;
    void audioDeviceStopped() override {}
    int fill() const { return writePos.load() - readPos.load(); }

    static constexpr int ringSize = 1 << 15;                 // 32768 frames (~0.7 s): plenty for any block size
    juce::AudioBuffer<float> ring;
    std::atomic<int> writePos { 0 }, readPos { 0 };          // ever-increasing counters (wrap with & (ringSize - 1))
    std::atomic<double> sourceRate { 44100.0 };
    std::atomic<bool> running { false };
    std::unique_ptr<juce::AudioIODevice> device;

    // pull-side state (second device thread only)
    double frac = 0.0, ratioSmooth = 1.0, outRateNow = 44100.0;
    int targetFill = 2048;
    bool primed = false;
    float lastL[4] {}, lastR[4] {};
    std::vector<float> monoTmp;
};
