#pragma once
#include <juce_core/juce_core.h>
#include <vector>

/** CD-style track markers for recorded mixes.
    While recording, the deck you can hear the most is followed; when a new track has been the loudest for a few
    seconds it gets a marker (at the moment it took over). When the recording stops the markers are written
    into the WAV itself (standard "cue " + "labl" chunks: FL Studio / Edison, Audition, Reaper, Sound Forge show them),
    and next to it as a .cue sheet (burn a continuous CD with track numbers + CD-Text names) and a tracklist .txt. */
namespace mixmarkers
{
struct Marker
{
    double seconds = 0;
    juce::String artist, title;
    juce::String name() const { return artist.isNotEmpty() ? artist + " - " + title : title; }
};

class Log
{
public:
    void start() { markers.clear(); candidate = {}; candidateSince = -1; }
    /** Call ~10x a second while recording. key: the loudest playing track (file path), empty when nothing is audible. */
    void update (double recSeconds, const juce::String& key, const juce::String& artist, const juce::String& title);
    std::vector<Marker> markers;
    double holdSeconds = 4.0;          // how long a new track must be the loudest before it counts

private:
    juce::String current, candidate;
    juce::String candArtist, candTitle;
    double candidateSince = -1;
};

/** Appends "cue " + LIST/adtl "labl" chunks to a finished RIFF WAV (rewrites any existing marker chunks). */
bool embedInWav (const juce::File& wav, const std::vector<Marker>&);
/** Reads markers (cue points with their labels) from any WAV. sampleRate is filled in. */
std::vector<Marker> readFromWav (const juce::File& wav, double& sampleRate);
/** Standard CD cue sheet (75 frames / s). Track 1 always starts at 00:00:00; tracks closer than 4 s are merged. */
juce::String cueSheet (const juce::File& audio, const std::vector<Marker>&, const juce::String& albumTitle, const juce::String& albumArtist);
juce::String tracklist (const std::vector<Marker>&);
/** "01 Artist - Title" / "Artist - Title" -> artist + title. */
Marker parseName (const juce::String& label, double seconds);
/** Writes <wav>.cue and <wav> Tracklist.txt next to the WAV (and embeds the markers). Returns false if nothing to write. */
bool writeAll (const juce::File& wav, std::vector<Marker>, const juce::String& albumTitle, bool embed);
}
