#pragma once
#include "Analysis.h"
#include <juce_events/juce_events.h>
#include <juce_graphics/juce_graphics.h>
#include <deque>
#include <map>
#include <set>

struct TrackInfo
{
    juce::File file;
    juce::String title, artist, album, year;
    double bpm = 0.0, duration = 0.0;
    int key = -1;
    int colour = 0;      // 0 none, 1..8 (track colour tag)
    int rating = 0;      // 0..5 stars
    int energy = 0;      // 1..10, 0 unknown
    juce::int64 size = 0;
    int kbps = 0;        // 0 = lossless or unknown
    bool vbr = false;    // variable bitrate (kbps is the average)
    bool alac = false;   // Apple Lossless inside an .m4a

    bool lossless() const { return alac || file.hasFileExtension ("wav;aif;aiff;flac;alac"); }
    /** "MP3 320", "MP3 ~245" (VBR), "FLAC", "M4A 256" ... */
    juce::String format() const;
    /** For sorting: lossless first, then by bitrate. */
    int qualityRank() const { return lossless() ? 100000 : kbps; }
};

/** MP3 bitrate from the first frame header (and its Xing / Info / VBRI header for VBR files). Reads only the start of the file. */
bool probeMp3Bitrate (const juce::File&, int& kbps, bool& vbr, double* seconds = nullptr, int* sampleRate = nullptr);

struct Playlist
{
    juce::String name;
    bool crate = false;              // crates: unordered collections; playlists keep your order
    std::vector<juce::File> files;
};

/** Embedded cover art (ID3 APIC, FLAC PICTURE) or cover.jpg / folder.jpg next to the file.
    get() never blocks: it returns what is cached (or an empty image) and loads the rest on a background thread,
    then calls onLoaded on the message thread. Message thread only. */
class ArtworkCache : private juce::Thread
{
public:
    ArtworkCache();
    ~ArtworkCache() override;
    juce::Image get (const juce::File&, int size);
    static juce::Image load (const juce::File&);
    void forget (const juce::File&);                 // its cover changed: load it again next time
    std::function<void()> onLoaded;
private:
    void run() override;
    std::map<juce::String, juce::Image> cache;      // key: path|size (an invalid image = no artwork)
    std::deque<juce::String> order;
    juce::CriticalSection qLock;
    std::deque<std::pair<juce::File, int>> queue;   // newest first
    std::set<juce::String> queued;
    juce::WaitableEvent wake;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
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
    void updateTrackInfo (const TrackInfo&);        // refresh the in-memory lists (message thread)
    void storeCues (const juce::File&, const std::vector<double>& hot, const std::vector<double>& memory);
    void save();

    void addToHistory (const TrackInfo&);
    TrackInfo infoFor (const juce::File&) const;

    // playlists / crates
    std::vector<Playlist> playlists;
    int createPlaylist (const juce::String& name, bool crate);
    void deletePlaylist (int);
    void renamePlaylist (int, const juce::String&);
    void addToPlaylist (int, const juce::Array<juce::File>&);
    void removeFromPlaylist (int, const juce::Array<juce::File>&);

    // per-track tags
    void setColour (const juce::File&, int colour);
    void setRating (const juce::File&, int rating);

    /** Tracks that mix well after this one: BPM within range (or half / double), harmonic key, similar energy. */
    struct Suggestion { TrackInfo info; double score; juce::String why; };
    std::vector<Suggestion> suggest (double bpm, int key, int energy, const juce::File& exclude, int max = 60) const;

    // ---- rekordbox import + library tools (message thread)
    struct ImportResult { int tracks = 0, grids = 0, fluid = 0, cues = 0, playlists = 0, missing = 0; juce::Array<juce::File> addedFolders; juce::String error; };
    /** Reads a rekordbox collection XML (File > Export Collection in xml format): grids (incl. variable tempo), hot cues,
        memory cues, key, rating, colour, playlists. Folders holding the tracks are added as music folders. */
    ImportResult importRekordbox (const juce::File& xml);
    /** Same track more than once (same artist + title, or same file name and size). */
    std::vector<std::vector<TrackInfo>> findDuplicates() const;
    /** Files used by playlists or the analysis cache that are no longer on disk. */
    std::vector<TrackInfo> missingFiles() const;
    /** Looks for moved files (same file name, same size when known) under a folder and repoints playlists, cues and grids. */
    int relocate (const juce::File& searchRoot);

    // ---- for the import / duplicate tools
    bool hasCues (const juce::File&) const;          // hot or memory cues saved for this file
    bool isAnalysed (const juce::File&) const;
    int playlistUses (const juce::File&) const;      // how many playlists / crates hold it
    /** A file was replaced by another (duplicate removed, better version swapped in): playlists and history follow it.
        moveAnalysis: also carry grid + cues over (only for byte-identical files). Message thread. */
    void relink (const juce::File& from, const juce::File& to, bool moveAnalysis);

    ArtworkCache artwork;

    static bool isAudioFile (const juce::File&);
    static void readTags (const juce::File&, juce::String& title, juce::String& artist, juce::String* album = nullptr);

    /** Corrected artist / title / album / year (TOOLS > Fix artist, album and cover). Kept in Vega's library -
        the music files themselves are not changed. Thread-safe. */
    struct Meta { juce::String title, artist, album, year, mbid; bool checked = false; };
    void setMeta (const juce::File&, const Meta&);
    Meta metaFor (const juce::File&) const;
    void applyMeta (const juce::File&, juce::String& title, juce::String& artist) const;
    /** Where a looked-up cover for this file is kept (shown instead of the file's own artwork). */
    static juce::File coverFileFor (const juce::File&);
    static juce::File dataDir();

    /** Analyse every track that has no BPM yet, in the background. */
    void analyseAll (juce::AudioFormatManager&);
    std::atomic<int> analysedCount { 0 }, analyseTotal { 0 };
    std::atomic<bool> pauseAnalysis { false };   // set while decks are playing: analysis waits
    juce::AudioFormatManager* analyseFormats = nullptr;   // set by the app: auto-analyse new tracks after each scan

    juce::File appDataDir() const;

private:
    TrackInfo infoFromFile (const juce::File&) const;
    std::map<juce::String, Meta> meta;               // under cacheLock
    juce::String keyFor (const juce::File&) const;
    void scanThreadBody();

    juce::DynamicObject::Ptr cache;                  // path -> object
    juce::CriticalSection cacheLock;
    std::atomic<bool> scanning { false }, stopFlag { false };
    std::unique_ptr<juce::Thread> scanThread, analyseThread;
};
