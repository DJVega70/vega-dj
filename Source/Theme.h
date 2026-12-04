#pragma once
// =====================================================================
//  Vega Productions DJ - skin
//  Base: the VEGA FL49 controls (matte black knobs, pointer line, dotted
//  scale ring, dark keys). Colours: djay Pro 6 style palette (near-black
//  canvas, blue / orange decks, frequency-coloured waveforms).
// =====================================================================
#include <juce_gui_extra/juce_gui_extra.h>
#include <juce_audio_basics/juce_audio_basics.h>

namespace Theme
{
    // canvas
    const juce::Colour bg        { 0xff0b0b0c };
    const juce::Colour panel     { 0xff161617 };
    const juce::Colour panel2    { 0xff1e1e20 };
    const juce::Colour raised    { 0xff28282b };
    const juce::Colour line      { 0xff2e2e31 };
    const juce::Colour text      { 0xfff2f2f5 };
    const juce::Colour textDim   { 0xff8a8a94 };
    const juce::Colour textFaint { 0xff55555e };
    const juce::Colour accent    { 0xff2f8cff };   // djay blue
    const juce::Colour orange    { 0xffff6b2c };   // djay orange
    const juce::Colour green     { 0xff2bd67b };
    const juce::Colour purple    { 0xffb06bff };
    const juce::Colour red       { 0xffff3b4a };
    const juce::Colour yellow    { 0xffffc93c };
    const juce::Colour gold      { 0xffd9b45a };   // Vega Productions wordmark

    // waveform bands
    const juce::Colour waveLow   { 0xff1b6cff };
    const juce::Colour waveMid   { 0xffff9f1a };
    const juce::Colour waveHigh  { 0xfff4f4f8 };

    inline juce::Colour deck (int index)
    {
        static const juce::Colour c[] { accent, orange, green, purple };
        return c[juce::jlimit (0, 3, index)];
    }

    // the 8 hot cue colours (pads, markers, controller LEDs)
    inline juce::Colour hotCue (int i)
    {
        static const juce::Colour c[] { juce::Colour (0xffff3b4a), juce::Colour (0xffff8a1f), juce::Colour (0xffffd23c), juce::Colour (0xff2bd67b),
                                        juce::Colour (0xff22d3ee), juce::Colour (0xff2f8cff), juce::Colour (0xffb06bff), juce::Colour (0xffff5cc8) };
        return c[i & 7];
    }

    inline juce::Font ui (float h, bool bold = false) { return juce::Font (juce::FontOptions (h, bold ? juce::Font::bold : juce::Font::plain)); }
    inline juce::Font mono (float h, bool bold = false)
    {
        return juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), h, bold ? juce::Font::bold : juce::Font::plain));
    }
}

