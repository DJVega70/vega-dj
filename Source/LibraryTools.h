#pragma once
#include "Quality.h"
#include "Library.h"

/** TOOLS > Import music (high quality only) and TOOLS > Remove duplicate files.
    plan*() and the file work run on a background thread (pass a copy of library.tracks taken on the message thread); apply the returned relinks with Library::relink
    on the message thread afterwards. */
namespace tools
{
    using Progress = std::function<bool (double, const juce::String&)>;   // return false to stop

    // ---------------------------------------------------------------- import
    struct ImportItem
    {
        enum Result { import, upgrade, better, duplicate, rejected };
        juce::File source, dest, replaces;     // replaces: your lower-quality copy (upgrade / better)
        quality::Info q;
        juce::String artist;
        Result result = rejected;
        juce::String why;
    };
    struct ImportPlan
    {
        juce::File from, to;
        bool byArtist = false;
        std::vector<ImportItem> items;          // best versions first
        int count (ImportItem::Result r) const { int n = 0; for (auto& i : items) n += i.result == r; return n; }
    };
    /** upgrade: a better version of a song you have replaces yours (else it's listed as "better", not imported). */
    ImportPlan planImport (Library&, std::vector<TrackInfo> libraryTracks, const juce::File& from, const juce::File& to, bool byArtist, bool upgrade,
                           int mp3Min, int aacMin, Progress);

    struct Relink { juce::File from, to; bool moveAnalysis; };
    struct ImportResult { int imported = 0, upgraded = 0; juce::StringArray errors; std::vector<Relink> relinks; };
    ImportResult runImport (const ImportPlan&, Progress);
    /** (Re)work out where each file goes, for plan.to / plan.byArtist. upgrade = false turns swaps back into "better" notes. */
    void assignDestinations (ImportPlan&, bool upgrade);

    // ---------------------------------------------------------------- duplicates
    struct DupGroup
    {
        bool identical = true;                  // byte-identical (else: same song, different files)
        juce::File keep;
        std::vector<juce::File> remove;
        juce::int64 bytes = 0;                  // what removing frees
        juce::String keepWhy;
    };
    /** sameSong: also same artist + title with lengths within 2 s (keeps the best quality). */
    std::vector<DupGroup> planDuplicates (Library&, std::vector<TrackInfo> libraryTracks, bool sameSong, Progress);

    struct RemoveResult { int removed = 0; juce::int64 bytes = 0; juce::StringArray errors; std::vector<Relink> relinks; bool usedTrash = false; juce::StringArray movedTo; };
    /** To the Recycle Bin on internal drives; USB / external drives (no Recycle Bin) get a "_Duplicates removed" folder. */
    RemoveResult removeDuplicates (const std::vector<DupGroup>&, Progress);

    /** Recycle Bin, or "_Duplicates removed" next to the file where there's no Recycle Bin. Returns where it went. */
    juce::String setAside (const juce::File&, bool& ok);
}
