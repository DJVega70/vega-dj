#pragma once
#include "Analysis.h"
#include "StemSeparator.h"
#include <juce_events/juce_events.h>
#include <deque>
#include <map>

/** Prepares stems (vocals + drums; instrumental is the rest) for tracks, one at a time in the background, using
    the Demucs helper process. Results are cached per file in the app-data folder as Ogg Vorbis. */
class StemManager : public juce::ChangeBroadcaster, private juce::Thread
{
public:
    enum class State { none, queued, separating, ready, failed };
    struct Status { State state = State::none; float progress = 0.0f; juce::String message; };

    explicit StemManager (juce::AudioFormatManager&);
    ~StemManager() override;

    Status status (const juce::File&) const;
    bool isReady (const juce::File&) const;
    void request (const juce::File&, bool urgent);       // model must already be downloaded
    void cancel (const juce::File&);

    /** Background thread: decodes the cached stems and resamples them to the track's rate. */
    std::unique_ptr<StemAudio> load (const juce::File&, double sampleRate, juce::int64 frames) const;

    juce::File cacheRoot() const;
    juce::int64 cacheBytes() const;
    void clearCache();

    static constexpr auto model = StemSeparator::Model::fourStems;
    static bool hasModel() { return StemSeparator::hasModel (model); }

    juce::File folderFor (const juce::File&) const;

private:
    void run() override;
    void setStatus (const juce::File&, Status);

    juce::AudioFormatManager& formats;
    mutable juce::CriticalSection lock;
    std::deque<juce::File> queue;
    std::map<juce::String, Status> statuses;
    juce::File current;
    std::atomic<bool> cancelCurrent { false };
};