namespace paint
{
    /** FL49 knob: matte black body, pointer line, dotted scale ring. value 0..1. bipolar = dots light from the centre. */
    inline void knob (juce::Graphics& g, juce::Rectangle<float> r, float value, juce::Colour pointer, bool bipolar = false, bool hover = false)
    {
        const float size = juce::jmin (r.getWidth(), r.getHeight());
        auto sq = r.withSizeKeepingCentre (size, size);
        const auto c = sq.getCentre();
        const float startA = juce::MathConstants<float>::pi * 1.25f, endA = juce::MathConstants<float>::pi * 2.75f;
        const float angle = startA + value * (endA - startA);

        // dotted scale ring
        const int dots = 21;
        const float ringR = size * 0.47f, dotR = juce::jmax (1.0f, size * 0.028f);
        for (int i = 0; i < dots; ++i)
        {
            const float f = (float) i / (float) (dots - 1);
            const float a = startA + f * (endA - startA);
            bool lit = bipolar ? ((value >= 0.5f) ? (f >= 0.5f - 0.001f && f <= value + 0.001f) : (f <= 0.5f + 0.001f && f >= value - 0.001f))
                               : (f <= value + 0.001f);
            const juce::Point<float> p (c.x + ringR * std::sin (a), c.y - ringR * std::cos (a));
            g.setColour (lit ? pointer.withAlpha (0.95f) : juce::Colour (0xff3a3a42));
            g.fillEllipse (p.x - dotR, p.y - dotR, dotR * 2, dotR * 2);
        }

        // body
        auto body = sq.reduced (size * 0.15f);
        g.setColour (juce::Colours::black.withAlpha (0.6f));
        g.fillEllipse (body.translated (0, size * 0.025f));
        juce::ColourGradient grad (juce::Colour (0xff2c2c31), body.getX(), body.getY(), juce::Colour (0xff0d0d10), body.getRight(), body.getBottom(), false);
        g.setGradientFill (grad);
        g.fillEllipse (body);
        g.setColour (juce::Colour (hover ? 0xff4a4a52 : 0xff34343a));
        g.drawEllipse (body.reduced (0.5f), 1.0f);
        auto face = body.reduced (size * 0.07f);
        g.setColour (juce::Colour (0xff17171b));
        g.fillEllipse (face);

        // pointer
        const float r0 = body.getWidth() * 0.12f, r1 = body.getWidth() * 0.46f;
        juce::Line<float> l (c.x + r0 * std::sin (angle), c.y - r0 * std::cos (angle), c.x + r1 * std::sin (angle), c.y - r1 * std::cos (angle));
        g.setColour (pointer);
        g.drawLine (l, juce::jmax (1.5f, size * 0.05f));
    }

