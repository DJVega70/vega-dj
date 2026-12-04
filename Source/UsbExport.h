#pragma once
#include "Analysis.h"
#include <juce_audio_formats/juce_audio_formats.h>

class Library;

/** USB export for Pioneer CDJ / XDJ players (rekordbox device format).
    Vega writes the audio (/Contents), the analysis files (/PIONEER/USBANLZ: beat grid, hot + memory cues, waveforms)
    and a manifest; the VegaUsbExport helper writes /PIONEER/rekordbox/export.pdb and verifies the result. */
namespace usb
{
    /** Folder players expect the analysis in, from the device path (rekordbox's hash): "P016/0000875E". */
    juce::String anlzFolder (const juce::String& devicePath);

    struct Analysis
    {
        juce::String devicePath;                       // "/Contents/Artist/Album/file.mp3"
        struct Beat { juce::uint32 ms; juce::uint16 number, centiBpm; };
        std::vector<Beat> beats;
        struct Cue { int hot; double sec; };             // hot: 0 memory cue, 1 = A ... 8 = H
        std::vector<Cue> cues;
        std::vector<float> low, mid, high;              // 0..1 per waveform column
        double columnsPerSecond = 0.0, lengthSec = 0.0;
    };
    /** Beat grid, cues and waveform of an analysed track. */
    Analysis analyse (const Track&, const juce::String& devicePath);
    std::vector<uint8_t> buildDat (const Analysis&);
    std::vector<uint8_t> buildExt (const Analysis&);

    struct Playlist { juce::String name; std::vector<juce::File> files; };

    struct Result { bool ok = false; int tracks = 0, playlists = 0, copied = 0; juce::String error; juce::StringArray warnings; juce::String verifyJson; };

    /** Runs the whole export on the calling thread (use a background thread). progress: 0..1 + status; return false to cancel. */
    Result exportPlaylists (const juce::File& usbRoot, const std::vector<Playlist>&, Library&, juce::AudioFormatManager&,
                            const juce::File& helper, std::function<bool (double, const juce::String&)> progress);

    /** The helper next to the app (VegaUsbExport / VegaUsbExport.exe). */
    juce::File helperExecutable();
}
