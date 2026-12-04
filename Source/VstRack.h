#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <atomic>

/** Two VST3 effect units. Each one sits on a channel (CH1-4, after the fader) or on the master, like BEAT FX.
    Loading / scanning / editors: message thread. process(): audio thread. */
class VstRack : public juce::AudioPlayHead
{
public:
    static constexpr int numUnits = 2;
    static constexpr int master = 4;

    VstRack();
    ~VstRack() override;

    juce::AudioPluginFormatManager formats;
    juce::KnownPluginList known;

    // ---- message thread
    /** Scans the standard VST3 folders (plus extra), each plug-in in its own process (scanner: usually this app's exe).
        A plug-in that crashes, hangs or fails is skipped and remembered (blacklisted). save() runs after every file.
        progress: 0..1 and the file being scanned; return false to stop. Runs on the calling thread. */
    void scan (const juce::StringArray& extraFolders, const juce::File& scanner, std::function<bool (float, const juce::String&)> progress,
               std::function<void()> save = {}, bool retrySkipped = false);
    /** In the scanner process: describe the plug-ins in one file, written as XML. */
    static bool scanOneFile (const juce::String& pluginFile, const juce::File& out);
    static constexpr const char* scanArg = "--vega-scan-plugin";
    static constexpr const char* scanSelfTestArg = "--vega-scan-selftest";   // CI: scan a folder through child processes, write the counts
    int skippedCount() const { return known.getBlacklistedFiles().size(); }
    void load (int unit, const juce::PluginDescription&, std::function<void (const juce::String& error)> done = {});
    void unload (int unit);
    /** Prepares a created instance and hands it to the audio thread (message thread). */
    void install (int unit, std::unique_ptr<juce::AudioPluginInstance>);
    juce::AudioPluginInstance* instance (int unit) const { return units[(size_t) unit].ui; }
    juce::String name (int unit) const { auto* p = instance (unit); return p != nullptr ? p->getName() : juce::String(); }
    void toggle (int unit) { if (unit >= 0 && unit < numUnits) units[(size_t) unit].on.store (! units[(size_t) unit].on.load()); }
    bool anyOn() const { for (auto& u : units) if (u.on.load() && u.ui != nullptr) return true; return false; }
    void releaseRetired();
    std::unique_ptr<juce::XmlElement> saveState() const;
    void restoreState (const juce::XmlElement&);
    std::function<void (int unit)> onUnitChanging;    // close editors before an instance goes away

    struct Unit
    {
        juce::SpinLock lock;
        std::unique_ptr<juce::AudioPluginInstance> pending, current, retired;
        bool hasPending = false;
        juce::AudioPluginInstance* ui = nullptr;
        juce::AudioBuffer<float> scratch, pendingScratch;
        std::atomic<int> target { master };
        std::atomic<bool> on { false };
        bool wasOn = false;
    };
    std::array<Unit, numUnits> units;

    // ---- audio thread
    void prepare (double sampleRate, int maxBlock);
    void setTransport (double bpm, double beat, bool playing) { tBpm = bpm; tBeat = beat; tPlaying = playing; }
    /** target: 0-3 channel, 4 master. */
    void process (int target, float* L, float* R, int n);

    juce::Optional<PositionInfo> getPosition() const override;

private:
    void prepareInstance (juce::AudioPluginInstance&, juce::AudioBuffer<float>& scratch) const;
    double sr = 48000.0;
    int block = 512;
    double tBpm = 120.0, tBeat = 0.0;
    bool tPlaying = false;
    juce::MidiBuffer midi;
};
