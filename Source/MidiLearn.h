#pragma once
#include "Engine.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <functional>

/** MIDI Learn: map any control on the DDJ-1000 (overriding its default function) or on any other MIDI device
    (APC Key 25, FLkey...) to an action. Saved to midi-learn.json in the app-data folder. */
class MidiLearn : private juce::MidiInputCallback, private juce::Timer
{
public:
    struct Action { juce::String id, name; bool continuous = false; };
    struct Binding { juce::String device; int status = 0, data1 = 0; juce::String action; };

    explicit MidiLearn (Engine&);
    ~MidiLearn() override;

    static const std::vector<Action>& actions();
    std::vector<Binding> getBindings() const;
    juce::String describe (const juce::String& actionId) const;
    void clear (const juce::String& actionId);
    void clearAll();

    /** Start learning: the next control moved / pressed (on any device) is bound to this action. */
    void learn (const juce::String& actionId) { const juce::SpinLock::ScopedLockType sl (lock); learning = actionId; }
    juce::String learningAction() const { const juce::SpinLock::ScopedLockType sl (lock); return learning; }
    juce::StringArray openDevices() const;

    /** Called by the DDJ-1000 handler first; true = consumed (learned or mapped). */
    bool handle (const juce::String& device, const juce::MidiMessage&);

    /** Actions that must run on the message thread (load, browse, automix, record...). */
    std::function<void (const juce::String& action, float value)> onAppAction;
    std::function<void()> onLearned;

private:
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;
    void timerCallback() override;
    void execute (const juce::String& action, const juce::MidiMessage&);
    void save() const;
    void load();
    static juce::File file();

    Engine& engine;
    mutable juce::SpinLock lock;
    std::vector<Binding> bindings;
    juce::String learning;
    std::vector<std::unique_ptr<juce::MidiInput>> inputs;      // every input except the DDJ-1000 (that one is opened by Ddj1000)
};
