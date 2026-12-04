#pragma once
#include "Theme.h"
#include <functional>

/** Generic controls bound to getter / setter lambdas (so they read engine atomics and follow the controller). */
namespace ui
{
struct Knob : juce::Component
{
    std::function<float()> get;
    std::function<void (float)> set;
    juce::String caption;
    juce::Colour colour = Theme::accent;
    bool bipolar = false;
    float defaultValue = 0.5f;

    Knob (juce::String cap, juce::Colour c, bool bi = false) : caption (std::move (cap)), colour (c), bipolar (bi) {}

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds();
        auto cap = caption.isNotEmpty() ? r.removeFromBottom (12) : juce::Rectangle<int>();
        paint::knob (g, r.toFloat(), get ? get() : 0.0f, colour, bipolar, isMouseOver());
        if (caption.isNotEmpty()) paint::label (g, cap, caption, Theme::textDim, 9.0f);
    }
    void mouseDown (const juce::MouseEvent&) override { start = get ? get() : 0.0f; }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        const float speed = e.mods.isShiftDown() ? 0.0012f : 0.0055f;
        if (set) set (juce::jlimit (0.0f, 1.0f, start - e.getDistanceFromDragStartY() * speed));
        repaint();
    }
    void mouseDoubleClick (const juce::MouseEvent&) override { if (set) set (defaultValue); repaint(); }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
    {
        if (set && get) set (juce::jlimit (0.0f, 1.0f, get() + w.deltaY * 0.08f));
        repaint();
    }
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    float start = 0;
};

struct Fader : juce::Component
{
    std::function<float()> get;
    std::function<void (float)> set;
    juce::Colour colour = Theme::accent;
    bool vertical = true;
    float defaultValue = 0.5f;

    Fader (bool vert, juce::Colour c) : colour (c), vertical (vert) {}

    void paint (juce::Graphics& g) override
    {
        const float v = get ? get() : 0.0f;
        if (vertical) paint::vFader (g, getLocalBounds().toFloat(), v, colour, juce::jmin (24.0f, getHeight() * 0.16f));
        else paint::hFader (g, getLocalBounds().toFloat(), v, colour, juce::jmin (26.0f, getWidth() * 0.12f));
    }
    float valueAt (juce::Point<float> p) const
    {
        if (vertical)
        {
            const float cap = juce::jmin (24.0f, getHeight() * 0.16f);
            return juce::jlimit (0.0f, 1.0f, 1.0f - (p.y - cap * 0.5f) / (getHeight() - cap));
        }
        const float cap = juce::jmin (26.0f, getWidth() * 0.12f);
        return juce::jlimit (0.0f, 1.0f, (p.x - cap * 0.5f) / (getWidth() - cap));
    }
    void mouseDown (const juce::MouseEvent& e) override { start = get ? get() : 0.0f; grabOffset = start - valueAt (e.position); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (set) set (juce::jlimit (0.0f, 1.0f, valueAt (e.position) + grabOffset));
        repaint();
    }
    void mouseDoubleClick (const juce::MouseEvent&) override { if (set) set (defaultValue); repaint(); }
    float start = 0, grabOffset = 0;
};

/** FL49-style key. Toggle or momentary via onDown / onUp; lit state from isOn(). */
struct Key : juce::Component
{
    std::function<bool()> isOn;
    std::function<void()> onDown, onUp;
    std::function<void (const juce::MouseEvent&)> onRightClick;
    juce::String text;
    juce::Colour lit = Theme::accent;
    float fontH = 11.0f;
    bool isPad = false;                 // rubber performance pad look
    enum class Style { hardware, flat, round, list } style = Style::flat;
    std::function<bool()> isBright;     // pads: held / playing

    Key (juce::String t, juce::Colour c) : text (std::move (t)), lit (c) {}

    void paint (juce::Graphics& g) override
    {
        const bool on = isOn ? isOn() : false;
        const auto r = getLocalBounds().toFloat();
        if (style == Style::list) paint::listPad (g, r, on ? lit : juce::Colour(), isBright ? isBright() : false, down, text, fontH);
        else if (isPad) paint::pad (g, r, on ? lit : juce::Colour(), isBright ? isBright() : false, down, text, fontH);
        else if (style == Style::round) paint::roundKey (g, r, on, down, lit, text, fontH);
        else if (style == Style::flat) paint::flatKey (g, r, on, isMouseOver(), down, lit, text, fontH);
        else paint::key (g, r, on, isMouseOver(), down, lit, text, fontH);
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu()) { if (onRightClick) onRightClick (e); return; }
        down = true; if (onDown) onDown(); repaint();
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu()) return;
        down = false; if (onUp) onUp(); repaint();
    }
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    bool down = false;
};
}
