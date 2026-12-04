#pragma once
#include "Analysis.h"
#include <juce_events/juce_events.h>

struct TrackInfo
{
    juce::File file;
    juce::String title, artist;
    double bpm = 0.0, duration = 0.0;
    int key = -1;
};

/** Music folders, the scanned track list, and the analysis cache (BPM / grid / key / cues per file). */
class Library : public juce::ChangeBroadcaster
{
public:
    Library();
    ~Library() override;

    juce::Array<juce::File> folders;
    void addFolder (const juce::File&);
    void removeFolder (int index);
    void rescan();                                   // background scan of all folders

    // message thread
    std::vector<TrackInfo> tracks;                   // everything found
    std::vector<TrackInfo> history;                  // played this session
    bool isScanning() const { return scanning.load(); }

    /** Fills a decoded track's analysis from the cache. Returns true if it was cached. */
    bool applyCache (Track&);
    void storeAnalysis (const Track&);
    void storeCues (const juce::File&, const std::vector<double>& hot, const std::vector<double>& memory);
    void save();

    void addToHistory (const TrackInfo&);
    TrackInfo infoFor (const juce::File&) const;

    static bool isAudioFile (const juce::File&);
    static void readTags (const juce::File&, juce::String& title, juce::String& artist);

    /** Analyse every track that has no BPM yet, in the background. */
    void analyseAll (juce::AudioFormatManager&);
    std::atomic<int> analysedCount { 0 }, analyseTotal { 0 };
    std::atomic<bool> pauseAnalysis { false };   // set while decks are playing: analysis waits
    juce::AudioFormatManager* analyseFormats = nullptr;   // set by the app: auto-analyse new tracks after each scan

    juce::File appDataDir() const;

private:
    juce::String keyFor (const juce::File&) const;
    void scanThreadBody();

    juce::DynamicObject::Ptr cache;                  // path -> object
    juce::CriticalSection cacheLock;
    std::atomic<bool> scanning { false }, stopFlag { false };
    std::unique_ptr<juce::Thread> scanThread, analyseThread;
};
