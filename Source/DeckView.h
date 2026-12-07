#pragma once
#include "Controls.h"
#include "Ddj1000.h"
#include "Engine.h"

/** Scrolling, frequency-coloured waveforms for 2 or 4 decks, beat-aligned (track time scaled by tempo). */
class WaveformStack : public juce::Component, public juce::FileDragAndDropTarget, public juce::DragAndDropTarget
{
public:
    explicit WaveformStack (Engine&);
    /** Once per screen refresh: glides the playheads between audio blocks so scrolling is smooth. */
    void tick()
    {
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        const double dt = lastTick > 0 ? juce::jlimit (0.0, 0.1, now - lastTick) : 0.0;
        lastTick = now;
        for (size_t i = 0; i < 4; ++i)
        {
            const auto& d = *engineRef.decks[i];
            const double raw = d.posSec.load();
            if (! d.playing.load() || d.jogTouch.load()) { shown[i] = raw; continue; }
            const double predicted = shown[i] + dt * d.rate.load() * (d.reversing.load() ? -1.0 : 1.0);
            const double err = raw - predicted;
            shown[i] = std::abs (err) > 0.08 ? raw : predicted + err * 0.12;
        }
    }
    std::array<double, 4> shown {};
    double lastTick = 0;
    Engine& engineRef;
    std::function<void (int deck, const juce::File&)> onLoadFile;

    // drop a track on a deck's waveform to load it
    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void fileDragMove (const juce::StringArray&, int, int y) override { setDropLane (laneAt (y)); }
    void fileDragExit (const juce::StringArray&) override { setDropLane (-1); }
    void filesDropped (const juce::StringArray& files, int, int y) override
    {
        setDropLane (-1);
        if (files.size() > 0 && onLoadFile) onLoadFile (laneDecks[(size_t) laneAt (y)], juce::File (files[0]));
    }
    bool isInterestedInDragSource (const SourceDetails&) override { return true; }
    void itemDragMove (const SourceDetails& s) override { setDropLane (laneAt (s.localPosition.y)); }
    void itemDragExit (const SourceDetails&) override { setDropLane (-1); }
    void itemDropped (const SourceDetails& s) override
    {
        setDropLane (-1);
        const juce::File f (s.description.toString().upToFirstOccurrenceOf ("\n", false, false));
        if (f.existsAsFile() && onLoadFile) onLoadFile (laneDecks[(size_t) laneAt (s.localPosition.y)], f);
    }
    void setDropLane (int l) { if (l != dropLane) { dropLane = l; repaint(); } }
    int dropLane = -1;
    void setDeckCount (int n) { count = n; repaint(); }
    std::array<int, 4> laneDecks { 0, 1, 2, 3 };
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    int laneAt (int y) const;
    juce::Rectangle<int> laneBounds (int lane) const;
    void drawLane (juce::Graphics&, juce::Rectangle<int>, int deck);
    Engine& engine;
    int count = 2;
    double windowSec = 10.0;
    juce::Image laneImage;
    float dragLastX = 0;
    int dragDeck = -1;
};

/** One deck panel: header, overview, transport, pads, loop and tempo. compact = 4-deck layout. */
class DeckView : public juce::Component, public juce::FileDragAndDropTarget, public juce::DragAndDropTarget
{
public:
    DeckView (Engine&, Ddj1000&, int deck);
    void setCompact (bool);
    void refresh();
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

    std::function<void (int deck, const juce::File&)> onLoadFile;
    std::function<juce::Image (const juce::File&, int)> artFor;
    std::function<juce::String (int)> stemText;
    std::atomic<bool> loading { false };
    juce::String notice;

    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void fileDragEnter (const juce::StringArray&, int, int) override { dropHover = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dropHover = false; repaint(); }
    void filesDropped (const juce::StringArray& files, int, int) override;
    bool isInterestedInDragSource (const SourceDetails&) override { return true; }
    void itemDragEnter (const SourceDetails&) override { dropHover = true; repaint(); }
    void itemDragExit (const SourceDetails&) override { dropHover = false; repaint(); }
    void itemDropped (const SourceDetails&) override;
    void paintOverChildren (juce::Graphics&) override;
    bool dropHover = false;

private:
    void layoutPads (juce::Rectangle<int>);
    void showPrepMenu();
    void drawOverview (juce::Graphics&, juce::Rectangle<int>);
    void drawJog (juce::Graphics&, juce::Rectangle<int>);
    Engine& engine;
    Ddj1000& ctl;
    Deck& deck;
    const int index;
    bool compact = false;
    juce::Colour col;

    ui::Key play, cue, syncKey, keylockKey, quantKey, slipKey, vinylKey, loopIn, loopOut, loopHalf, loop4, loopDouble, loopExit, jumpBack, jumpFwd, rangeKey;
    ui::Fader tempoFader;
    ui::Key gridKey { "SET 1.1", Theme::accent };
    juce::OwnedArray<ui::Key> pads, modeTabs;
    juce::Rectangle<int> headerArea, overviewArea, jogArea, infoArea, padLabelArea, padListArea;
    double loopBeats = 4.0;
    juce::uint32 gridFlash = 0;
    juce::Image overviewImage;
    juce::uint32 overviewFor = 0;
    int overviewWidth = 0;
};
