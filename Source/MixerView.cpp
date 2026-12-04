#include "MixerView.h"

MixerView::MixerView (Engine& e) : engine (e)
{
    for (int i = 0; i < 4; ++i)
    {
        auto& s = strips[(size_t) i];
        auto& c = engine.channels[(size_t) i];
        const auto col = Theme::deck (i);
        auto knob = [&] (const char* name, std::atomic<float>& v, bool bipolar = true)
        {
            juce::ignoreUnused (name);
            auto k = std::make_unique<ui::Knob> (juce::String(), col, bipolar);
            k->get = [&v] { return v.load(); };
            k->set = [&v] (float x) { v.store (x); };
            addAndMakeVisible (*k);
            return k;
        };
        s.trim = knob ("TRIM", c.trim);
        s.hi = knob ("HI", c.hi);
        s.mid = knob ("MID", c.mid);
        s.low = knob ("LOW", c.low);
        s.color = knob ("COLOR", c.color);
        s.cue = std::make_unique<ui::Key> ("CUE", Theme::orange);
        s.cue->isOn = [&c] { return c.cue.load(); };
        s.cue->onDown = [&c] { c.cue.store (! c.cue.load()); };
        addAndMakeVisible (*s.cue);
        s.xf = std::make_unique<ui::Key> ("THRU", col);
        s.xf->fontH = 9.0f;
        s.xf->isOn = [&c] { return c.xf.load() != 1; };
        s.xf->onDown = [&c] { c.xf.store ((c.xf.load() + 1) % 3); };
        addAndMakeVisible (*s.xf);
        s.fader = std::make_unique<ui::Fader> (true, col);
        s.fader->defaultValue = 1.0f;
        s.fader->get = [&c] { return c.fader.load(); };
        s.fader->set = [&c] (float v) { c.fader.store (v); };
        addAndMakeVisible (*s.fader);
    }

    static const char* colorNames[] { "D-ECHO", "PITCH", "NOISE", "FILTER" };
    static const fx::ColorType colorTypes[] { fx::ColorType::dubEcho, fx::ColorType::pitch, fx::ColorType::noise, fx::ColorType::filter };
    for (int i = 0; i < 4; ++i)
    {
        auto* k = colorKeys.add (new ui::Key (colorNames[i], Theme::accent));
        k->fontH = 9.5f;
        const int t = (int) colorTypes[i];
        k->isOn = [this, t] { return engine.colorType.load() == t; };
        k->onDown = [this, t] { engine.colorType.store (t); };
        addAndMakeVisible (*k);
    }

    crossfader.get = [this] { return engine.crossfader.load(); };
    crossfader.set = [this] (float v) { engine.crossfader.store (v); };
    addAndMakeVisible (crossfader);
    headMix.get = [this] { return engine.headMix.load(); };
    headMix.set = [this] (float v) { engine.headMix.store (v); };
    samplerVol.get = [this] { return engine.samplerVol.load(); };
    samplerVol.set = [this] (float v) { engine.samplerVol.store (v); };
    samplerVol.defaultValue = 0.8f;
    fxLevel.get = [this] { return engine.beatLevel.load(); };
    fxLevel.set = [this] (float v) { engine.beatLevel.store (v); };
    for (auto* k : { &headMix, &samplerVol, &fxLevel }) addAndMakeVisible (*k);

    masterCue.isOn = [this] { return engine.masterCue.load(); };
    masterCue.onDown = [this] { engine.masterCue.store (! engine.masterCue.load()); };
    samplerCue.isOn = [this] { return engine.samplerCue.load(); };
    samplerCue.onDown = [this] { engine.samplerCue.store (! engine.samplerCue.load()); };
    fxOn.isOn = [this] { return engine.beatOn.load(); };
    fxOn.onDown = [this] { engine.beatOn.store (! engine.beatOn.load()); };
    beatLeft.onDown = [this] { engine.beatFrac.store (juce::jmax (0, engine.beatFrac.load() - 1)); };
    beatRight.onDown = [this] { engine.beatFrac.store (juce::jmin (fx::numBeatFractions - 1, engine.beatFrac.load() + 1)); };
    for (auto* k : { &masterCue, &samplerCue, &fxOn, &beatLeft, &beatRight }) { k->fontH = 9.5f; addAndMakeVisible (*k); }
}

void MixerView::refresh()
{
    static const char* xfNames[] { "A", "THRU", "B" };
    for (int i = 0; i < 4; ++i)
        strips[(size_t) i].xf->text = xfNames[engine.channels[(size_t) i].xf.load()];
    repaint();
}

