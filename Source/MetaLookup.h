#pragma once
#include "Library.h"

/** Looks up the proper artist / title / album / year / front cover of a track on MusicBrainz
    (and the Cover Art Archive), from the tags or the file name it has now.
    lookup() and fetchCover() do network requests: background threads only.
    MusicBrainz allows about one request a second - lookup() waits as needed. */
namespace metalookup
{
    struct Result
    {
        juce::File file;
        juce::String oldTitle, oldArtist, oldAlbum;
        juce::String title, artist, album, year;
        juce::String recordingId, releaseId, releaseGroupId;
        int confidence = 0;          // 0..100
        bool found = false;
        juce::String error;          // network problem (empty when the search ran)
    };

    Result lookup (const TrackInfo&);
    /** Front cover of the matched release (or its release group), saved as a JPEG/PNG file. */
    bool fetchCover (const Result&, const juce::File& dest);

    // ---- the matching itself (no network; used by the tests)
    /** Lower case, accents and punctuation removed, "feat." parts and mix names kept apart. */
    juce::String normalise (const juce::String&);
    /** Title without the usual DJ-pool / download noise: (Original Mix), [Free Download], 01 - ... */
    juce::String cleanTitle (const juce::String&);
    /** 0..1, word overlap of two normalised strings. */
    double similarity (const juce::String& a, const juce::String& b);
    /** Best recording in a MusicBrainz /ws/2/recording search response (JSON) for this track. */
    Result pickBest (const juce::var& response, const TrackInfo&);
}