    /** Vertical fader: dark slot with tick marks, matte black cap with a coloured line. value 0..1 (bottom..top). */
    inline void vFader (juce::Graphics& g, juce::Rectangle<float> r, float value, juce::Colour lineC, float capH = 22.0f)
    {
        const float top = r.getY() + capH * 0.5f, bottom = r.getBottom() - capH * 0.5f;
        g.setColour (Theme::textFaint);
        for (int i = 0; i <= 10; ++i)
        {
            const float y = bottom - (bottom - top) * i / 10.0f;
            const float w = (i % 5 == 0) ? 7.0f : 4.0f;
            g.fillRect (r.getX() + 1, y, w, 1.0f);
            g.fillRect (r.getRight() - 1 - w, y, w, 1.0f);
        }
        auto slot = juce::Rectangle<float> (r.getCentreX() - 2.0f, top, 4.0f, bottom - top);
        g.setColour (juce::Colours::black);
        g.fillRoundedRectangle (slot, 2.0f);
        const float y = bottom - (bottom - top) * value;
        auto cap = juce::Rectangle<float> (r.getCentreX() - r.getWidth() * 0.3f, y - capH * 0.5f, r.getWidth() * 0.6f, capH);
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.fillRoundedRectangle (cap.translated (0, 2), 3.0f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff35353b), cap.getX(), cap.getY(), juce::Colour (0xff111114), cap.getX(), cap.getBottom(), false));
        g.fillRoundedRectangle (cap, 3.0f);
        g.setColour (juce::Colour (0xff45454c));
        g.drawRoundedRectangle (cap.reduced (0.5f), 3.0f, 1.0f);
        g.setColour (lineC);
        g.fillRect (cap.getX() + 3, cap.getCentreY() - 1.0f, cap.getWidth() - 6, 2.0f);
    }

    /** Horizontal fader (crossfader / tempo). value 0..1 (left..right). */
    inline void hFader (juce::Graphics& g, juce::Rectangle<float> r, float value, juce::Colour lineC, float capW = 22.0f)
    {
        const float left = r.getX() + capW * 0.5f, right = r.getRight() - capW * 0.5f;
        g.setColour (Theme::textFaint);
        for (int i = 0; i <= 10; ++i)
        {
            const float x = left + (right - left) * i / 10.0f;
            g.fillRect (x, r.getY() + 1, 1.0f, (i % 5 == 0) ? 6.0f : 3.0f);
        }
        g.setColour (juce::Colours::black);
        g.fillRoundedRectangle (juce::Rectangle<float> (left, r.getCentreY() - 2, right - left, 4), 2.0f);
        const float x = left + (right - left) * value;
        auto cap = juce::Rectangle<float> (x - capW * 0.5f, r.getCentreY() - r.getHeight() * 0.32f, capW, r.getHeight() * 0.64f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff35353b), cap.getX(), cap.getY(), juce::Colour (0xff111114), cap.getRight(), cap.getY(), false));
        g.fillRoundedRectangle (cap, 3.0f);
        g.setColour (juce::Colour (0xff45454c));
        g.drawRoundedRectangle (cap.reduced (0.5f), 3.0f, 1.0f);
        g.setColour (lineC);
        g.fillRect (cap.getCentreX() - 1.0f, cap.getY() + 3, 2.0f, cap.getHeight() - 6);
    }

    /** FL49 key: dark rounded key, lit face in `lit` when on. */
    inline void key (juce::Graphics& g, juce::Rectangle<float> r, bool on, bool over, bool down, juce::Colour lit, const juce::String& label = {}, float fontH = 11.0f)
    {
        auto face = r.reduced (1.0f);
        if (down) face = face.translated (0, 1);
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.fillRoundedRectangle (r.translated (0, 1.5f), 4.0f);
        if (on)
        {
            g.setColour (lit.withAlpha (0.28f));
            g.fillRoundedRectangle (face.expanded (1.5f), 5.0f);
            g.setGradientFill (juce::ColourGradient (lit.brighter (0.15f), face.getX(), face.getY(), lit.darker (0.35f), face.getX(), face.getBottom(), false));
        }
        else
            g.setGradientFill (juce::ColourGradient (juce::Colour (over ? 0xff2e2e35 : 0xff26262c), face.getX(), face.getY(),
                                                     juce::Colour (0xff17171b), face.getX(), face.getBottom(), false));
        g.fillRoundedRectangle (face, 4.0f);
        g.setColour (on ? lit.brighter (0.4f).withAlpha (0.7f) : juce::Colour (0xff3a3a42));
        g.drawRoundedRectangle (face.reduced (0.5f), 4.0f, 1.0f);
        if (label.isNotEmpty())
        {
            g.setFont (Theme::ui (fontH, true));
            g.setColour (on ? (lit.getPerceivedBrightness() > 0.65f ? juce::Colours::black : juce::Colours::white) : Theme::textDim);
            g.drawFittedText (label, face.toNearestInt().reduced (2, 0), juce::Justification::centred, 2, 0.8f);
        }
    }

    /** LED meter column, bottom up. level 0..1 linear peak. */
    inline void meter (juce::Graphics& g, juce::Rectangle<float> r, float level)
    {
        const float db = juce::Decibels::gainToDecibels (level, -60.0f);
        const float f = juce::jlimit (0.0f, 1.0f, (db + 48.0f) / 54.0f);
        const int n = juce::jmax (8, (int) (r.getHeight() / 4.0f));
        const float segH = r.getHeight() / n;
        for (int i = 0; i < n; ++i)
        {
            const float pos = (float) i / n;
            auto seg = juce::Rectangle<float> (r.getX(), r.getBottom() - (i + 1) * segH, r.getWidth(), segH).reduced (0, segH * 0.18f);
            const auto c = pos > 0.88f ? Theme::red : (pos > 0.72f ? Theme::yellow : Theme::green);
            g.setColour (pos < f ? c : juce::Colour (0xff26262c));
            g.fillRect (seg);
        }
    }

    inline void panelBox (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c = Theme::panel)
    {
        g.setColour (c);
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (Theme::line);
        g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.0f);
    }

    inline void label (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& t, juce::Colour c = Theme::textDim, float h = 9.5f,
                       juce::Justification j = juce::Justification::centred)
    {
        g.setFont (Theme::ui (h, true));
        g.setColour (c);
        g.drawText (t.toUpperCase(), r, j, false);
    }
}