void MixerView::resized()
{
    auto r = getLocalBounds().reduced (8);

    // beat fx (bottom)
    auto fxRow = r.removeFromBottom (48);
    fxOn.setBounds (fxRow.removeFromRight (56).reduced (2, 8));
    fxLevel.setBounds (fxRow.removeFromRight (58));
    auto beat = fxRow.removeFromRight (86).reduced (0, 10);
    beatLeft.setBounds (beat.removeFromLeft (22));
    beatRight.setBounds (beat.removeFromRight (22));
    fxBeatArea = beat;
    fxTypeArea = fxRow.removeFromTop (fxRow.getHeight() / 2).reduced (2, 1);
    fxChArea = fxRow.reduced (2, 1);
    r.removeFromBottom (6);

    // right column: phones / sampler / master meter
    auto side = r.removeFromRight (70);
    r.removeFromRight (4);
    headMix.setBounds (side.removeFromTop (54));
    samplerVol.setBounds (side.removeFromTop (54));
    side.removeFromTop (4);
    masterCue.setBounds (side.removeFromTop (30).reduced (2, 2));
    samplerCue.setBounds (side.removeFromTop (30).reduced (2, 2));
    side.removeFromTop (6);
    masterMeterArea = side.withSizeKeepingCentre (18, side.getHeight());

    auto xfRow = r.removeFromBottom (32);
    crossfader.setBounds (xfRow.reduced (juce::jmax (10, xfRow.getWidth() / 6), 2));
    r.removeFromBottom (4);

    auto colorRow = r.removeFromTop (22);
    const int cw = colorRow.getWidth() / 4;
    for (int i = 0; i < 4; ++i) colorKeys[i]->setBounds (colorRow.removeFromLeft (i == 3 ? colorRow.getWidth() : cw).reduced (2, 0));
    r.removeFromTop (4);

    labelGutter = r.removeFromLeft (34);
    const int sw = r.getWidth() / 4;
    const int order[] { 2, 0, 1, 3 };   // DDJ-1000 channel order on screen: CH3 CH1 CH2 CH4
    for (int k = 0; k < 4; ++k)
    {
        auto& s = strips[(size_t) order[k]];
        auto col = r.withX (r.getX() + k * sw).withWidth (sw).reduced (3, 0);
        s.header = col.removeFromTop (16);
        const int kh = juce::jlimit (30, 46, (col.getHeight() - 140) / 5);
        int ki = 0;
        for (auto* knob : { s.trim.get(), s.hi.get(), s.mid.get(), s.low.get(), s.color.get() })
        {
            auto kr = col.removeFromTop (kh);
            knobRows[(size_t) ki++] = kr.withX (labelGutter.getX()).withWidth (labelGutter.getWidth());
            knob->setBounds (kr.withSizeKeepingCentre (juce::jmin (sw - 6, kh), kh));
        }
        col.removeFromTop (3);
        s.cue->setBounds (col.removeFromTop (20).reduced (6, 0));
        col.removeFromTop (3);
        s.xf->setBounds (col.removeFromBottom (18).reduced (8, 0));
        col.removeFromBottom (3);
        s.meter = col.removeFromRight (6).reduced (0, 4);
        s.fader->setBounds (col);
    }
}

