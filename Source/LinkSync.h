#pragma once
#include <memory>

/** Ableton Link session (tempo + beat sync with Ableton Live, FL Studio, other DJ apps and phone apps on the network).
    Kept free of JUCE / Windows headers on purpose: Link's networking (asio) must include winsock before windows.h. */
class LinkSync
{
public:
    LinkSync();
    ~LinkSync();

    void enable (bool on);
    bool isEnabled() const;
    int peers() const;

    struct Beat { bool valid = false; double bpm = 0.0, beat = 0.0; };
    /** Audio thread: session tempo and beat (bar = 4 beats) at the moment this block is heard. */
    Beat sessionAt (double latencySeconds) const;
    /** Audio thread: make the session follow us (the DJ's master deck is the clock). beat: our beat count at the output. */
    void lead (double bpm, double beat, double latencySeconds);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
