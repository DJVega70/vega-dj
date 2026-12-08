#pragma once
#include "Engine.h"
#include "MidiLearn.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <map>

/** Pioneer DDJ-1000 mapping (from Pioneer's "DDJ-1000 List of MIDI messages" v1.00):
    every deck, mixer, browser, BEAT FX and performance-pad message, plus LED / pad colour / jog display feedback. */
class Ddj1000 : private juce::MidiInputCallback, private juce::Timer, private juce::Thread
{
public:
    enum PadMode { hotCue = 0, padFx1, beatJump, samplerMode, keyboard, padFx2, beatLoop, keyShiftMode };

    explicit Ddj1000 (Engine&);
    ~Ddj1000() override;

    std::atomic<bool> connected { false };
    juce::String deviceName;
    std::array<std::atomic<int>, 4> padMode, padPage;
    std::array<std::atomic<int>, 2> activeDeck;      // left side: 0 or 2, right side: 1 or 3
    std::atomic<int> lastMidi { 0 };                 // last raw message, for the status bar
    MidiLearn* learn = nullptr;                      // learned mappings override the defaults
    std::atomic<bool> hardwareMasterCue { false };   // MASTER CUE as last pressed on the DDJ (the DDJ does it in hardware)

    // UI hooks (called on the message thread)
    std::function<void (int delta)> onBrowse;
    std::function<void (int deck)> onLoad, onLoadNext;
    std::function<void()> onBack, onView;

    /** Pad behaviour shared with the on-screen pads (UI uses the same actions). */
    static void padAction (Engine&, int deck, int mode, int pad, int page, bool shift, bool pressed);
    static juce::String padLabel (int mode, int pad, int page);
    static juce::Colour padColour (Engine&, int deck, int mode, int pad, int page);

private:
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;
    void timerCallback() override;
    void run() override;                             // 60 Hz LED + jog screen feedback, off the UI thread
    void tryConnect();
    void disconnect();
    void handleDeckNote (int n, int note, bool on);
    void handleDeckCC (int n, int cc, int value);
    void handleBrowserNote (int note, bool on);
    void handleBrowserCC (int cc, int value);
    void handleFxNote (int note, bool on);
    void updateLeds();
    void send (int status, int d1, int d2, bool force = false);
    static int pioneerColour (juce::Colour);

    Engine& engine;
    std::unique_ptr<juce::MidiInput> input;
    std::unique_ptr<juce::MidiOutput> output;
    int msb[16][128] {};
    std::map<int, int> ledCache;
    int tick = 0;
    std::array<juce::uint32, 2> lastDeckSelectOn {}, lastDeckDirect {};
    std::recursive_mutex io;                         // MIDI out + cache: connect (UI thread) vs feedback thread
};