void MixerView::paint (juce::Graphics& g)
{
    paint::panelBox (g, getLocalBounds().toFloat().reduced (1.0f));
    for (int i = 0; i < 4; ++i)
    {
        auto& s = strips[(size_t) i];
        g.setColour (Theme::deck (i));
        g.setFont (Theme::ui (11.0f, true));
        g.drawText ("CH " + juce::String (i + 1) + (engine.channels[(size_t) i].usbSource.load() ? "" : "  LINE"), s.header, juce::Justification::centred);
        paint::meter (g, s.meter.toFloat(), engine.channels[(size_t) i].peak.load());
    }
    static const char* rowNames[] { "TRIM", "HI", "MID", "LOW", "COLOR" };
    for (int i = 0; i < 5; ++i)
        paint::label (g, knobRows[(size_t) i], rowNames[i], i == 4 ? Theme::accent : Theme::textDim, 8.5f, juce::Justification::centredLeft);
    auto mm = masterMeterArea.toFloat();
    paint::meter (g, mm.removeFromLeft (mm.getWidth() / 2 - 1), engine.masterPeakL.load());
    mm.removeFromLeft (2);
    paint::meter (g, mm, engine.masterPeakR.load());

    // BEAT FX display
    paint::label (g, fxTypeArea.withWidth (40), "BEAT FX", Theme::red, 9.0f, juce::Justification::centredLeft);
    g.setColour (Theme::bg);
    g.fillRoundedRectangle (fxTypeArea.withTrimmedLeft (44).toFloat(), 3.0f);
    g.setColour (Theme::text);
    g.setFont (Theme::ui (11.0f, true));
    g.drawText (fx::beatTypeName ((fx::BeatType) engine.beatType.load()), fxTypeArea.withTrimmedLeft (50), juce::Justification::centredLeft);
    static const char* chNames[] { "CH1", "CH2", "CH3", "CH4", "MASTER", "MIC", "SAMPLER" };
    const int bc = engine.beatChannel.load();
    paint::label (g, fxChArea.withWidth (40), "TO", Theme::textDim, 9.0f, juce::Justification::centredLeft);
    g.setColour (Theme::bg);
    g.fillRoundedRectangle (fxChArea.withTrimmedLeft (44).toFloat(), 3.0f);
    g.setColour (Theme::text);
    juce::String ch = chNames[juce::jlimit (0, 6, bc)];
    if (bc == 4 && engine.hardwareMasterFx.load()) ch += "  (DDJ-1000 hardware)";
    g.drawText (ch, fxChArea.withTrimmedLeft (50), juce::Justification::centredLeft);
    g.setColour (Theme::bg);
    g.fillRoundedRectangle (fxBeatArea.toFloat().reduced (2, 0), 3.0f);
    g.setColour (Theme::text);
    g.setFont (Theme::mono (12.0f, true));
    g.drawText (fx::beatFractionName (engine.beatFrac.load()), fxBeatArea, juce::Justification::centred);
}

void MixerView::mouseDown (const juce::MouseEvent& e)
{
    if (fxTypeArea.contains (e.getPosition()))
    {
        juce::PopupMenu m;
        for (int i = 0; i < (int) fx::BeatType::count; ++i)
            m.addItem (i + 1, fx::beatTypeName ((fx::BeatType) i), true, engine.beatType.load() == i);
        m.showMenuAsync ({}, [this] (int r) { if (r > 0) engine.beatType.store (r - 1); });
    }
    else if (fxChArea.contains (e.getPosition()))
    {
        juce::PopupMenu m;
        static const char* chNames[] { "CH1", "CH2", "CH3", "CH4", "MASTER", "MIC", "SAMPLER" };
        for (int i = 0; i < 7; ++i) m.addItem (i + 1, chNames[i], true, engine.beatChannel.load() == i);
        m.showMenuAsync ({}, [this] (int r) { if (r > 0) engine.beatChannel.store (r - 1); });
    }
}

// =====================================================================  MiniMixer
MiniMixer::MiniMixer (Engine& e) : engine (e)
{
    for (int i = 0; i < 4; ++i)
    {
        auto& s = strips[(size_t) i];
        auto& c = engine.channels[(size_t) i];
        auto knob = [&] (std::atomic<float>& v, juce::Colour col)
        {
            auto k = std::make_unique<ui::Knob> (juce::String(), col, true);
            k->get = [&v] { return v.load(); };
            k->set = [&v] (float x) { v.store (x); };
            addChildComponent (*k);
            return k;
        };
        s.trim = knob (c.trim, Theme::text);
        s.hi = knob (c.hi, Theme::text);
        s.mid = knob (c.mid, Theme::text);
        s.low = knob (c.low, Theme::text);
        s.color = knob (c.color, Theme::accent);
        s.cue = std::make_unique<ui::Key> ("CUE", Theme::orange);
        s.cue->fontH = 9.0f;
        s.cue->isOn = [&c] { return c.cue.load(); };
        s.cue->onDown = [&c] { c.cue.store (! c.cue.load()); };
        addChildComponent (*s.cue);
        static const char* stemNames[] { "VOCAL", "INST", "DRUMS" };
        static const juce::Colour stemCols[] { juce::Colour (0xffff5c9d), juce::Colour (0xff22d3ee), juce::Colour (0xffffc93c) };
        for (int k = 0; k < 3; ++k)
        {
            auto key = std::make_unique<ui::Key> (stemNames[k], stemCols[k]);
            key->fontH = 8.0f;
            auto& deck = *engine.decks[(size_t) i];
            key->isOn = [this, &deck, i, k] { return (stemsReady && stemsReady (i)) && deck.stemOn[(size_t) k].load(); };
            key->onDown = [this, &deck, i, k]
            {
                if (! (stemsReady && stemsReady (i))) { if (onPrepareStems) onPrepareStems (i); return; }
                if (juce::ModifierKeys::currentModifiers.isShiftDown())          // SHIFT: solo
                    for (int j = 0; j < 3; ++j) deck.stemOn[(size_t) j].store (j == k);
                else deck.stemOn[(size_t) k].store (! deck.stemOn[(size_t) k].load());
            };
            addChildComponent (*key);
            s.stem[(size_t) k] = std::move (key);
        }
        s.fader = std::make_unique<ui::Fader> (true, Theme::text);
        s.fader->defaultValue = 1.0f;
        s.fader->get = [&c] { return c.fader.load(); };
        s.fader->set = [&c] (float v) { c.fader.store (v); };
        addChildComponent (*s.fader);
    }
    crossfader.get = [this] { return engine.crossfader.load(); };
    crossfader.set = [this] (float v) { engine.crossfader.store (v); };
    headMix.get = [this] { return engine.headMix.load(); };
    headMix.set = [this] (float v) { engine.headMix.store (v); };
    addAndMakeVisible (crossfader);
    addAndMakeVisible (headMix);
}

