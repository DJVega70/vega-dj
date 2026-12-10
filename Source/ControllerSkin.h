#pragma once
#include "Ddj1000.h"
#include "Engine.h"
#include "Theme.h"

/** "CONTROLLER" skin: the whole 4-channel performance controller drawn on screen, every button, knob,
    fader, jog wheel and switch usable with the mouse (and the mouse wheel).
    Drawn in a fixed 1600 x 760 design space and scaled to fit. */
class ControllerSkin : public juce::Component,
                       public juce::FileDragAndDropTarget, public juce::DragAndDropTarget
{
public:
    ControllerSkin (Engine&, Ddj1000&);
    ~ControllerSkin() override;

    // hooks into the app
    std::function<void (int delta)> onBrowse;
    std::function<void (int deck)> onLoad;               // load the selected library track
    std::function<void (int deck, const juce::File&)> onLoadFile;
    std::function<void()> onBack, onView, onLink, onChanged;
    std::function<bool()> linkOn;
    std::function<juce::Image (const juce::File&, int)> artFor;

    float jogFeel = 0.5f;                                // JOG FEEL knob (mouse jog speed), saved by the app
    void toast (const juce::String&);

    static constexpr float designW = 1600.0f, designH = 760.0f;
    static float aspect() { return designW / designH; }

    void paint (juce::Graphics&) override;
    void resized() override { staticLayer = {}; }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hover = -1; }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void fileDragMove (const juce::StringArray&, int x, int) override { dropSide = sideAt (x); }
    void fileDragExit (const juce::StringArray&) override { dropSide = -1; }
    void filesDropped (const juce::StringArray&, int, int) override;
    bool isInterestedInDragSource (const SourceDetails&) override { return true; }
    void itemDragMove (const SourceDetails& s) override { dropSide = sideAt (s.localPosition.x); }
    void itemDragExit (const SourceDetails&) override { dropSide = -1; }
    void itemDropped (const SourceDetails&) override;

public:
    enum class Kind { button, round, pad, knob, steps, vfader, tempo, xfader, sw3, jog, ring, selector };
    struct Ctl
    {
        Kind kind = Kind::button;
        juce::Rectangle<float> r;                         // design space
        juce::String label;
        juce::Colour col { Theme::text };
        int side = -1;                                    // 0 left deck, 1 right deck, -1 mixer
        std::function<void (bool down)> press;
        std::function<bool()> lit;
        std::function<juce::Colour()> litCol;             // pads: colour of the moment
        std::function<juce::String()> text;               // pads: label of the moment
        std::function<float()> get;
        std::function<void (float)> set;
        float def = 0.5f;
        bool bipolar = false;
        int steps = 0;                                    // Kind::steps: number of positions
        bool solid = false;                               // Kind::round: whole cap lights (LOOP IN / OUT)
        juce::StringArray stepNames;
    };

private:
    void build();
    void buildDeck (int side);
    void buildMixer();
    Ctl& add (Kind, juce::Rectangle<float>, juce::String label = {}, juce::Colour = Theme::text, int side = -1);
    int deckOf (int side) const { return ctl.activeDeck[(size_t) side].load(); }
    Deck& deck (int side) const { return *engine.decks[(size_t) deckOf (side)]; }
    bool shifted() const { return shiftLatch || mouseShift; }
    int hit (juce::Point<float> design) const;
    juce::Point<float> toDesign (juce::Point<float>) const;
    int sideAt (int x) const;
    void frame();                                         // every screen refresh (vsync)
    juce::Rectangle<int> screenRect (juce::Rectangle<float> design, float pad) const;
    juce::uint64 signature (const Ctl&, int index) const;
    juce::VBlankAttachment vblank { this, [this] { frame(); } };
    std::vector<juce::uint64> sigs;
    juce::uint64 fxSig = 0, globalSig = 0;
    std::array<int, 7> meterSeg { -1, -1, -1, -1, -1, -1, -1 };
    std::array<juce::uint64, 2> jogSig {};
    std::array<double, 4> shownPos {};                    // playhead, smoothed between audio blocks
    std::array<bool, 4> shownValid {};
    double lastFrameTime = 0;
    int frameCount = 0;
    double fpsMark = 0;

    void drawStatic (juce::Graphics&);
    void drawCtl (juce::Graphics&, const Ctl&, bool over, bool down);
    void drawJog (juce::Graphics&, const Ctl&);
    void drawMeters (juce::Graphics&);
    void drawBeatFxDisplay (juce::Graphics&);
    void stepKnob (Ctl&, int delta);

    Engine& engine;
    Ddj1000& ctl;
    std::vector<Ctl> ctls;
    juce::Image staticLayer;
    std::array<juce::Image, 4> stripImg;     // jog-screen waveforms
    std::array<juce::Image, 2> jogLayer;     // LED ring + platter + bezel, redrawn only when they change
    std::array<juce::uint64, 2> jogLayerKey {};
    std::array<juce::Rectangle<int>, 2> lastMarker;
    juce::AffineTransform toScreen;
    float scale = 1.0f;

    int active = -1, hover = -1, dropSide = -1;
    bool shiftLatch = false, mouseShift = false, usedShift = false;
    float dragStart = 0, grab = 0;
    int stepAccum = 0;
    double jogLastAngle = 0;
    bool jogOuter = false;
    std::array<int, 4> inputSel { 1, 1, 1, 1 };          // PHONO/LINE, A (this app), B
    std::array<bool, 4> partIso {};
    std::array<std::array<float, 3>, 4> isoLevel {};     // PART ISO knob positions (HI vocal, MID inst, LOW drums)
    float browseTurn = 0.0f, staticScale = 0.0f;
    int idleTick = 0;
    bool dragged = false, rightShift = false;
    juce::String toastText;
    juce::uint32 toastUntil = 0;
};
