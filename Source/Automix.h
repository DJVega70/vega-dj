#pragma once
#include "Engine.h"
#include <functional>

/** Automix: plays a list of tracks on decks 1 + 2, mixing each into the next on the phrase grid.
    The incoming track starts on its first beat at the start of the outgoing track's OUTRO (or 16 bars from its end),
    synced and phrase-aligned; over the transition the channel faders cross and the bass is swapped at the halfway point.
    Runs on the message thread (timer). */
class AutoMixer : private juce::Timer
{
public:
    explicit AutoMixer (Engine&);

    std::function<void (int deck, const juce::File&)> loadTrack;          // loads into a deck (asynchronous)
    std::function<juce::Array<juce::File>()> getList;                     // the browser list, in order
    std::function<juce::File()> getStart;                                 // selected track (where to start)

    void setEnabled (bool);
    bool isEnabled() const { return enabled; }
    juce::String statusText() const;

private:
    void timerCallback() override;
    juce::File nextAfter (const juce::File&);
    double transitionStart (const Track&) const;     // seconds in the outgoing track
    double transitionLength (const Track&, const Track&) const;
    void finishTransition();
    void resetChannel (int d);

    Engine& engine;
    bool enabled = false;
    int out = 0, in = 1;                  // decks
    enum class Phase { idle, loadingFirst, playing, mixing } phase = Phase::idle;
    juce::File current, queued;
    bool nextLoaded = false;
    double mixStartWall = 0, mixLength = 0;
    juce::Array<juce::File> played;
    float savedFader[4] { 1, 1, 1, 1 }, savedLow[4] { 0.5f, 0.5f, 0.5f, 0.5f };
};