class VegaLookAndFeel : public juce::LookAndFeel_V4
{
public:
    VegaLookAndFeel()
    {
        using namespace Theme;
        setColour (juce::ResizableWindow::backgroundColourId, bg);
        setColour (juce::DocumentWindow::backgroundColourId, bg);
        setColour (juce::Label::textColourId, text);
        setColour (juce::TextEditor::backgroundColourId, panel2);
        setColour (juce::TextEditor::textColourId, text);
        setColour (juce::TextEditor::outlineColourId, line);
        setColour (juce::TextEditor::focusedOutlineColourId, accent);
        setColour (juce::TextEditor::highlightColourId, accent.withAlpha (0.4f));
        setColour (juce::ComboBox::backgroundColourId, panel2);
        setColour (juce::ComboBox::textColourId, text);
        setColour (juce::ComboBox::outlineColourId, line);
        setColour (juce::ComboBox::arrowColourId, textDim);
        setColour (juce::PopupMenu::backgroundColourId, panel2);
        setColour (juce::PopupMenu::textColourId, text);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, accent);
        setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
        setColour (juce::TextButton::buttonColourId, raised);
        setColour (juce::TextButton::buttonOnColourId, accent);
        setColour (juce::TextButton::textColourOffId, text);
        setColour (juce::TextButton::textColourOnId, juce::Colours::white);
        setColour (juce::ListBox::backgroundColourId, panel);
        setColour (juce::ListBox::outlineColourId, line);
        setColour (juce::TableHeaderComponent::backgroundColourId, panel2);
        setColour (juce::TableHeaderComponent::textColourId, textDim);
        setColour (juce::TableHeaderComponent::outlineColourId, line);
        setColour (juce::TableHeaderComponent::highlightColourId, raised);
        setColour (juce::ScrollBar::thumbColourId, juce::Colour (0xff3a3a42));
        setColour (juce::TreeView::backgroundColourId, panel);
        setColour (juce::TreeView::selectedItemBackgroundColourId, accent.withAlpha (0.35f));
        setColour (juce::Slider::thumbColourId, accent);
        setColour (juce::Slider::trackColourId, accent.withAlpha (0.6f));
        setColour (juce::Slider::backgroundColourId, panel2);
        setColour (juce::Slider::textBoxTextColourId, text);
        setColour (juce::Slider::textBoxOutlineColourId, line);
        setColour (juce::ToggleButton::textColourId, text);
        setColour (juce::ToggleButton::tickColourId, accent);
        setColour (juce::AlertWindow::backgroundColourId, panel2);
        setColour (juce::AlertWindow::textColourId, text);
        setColour (juce::AlertWindow::outlineColourId, line);
        setColour (juce::CaretComponent::caretColourId, accent);
        setColour (juce::ProgressBar::foregroundColourId, accent);
        setColour (juce::ProgressBar::backgroundColourId, panel2);
        setColour (juce::GroupComponent::outlineColourId, line);
        setColour (juce::GroupComponent::textColourId, textDim);
        setColour (juce::TabbedButtonBar::tabTextColourId, textDim);
        setColour (juce::TabbedButtonBar::frontTextColourId, text);
        setColour (juce::TabbedComponent::backgroundColourId, panel);
        setColour (juce::TabbedComponent::outlineColourId, line);
    }

    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float, juce::Slider& s) override
    {
        paint::knob (g, juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h), pos,
                     s.findColour (juce::Slider::thumbColourId), s.getProperties()["bipolar"], s.isMouseOverOrDragging());
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down) override
    {
        paint::key (g, b.getLocalBounds().toFloat(), b.getToggleState(), over, down, b.findColour (juce::TextButton::buttonOnColourId));
    }

    void drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool) override
    {
        g.setFont (Theme::ui (juce::jmin (12.0f, b.getHeight() * 0.5f), true));
        g.setColour (b.getToggleState() ? juce::Colours::white : Theme::text);
        g.drawFittedText (b.getButtonText(), b.getLocalBounds().reduced (4, 0), juce::Justification::centred, 1);
    }

    juce::Font getTextButtonFont (juce::TextButton&, int h) override { return Theme::ui (juce::jmin (12.0f, h * 0.5f), true); }
    juce::Font getComboBoxFont (juce::ComboBox&) override { return Theme::ui (12.0f); }
    juce::Font getPopupMenuFont() override { return Theme::ui (13.0f); }
};
