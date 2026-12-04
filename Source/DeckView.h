#pragma once
#include "Controls.h"
#include "Ddj1000.h"
#include "Engine.h"

/** Scrolling, frequency-coloured waveforms for 2 or 4 decks, beat-aligned (track time scaled by tempo). */
class WaveformStack : public juce::Component
{
public:
    explicit WaveformStack (Engine&);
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
    std::atomic<bool> loading { false };
    juce::String notice;

    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void filesDropped (const juce::StringArray& files, int, int) override;
    bool isInterestedInDragSource (const SourceDetails&) override { return true; }
    void itemDropped (const SourceDetails&) override;

private:
    void layoutPads (juce::Rectangle<int>);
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
