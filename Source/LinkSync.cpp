#include "LinkSync.h"
#include <ableton/Link.hpp>
#include <chrono>
#include <cmath>

struct LinkSync::Impl
{
    ableton::Link link { 120.0 };
    static constexpr double quantum = 4.0;
    std::chrono::microseconds at (double latencySeconds) const
    {
        return link.clock().micros() + std::chrono::microseconds ((long long) (latencySeconds * 1.0e6));
    }
};

LinkSync::LinkSync() : impl (std::make_unique<Impl>()) {}
LinkSync::~LinkSync() { impl->link.enable (false); }

void LinkSync::enable (bool on) { impl->link.enable (on); }
bool LinkSync::isEnabled() const { return impl->link.isEnabled(); }
int LinkSync::peers() const { return (int) impl->link.numPeers(); }

LinkSync::Beat LinkSync::sessionAt (double latency) const
{
    Beat b;
    if (! impl->link.isEnabled()) return b;
    const auto state = impl->link.captureAudioSessionState();
    const auto t = impl->at (latency);
    b.valid = true;
    b.bpm = state.tempo();
    b.beat = state.beatAtTime (t, Impl::quantum);
    return b;
}

void LinkSync::lead (double bpm, double beat, double latency)
{
    if (! impl->link.isEnabled() || bpm <= 0) return;
    auto state = impl->link.captureAudioSessionState();
    const auto t = impl->at (latency);
    bool changed = false;
    if (std::abs (state.tempo() - bpm) > 0.005) { state.setTempo (bpm, t); changed = true; }
    // keep the session's bars on our bars (phase within the 4-beat quantum)
    double diff = std::fmod (beat - state.beatAtTime (t, Impl::quantum), Impl::quantum);
    if (diff > Impl::quantum * 0.5) diff -= Impl::quantum;
    if (diff < -Impl::quantum * 0.5) diff += Impl::quantum;
    if (std::abs (diff) > 0.03) { state.forceBeatAtTime (beat, t, Impl::quantum); changed = true; }
    if (changed) impl->link.commitAudioSessionState (state);
}