void MiniMixer::resized()
{
    for (auto& s : strips)
        for (juce::Component* c : std::initializer_list<juce::Component*> { s.trim.get(), s.hi.get(), s.mid.get(), s.low.get(), s.color.get(), s.cue.get(), s.fader.get(),
                                                                             s.stem[0].get(), s.stem[1].get(), s.stem[2].get() })
            c->setVisible (false);
    auto r = getLocalBounds().reduced (4, 4);
    auto bottom = r.removeFromBottom (30);
    headMix.setBounds (bottom.removeFromLeft (30));
    mixLabel = headMix.getBounds().translated (0, -2);
    crossfader.setBounds (bottom.reduced (4, 3));
    r.removeFromBottom (4);
    labelCol = r.removeFromLeft (26);
    if (visible.empty()) return;
    const int sw = r.getWidth() / (int) visible.size();
    for (size_t k = 0; k < visible.size(); ++k)
    {
        auto& s = strips[(size_t) visible[k]];
        auto col = r.withX (r.getX() + (int) k * sw).withWidth (sw).reduced (2, 0);
        s.header = col.removeFromTop (14);
        const int kh = juce::jlimit (18, 34, (col.getHeight() - 140) / 5);
        int i = 0;
        for (auto* knob : { s.trim.get(), s.hi.get(), s.mid.get(), s.low.get(), s.color.get() })
        {
            auto kr = col.removeFromTop (kh);
            rows[(size_t) i++] = kr.withX (labelCol.getX()).withWidth (labelCol.getWidth());
            knob->setBounds (kr.withSizeKeepingCentre (kh, kh));
            knob->setVisible (true);
        }
        col.removeFromTop (3);
        for (auto& k : s.stem)
        {
            k->setBounds (col.removeFromTop (15).reduced (3, 0));
            k->setVisible (true);
            col.removeFromTop (2);
        }
        col.removeFromTop (2);
        s.cue->setBounds (col.removeFromTop (18).reduced (4, 0));
        s.cue->setVisible (true);
        col.removeFromTop (3);
        s.meter = col.removeFromRight (4);
        s.fader->setBounds (col);
        s.fader->setVisible (true);
    }
}

void MiniMixer::paint (juce::Graphics& g)
{
    g.setColour (Theme::panel);
    g.fillRect (getLocalBounds());
    g.setColour (Theme::line);
    g.drawRect (getLocalBounds());
    static const char* names[] { "TRIM", "HIGH", "MID", "LOW", "CFX" };
    for (int i = 0; i < 5; ++i)
        if (! rows[(size_t) i].isEmpty())
            paint::label (g, rows[(size_t) i], names[i], i == 4 ? Theme::accent : Theme::textDim, 8.0f, juce::Justification::centredLeft);
    for (auto d : visible)
    {
        auto& s = strips[(size_t) d];
        g.setColour (Theme::deck (d));
        g.setFont (Theme::ui (10.0f, true));
        g.drawText (juce::String (d + 1) + (engine.channels[(size_t) d].usbSource.load() ? "" : " LINE"), s.header, juce::Justification::centred);
        paint::meter (g, s.meter.toFloat(), engine.channels[(size_t) d].peak.load());
    }
}
