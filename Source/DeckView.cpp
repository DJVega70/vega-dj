#include "DeckView.h"

namespace
{
    juce::String timeString (double s)
    {
        s = juce::jmax (0.0, s);
        const int m = (int) s / 60;
        const double sec = s - m * 60;
        return juce::String (m) + ":" + juce::String (sec, 1).paddedLeft ('0', 4);
    }

    inline juce::PixelARGB argb (juce::Colour c) { return c.getPixelARGB(); }

    juce::Colour keyColour (int key)
    {
        if (key < 0) return Theme::textDim;
        const auto cam = analysis::camelot (key);
        const int num = cam.getIntValue();
        return juce::Colour::fromHSV (std::fmod ((num - 1) / 12.0f + 0.55f, 1.0f), 0.65f, 0.95f, 1.0f);
    }

    const char* modeNames[] { "HOT CUE", "PAD FX1", "BEAT JUMP", "SAMPLER", "KEYBOARD", "PAD FX2", "BEAT LOOP", "KEY SHIFT" };
    const int tabOrder[] { Ddj1000::hotCue, Ddj1000::beatLoop, Ddj1000::beatJump, Ddj1000::samplerMode, Ddj1000::padFx1, Ddj1000::padFx2, Ddj1000::keyboard, Ddj1000::keyShiftMode };
}

// =====================================================================================  WaveformStack
WaveformStack::WaveformStack (Engine& e) : engine (e) { setOpaque (true); }

juce::Rectangle<int> WaveformStack::laneBounds (int lane) const
{
    const int h = getHeight() / count;
    return { 0, lane * h, getWidth(), lane == count - 1 ? getHeight() - lane * h : h };
}

int WaveformStack::laneAt (int y) const { return juce::jlimit (0, count - 1, y / juce::jmax (1, getHeight() / count)); }


void WaveformStack::paint (juce::Graphics& g)
{
    g.fillAll (Theme::bg);
    for (int lane = 0; lane < count; ++lane)
        drawLane (g, laneBounds (lane).reduced (0, 1), laneDecks[(size_t) lane]);
}

void WaveformStack::drawLane (juce::Graphics& g, juce::Rectangle<int> r, int d)
{
    auto& deck = *engine.decks[(size_t) d];
    const auto col = Theme::deck (d);
    g.setColour (Theme::panel);
    g.fillRect (r);
    auto t = deck.track();

    // deck badge
    auto badge = r.removeFromLeft (26);
    g.setColour (col.withAlpha (0.18f));
    g.fillRect (badge);
    g.setColour (col);
    g.setFont (Theme::ui (13.0f, true));
    g.drawText (juce::String (d + 1), badge, juce::Justification::centred);

    if (t == nullptr || t->wLow.empty())
    {
        g.setColour (Theme::textFaint);
        g.setFont (Theme::ui (12.0f));
        g.drawText ("DECK " + juce::String (d + 1) + "  -  drop a track or press LOAD on the DDJ-1000", r, juce::Justification::centred);
        return;
    }

    const int w = r.getWidth(), h = r.getHeight();
    if (laneImage.getWidth() != w || laneImage.getHeight() != h)
        laneImage = juce::Image (juce::Image::ARGB, w, h, true);
    const double pos = deck.posSec.load();
    const double rate = juce::jmax (0.05, deck.rate.load());
    const double span = windowSec * rate;                    // track seconds across the lane
    const double secPerPx = span / w;
    const double colsPerSec = t->sampleRate / Track::waveHop;
    const int nCols = (int) t->wLow.size();
    const float mid = h * 0.5f;

    {
        juce::Image::BitmapData bd (laneImage, juce::Image::BitmapData::writeOnly);
        const auto bgPx = argb (Theme::panel), lowPx = argb (Theme::waveLow), midPx = argb (Theme::waveMid), hiPx = argb (Theme::waveHigh);
        const auto lowDim = argb (Theme::waveLow.darker (0.9f)), midDim = argb (Theme::waveMid.darker (1.1f)), hiDim = argb (Theme::waveHigh.darker (1.6f));
        for (int x = 0; x < w; ++x)
        {
            const double t0 = pos + (x - w * 0.5) * secPerPx;
            const int c0 = (int) std::floor (t0 * colsPerSec), c1 = juce::jmax (c0 + 1, (int) std::floor ((t0 + secPerPx) * colsPerSec));
            int lo = 0, mi = 0, hi = 0;
            for (int c = juce::jmax (0, c0); c < juce::jmin (nCols, c1); ++c)
            {
                lo = juce::jmax (lo, (int) t->wLow[(size_t) c]);
                mi = juce::jmax (mi, (int) t->wMid[(size_t) c]);
                hi = juce::jmax (hi, (int) t->wHigh[(size_t) c]);
            }
            const bool past = x < w / 2;
            const int aLo = (int) (lo / 255.0f * mid), aMi = (int) (mi / 255.0f * mid * 0.8f), aHi = (int) (hi / 255.0f * mid * 0.55f);
            for (int y = 0; y < h; ++y)
            {
                const int dy = (int) std::abs (y - mid);
                juce::PixelARGB p = bgPx;
                if (dy <= aHi) p = past ? hiDim : hiPx;
                else if (dy <= aMi) p = past ? midDim : midPx;
                else if (dy <= aLo) p = past ? lowDim : lowPx;
                *(juce::PixelARGB*) bd.getPixelPointer (x, y) = p;
            }
        }
    }
    g.drawImageAt (laneImage, r.getX(), r.getY());

    auto xFor = [&] (double sec) { return (float) (r.getX() + w * 0.5 + (sec - pos) / secPerPx); };

    // loop region
    const double li = deck.loopInSec.load(), lo = deck.loopOutSec.load();
    if (li >= 0)
    {
        const float x0 = xFor (li);
        const float x1 = lo > li ? xFor (lo) : x0 + 2;
        g.setColour (Theme::green.withAlpha (deck.looping.load() ? 0.22f : 0.10f));
        g.fillRect (juce::Rectangle<float> (x0, (float) r.getY(), x1 - x0, (float) h));
        g.setColour (Theme::green);
        g.fillRect (x0, (float) r.getY(), 1.5f, (float) h);
        if (lo > li) g.fillRect (x1, (float) r.getY(), 1.5f, (float) h);
    }

    // beat grid
    if (t->bpm > 0)
    {
        const double beat = 60.0 / t->bpm;
        const double first = t->firstBeat;
        const double tStart = pos - span * 0.5, tEnd = pos + span * 0.5;
        long k0 = (long) std::floor ((tStart - first) / beat), k1 = (long) std::ceil ((tEnd - first) / beat);
        if (secPerPx * 4 < beat)
            for (long k = k0; k <= k1; ++k)
            {
                const float x = xFor (first + k * beat);
                const bool bar = (k % 4) == 0, phrase = (k % 64) == 0;
                g.setColour (phrase ? Theme::red.withAlpha (0.8f) : (bar ? juce::Colours::white.withAlpha (0.55f) : juce::Colours::white.withAlpha (0.18f)));
                g.fillRect (x, (float) r.getY(), bar ? 1.5f : 1.0f, bar ? (float) h : h * 0.18f);
                if (! bar) g.fillRect (x, (float) r.getBottom() - h * 0.18f, 1.0f, h * 0.18f);
            }
    }

    // memory cues + cue + hot cues
    g.setColour (Theme::red);
    for (auto m : deck.getMemoryCues())
    {
        const float x = xFor (m);
        juce::Path p; p.addTriangle (x - 5, (float) r.getBottom(), x + 5, (float) r.getBottom(), x, (float) r.getBottom() - 7);
        g.fillPath (p);
    }
    {
        const float x = xFor (deck.cueSec.load());
        g.setColour (Theme::orange);
        juce::Path p; p.addTriangle (x - 6, (float) r.getY(), x + 6, (float) r.getY(), x, (float) r.getY() + 8);
        g.fillPath (p);
    }
    for (int i = 0; i < Deck::numHotCues; ++i)
    {
        const double hs = deck.hotSec[(size_t) i].load();
        if (hs < 0) continue;
        const float x = xFor (hs);
        if (x < r.getX() - 20 || x > r.getRight() + 20) continue;
        g.setColour (Theme::hotCue (i));
        g.fillRect (x, (float) r.getY(), 1.5f, (float) h);
        auto tag = juce::Rectangle<float> (x, (float) r.getY(), 14, 14);
        g.fillRoundedRectangle (tag, 2.0f);
        g.setColour (juce::Colours::black);
        g.setFont (Theme::ui (10.0f, true));
        g.drawText (juce::String::charToString ((juce::juce_wchar) ('A' + i)), tag, juce::Justification::centred);
    }
    // slip ghost
    if (deck.slipExcursion.load())
    {
        g.setColour (Theme::yellow.withAlpha (0.8f));
        g.fillRect (xFor (deck.slipSec.load()), (float) r.getY(), 1.0f, (float) h);
    }

    // playhead
    g.setColour (juce::Colours::white);
    g.fillRect ((float) r.getX() + w * 0.5f - 1.0f, (float) r.getY(), 2.0f, (float) h);
    g.setColour (col);
    g.fillRect (r.getX(), r.getBottom() - 2, w, 2);

    // phrase / beat counter (top left)
    if (t->bpm > 0)
    {
        const double beats = (pos - t->firstBeat) / (60.0 / t->bpm);
        const long b = (long) std::floor (beats);
        const long bar = b >= 0 ? b / 4 + 1 : 0;
        const int inBar = b >= 0 ? (int) (b % 4) + 1 : 0;
        g.setFont (Theme::mono (11.0f, true));
        g.setColour (Theme::text.withAlpha (0.85f));
        g.drawText (juce::String (bar) + "." + juce::String (inBar) + "   " + juce::String (16 - (int) ((b >= 0 ? b : 0) % 64) / 4) + " BARS TO PHRASE",
                    r.withTrimmedLeft (6).removeFromTop (16), juce::Justification::centredLeft);
    }
}

void WaveformStack::mouseDown (const juce::MouseEvent& e)
{
    dragDeck = laneDecks[(size_t) laneAt (e.y)];
    dragLastX = e.position.x;
}

void WaveformStack::mouseDrag (const juce::MouseEvent& e)
{
    if (dragDeck < 0) return;
    auto& deck = *engine.decks[(size_t) dragDeck];
    const double secPerPx = windowSec * juce::jmax (0.05, deck.rate.load()) / juce::jmax (1, getWidth());
    const double delta = -(e.position.x - dragLastX) * secPerPx;
    dragLastX = e.position.x;
    if (! deck.playing.load()) deck.post (Deck::Cmd::seekRelSeconds, 0, delta);
    else deck.jogBendTicks.fetch_add ((int) (-delta * 300));
}

void WaveformStack::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    windowSec = juce::jlimit (2.0, 40.0, windowSec * (w.deltaY > 0 ? 0.85 : 1.18));
    repaint();
}

// =====================================================================================  DeckView
DeckView::DeckView (Engine& e, Ddj1000& c, int i)
    : engine (e), ctl (c), deck (*e.decks[(size_t) i]), index (i), col (Theme::deck (i)),
      play ("PLAY", Theme::green), cue ("CUE", Theme::orange), syncKey ("SYNC", Theme::deck (i)), keylockKey ("KEY LOCK", Theme::deck (i)),
      quantKey ("Q", Theme::red), slipKey ("SLIP", Theme::purple), vinylKey ("VINYL", Theme::deck (i)),
      loopIn ("IN", Theme::green), loopOut ("OUT", Theme::green), loopHalf ("1/2X", Theme::green), loop4 ("4 BEAT", Theme::green),
      loopDouble ("2X", Theme::green), loopExit ("EXIT", Theme::green), jumpBack ("<< 4", Theme::deck (i)), jumpFwd ("4 >>", Theme::deck (i)),
      rangeKey ("10%", Theme::deck (i)), tempoFader (true, Theme::deck (i))
{
    using C = Deck::Cmd;
    auto add = [this] (juce::Component& comp) { addAndMakeVisible (comp); };

    play.isOn = [this] { return deck.playing.load(); };
    play.onDown = [this] { deck.post (C::playToggle); };
    play.fontH = 13.0f;
    cue.isOn = [this] { return ! deck.playing.load() && std::abs (deck.posSec.load() - deck.cueSec.load()) < 0.01 && deck.track() != nullptr; };
    cue.onDown = [this] { deck.post (C::cueDown); };
    cue.onUp = [this] { deck.post (C::cueUp); };
    cue.fontH = 13.0f;
    syncKey.isOn = [this] { return deck.sync.load(); };
    syncKey.onDown = [this] { engine.toggleSync (index); };
    syncKey.onRightClick = [this] (const juce::MouseEvent&) { engine.setSyncMaster (deck.syncMaster.load() ? -1 : index); };
    keylockKey.isOn = [this] { return deck.keylock.load(); };
    keylockKey.onDown = [this] { deck.keylock.store (! deck.keylock.load()); };
    quantKey.isOn = [this] { return deck.quantize.load(); };
    quantKey.onDown = [this] { const bool q = ! deck.quantize.load(); for (auto& d : engine.decks) d->quantize.store (q); };
    slipKey.isOn = [this] { return deck.slip.load(); };
    slipKey.onDown = [this] { deck.slip.store (! deck.slip.load()); };
    vinylKey.isOn = [this] { return deck.vinyl.load(); };
    vinylKey.onDown = [this] { deck.vinyl.store (! deck.vinyl.load()); };
    loopIn.onDown = [this] { deck.post (C::loopIn); };
    loopOut.onDown = [this] { deck.post (C::loopOut); };
    loopHalf.onDown = [this] { deck.post (C::loopHalve); };
    loopDouble.onDown = [this] { deck.post (C::loopDouble); };
    loop4.onDown = [this] { deck.post (C::fourBeatExit); };
    loop4.isOn = [this] { return deck.looping.load(); };
    loopExit.onDown = [this] { deck.post (C::reloop); };
    loopExit.isOn = [this] { return false; };
    loopExit.text = "RELOOP";
    jumpBack.onDown = [this] { deck.post (C::beatJump, 0, -4); };
    jumpFwd.onDown = [this] { deck.post (C::beatJump, 0, 4); };
    rangeKey.onDown = [this] { deck.tempoRange.store ((deck.tempoRange.load() + 1) % 4); };
    tempoFader.get = [this] { return 0.5f - deck.tempo.load() * 0.5f; };     // top = minus, like the DDJ-1000
    tempoFader.set = [this] (float v) { deck.tempo.store ((0.5f - v) * 2.0f); };

    for (auto* k : { &play, &cue, &syncKey, &keylockKey, &quantKey, &slipKey, &vinylKey, &loopIn, &loopOut, &loopHalf, &loop4, &loopDouble,
                     &loopExit, &jumpBack, &jumpFwd, &rangeKey })
        add (*k);
    add (tempoFader);

    for (int m = 0; m < 8; ++m)
    {
        auto* tab = modeTabs.add (new ui::Key (modeNames[tabOrder[m]], col));
        tab->fontH = 9.0f;
        const int mode = tabOrder[m];
        tab->isOn = [this, mode] { return ctl.padMode[(size_t) index].load() == mode; };
        tab->onDown = [this, mode]
        {
            auto& pm = ctl.padMode[(size_t) index];
            if (pm.load() == mode) ctl.padPage[(size_t) index].store (1 - ctl.padPage[(size_t) index].load());
            else { pm.store (mode); ctl.padPage[(size_t) index].store (0); }
        };
        add (*tab);
    }
    for (int p = 0; p < 8; ++p)
    {
        auto* pad = pads.add (new ui::Key ({}, col));
        pad->fontH = 10.0f;
        pad->onDown = [this, p] { Ddj1000::padAction (engine, index, ctl.padMode[(size_t) index].load(), p, ctl.padPage[(size_t) index].load(),
                                                      juce::ModifierKeys::currentModifiers.isShiftDown(), true); };
        pad->onUp = [this, p] { Ddj1000::padAction (engine, index, ctl.padMode[(size_t) index].load(), p, ctl.padPage[(size_t) index].load(), false, false); };
        add (*pad);
    }
}

void DeckView::setCompact (bool c)
{
    compact = c;
    for (juce::Component* k : std::initializer_list<juce::Component*> { &quantKey, &slipKey, &vinylKey, &loopIn, &loopOut, &loopHalf, &loopDouble, &loopExit, &jumpBack, &jumpFwd })
        k->setVisible (! c);
    resized();
}

void DeckView::refresh()
{
    const int mode = ctl.padMode[(size_t) index].load(), page = ctl.padPage[(size_t) index].load();
    for (int p = 0; p < 8; ++p)
    {
        auto* pad = pads[p];
        const auto c = Ddj1000::padColour (engine, index, mode, p, page);
        pad->lit = c.isTransparent() ? col : c.withAlpha (1.0f);
        pad->isOn = [c] { return ! c.isTransparent(); };
        pad->text = Ddj1000::padLabel (mode, p, page);
    }
    static const char* ranges[] { "6%", "10%", "16%", "WIDE" };
    rangeKey.text = ranges[deck.tempoRange.load()];
    repaint();
}

void DeckView::resized()
{
    auto r = getLocalBounds().reduced (8);
    headerArea = r.removeFromTop (compact ? 34 : 44);
    r.removeFromTop (4);
    overviewArea = r.removeFromTop (compact ? 26 : 38);
    r.removeFromTop (6);

    if (compact)
    {
        auto row = r.removeFromTop (juce::jmin (34, r.getHeight()));
        cue.setBounds (row.removeFromLeft (56)); row.removeFromLeft (4);
        play.setBounds (row.removeFromLeft (56)); row.removeFromLeft (4);
        syncKey.setBounds (row.removeFromLeft (52)); row.removeFromLeft (4);
        keylockKey.setBounds (row.removeFromLeft (64)); row.removeFromLeft (4);
        loop4.setBounds (row.removeFromLeft (56)); row.removeFromLeft (4);
        rangeKey.setBounds (row.removeFromRight (44)); row.removeFromRight (4);
        tempoFader.vertical = false;
        tempoFader.setBounds (row);
        r.removeFromTop (6);
        // one row of tabs + one row of 8 pads when there is room
        const bool room = r.getHeight() >= 60;
        for (auto* p : pads) p->setVisible (room);
        for (auto* t : modeTabs) t->setVisible (room);
        if (room)
        {
            auto tabs = r.removeFromTop (16);
            const int tw = tabs.getWidth() / 8;
            for (int i = 0; i < 8; ++i) modeTabs[i]->setBounds (tabs.removeFromLeft (i == 7 ? tabs.getWidth() : tw).reduced (1, 0));
            r.removeFromTop (4);
            auto padRow = r.withHeight (juce::jmin (r.getHeight(), 70));
            const int pw = padRow.getWidth() / 8;
            for (int p = 0; p < 8; ++p) pads[p]->setBounds (juce::Rectangle<int> (padRow.getX() + p * pw, padRow.getY(), pw, padRow.getHeight()).reduced (2));
        }
        return;
    }
    tempoFader.vertical = true;
    for (auto* p : pads) p->setVisible (true);
    for (auto* t : modeTabs) t->setVisible (true);
    auto right = r.removeFromRight (58);
    rangeKey.setBounds (right.removeFromBottom (24));
    right.removeFromBottom (4);
    tempoFader.setBounds (right);
    r.removeFromRight (8);

    auto left = r.removeFromLeft (76);
    const int bh = juce::jmin (40, (left.getHeight() - 16) / 4);
    syncKey.setBounds (left.removeFromTop (bh).reduced (0, 1)); left.removeFromTop (4);
    keylockKey.setBounds (left.removeFromTop (bh - 8).reduced (0, 1)); left.removeFromTop (4);
    play.setBounds (left.removeFromBottom (bh + 10)); left.removeFromBottom (6);
    cue.setBounds (left.removeFromBottom (bh + 10));
    r.removeFromLeft (8);

    auto toggles = r.removeFromBottom (24);
    const int tw = toggles.getWidth() / 5;
    quantKey.setBounds (toggles.removeFromLeft (tw).reduced (2, 0));
    slipKey.setBounds (toggles.removeFromLeft (tw).reduced (2, 0));
    vinylKey.setBounds (toggles.removeFromLeft (tw).reduced (2, 0));
    jumpBack.setBounds (toggles.removeFromLeft (tw).reduced (2, 0));
    jumpFwd.setBounds (toggles.reduced (2, 0));
    r.removeFromBottom (4);
    auto loops = r.removeFromBottom (24);
    const int lw = loops.getWidth() / 6;
    for (auto* k : { &loopIn, &loopOut, &loopHalf, &loop4, &loopDouble })
        k->setBounds (loops.removeFromLeft (lw).reduced (2, 0));
    loopExit.setBounds (loops.reduced (2, 0));
    r.removeFromBottom (6);
    layoutPads (r);
}

void DeckView::layoutPads (juce::Rectangle<int> r)
{
    auto tabs = r.removeFromTop (18);
    const int tw = tabs.getWidth() / 8;
    for (int i = 0; i < 8; ++i) modeTabs[i]->setBounds (tabs.removeFromLeft (i == 7 ? tabs.getWidth() : tw).reduced (1, 0));
    r.removeFromTop (4);
    const int pw = r.getWidth() / 4, ph = r.getHeight() / 2;
    for (int p = 0; p < 8; ++p)
        pads[p]->setBounds (juce::Rectangle<int> (r.getX() + (p % 4) * pw, r.getY() + (p / 4) * ph, pw, ph).reduced (3));
}

void DeckView::drawOverview (juce::Graphics& g, juce::Rectangle<int> r)
{
    g.setColour (Theme::bg);
    g.fillRoundedRectangle (r.toFloat(), 4.0f);
    auto t = deck.track();
    if (t == nullptr || t->wLow.empty()) return;
    if (overviewFor != deck.loadCounter.load() || overviewWidth != r.getWidth() || ! overviewImage.isValid() || overviewImage.getHeight() != r.getHeight())
    {
        overviewFor = deck.loadCounter.load();
        overviewWidth = r.getWidth();
        overviewImage = juce::Image (juce::Image::ARGB, r.getWidth(), r.getHeight(), true);
        juce::Graphics ig (overviewImage);
        const int n = (int) t->wLow.size();
        const float mid = r.getHeight() * 0.5f;
        for (int x = 0; x < r.getWidth(); ++x)
        {
            const int c0 = (int) ((juce::int64) x * n / r.getWidth()), c1 = juce::jmax (c0 + 1, (int) ((juce::int64) (x + 1) * n / r.getWidth()));
            int lo = 0, mi = 0, hi = 0;
            for (int c = c0; c < c1 && c < n; ++c)
            {
                lo = juce::jmax (lo, (int) t->wLow[(size_t) c]); mi = juce::jmax (mi, (int) t->wMid[(size_t) c]); hi = juce::jmax (hi, (int) t->wHigh[(size_t) c]);
            }
            ig.setColour (Theme::waveLow); ig.fillRect ((float) x, mid - lo / 255.0f * mid, 1.0f, lo / 255.0f * mid * 2);
            ig.setColour (Theme::waveMid); ig.fillRect ((float) x, mid - mi / 255.0f * mid * 0.8f, 1.0f, mi / 255.0f * mid * 1.6f);
            ig.setColour (Theme::waveHigh); ig.fillRect ((float) x, mid - hi / 255.0f * mid * 0.5f, 1.0f, hi / 255.0f * mid);
        }
    }
    g.drawImageAt (overviewImage, r.getX(), r.getY());
    const double len = juce::jmax (0.001, t->lengthSeconds());
    auto xFor = [&] (double s) { return (float) (r.getX() + s / len * r.getWidth()); };
    const float px = xFor (deck.posSec.load());
    g.setColour (juce::Colours::black.withAlpha (0.5f));
    g.fillRect (juce::Rectangle<float> ((float) r.getX(), (float) r.getY(), px - r.getX(), (float) r.getHeight()));
    if (deck.loopInSec.load() >= 0 && deck.loopOutSec.load() > deck.loopInSec.load())
    {
        g.setColour (Theme::green.withAlpha (0.35f));
        g.fillRect (juce::Rectangle<float> (xFor (deck.loopInSec.load()), (float) r.getY(), juce::jmax (2.0f, xFor (deck.loopOutSec.load()) - xFor (deck.loopInSec.load())), (float) r.getHeight()));
    }
    for (int i = 0; i < Deck::numHotCues; ++i)
        if (deck.hotSec[(size_t) i].load() >= 0)
        {
            g.setColour (Theme::hotCue (i));
            g.fillRect (xFor (deck.hotSec[(size_t) i].load()), (float) r.getY(), 2.0f, (float) r.getHeight());
        }
    g.setColour (Theme::orange);
    g.fillRect (xFor (deck.cueSec.load()), (float) r.getY(), 2.0f, 6.0f);
    g.setColour (juce::Colours::white);
    g.fillRect (px - 1.0f, (float) r.getY() - 1, 2.0f, (float) r.getHeight() + 2);
    // end-of-track warning
    if (len - deck.posSec.load() < 30.0 && deck.playing.load() && (juce::Time::getMillisecondCounter() / 400) % 2 == 0)
    {
        g.setColour (Theme::red);
        g.drawRoundedRectangle (r.toFloat(), 4.0f, 2.0f);
    }
}

void DeckView::paint (juce::Graphics& g)
{
    paint::panelBox (g, getLocalBounds().toFloat().reduced (1.0f));
    auto t = deck.track();

    auto h = headerArea;
    // deck badge
    auto badge = h.removeFromLeft (compact ? 30 : 38).toFloat();
    g.setColour (col);
    g.fillRoundedRectangle (badge.reduced (0, compact ? 2.0f : 4.0f), 5.0f);
    g.setColour (juce::Colours::black);
    g.setFont (Theme::ui (compact ? 16.0f : 20.0f, true));
    g.drawText (juce::String (index + 1), badge, juce::Justification::centred);
    if (engine.syncMasterDeck.load() == index && t != nullptr)
    {
        g.setColour (Theme::yellow);
        g.setFont (Theme::ui (8.0f, true));
        g.drawText ("MASTER", badge.withTrimmedTop (badge.getHeight() - 11), juce::Justification::centred);
    }
    h.removeFromLeft (8);

    // right: BPM / key / time
    auto info = h.removeFromRight (compact ? 210 : 250);
    const double bpm = deck.effBpm.load();
    auto bpmArea = info.removeFromRight (compact ? 70 : 84);
    g.setColour (Theme::text);
    g.setFont (Theme::mono (compact ? 18.0f : 24.0f, true));
    g.drawText (bpm > 0 ? juce::String (bpm, 1) : "--.-", bpmArea.removeFromTop (bpmArea.getHeight() * 2 / 3), juce::Justification::centredRight);
    const double pct = (deck.rate.load() - 1.0) * 100.0;
    g.setFont (Theme::mono (10.0f));
    g.setColour (std::abs (pct) < 0.05 ? Theme::textDim : col);
    g.drawText ((pct >= 0 ? "+" : "") + juce::String (pct, 2) + "%", bpmArea, juce::Justification::centredRight);

    auto keyArea = info.removeFromRight (48).reduced (4, compact ? 4 : 8);
    const int key = deck.effectiveKey();
    g.setColour (keyColour (key).withAlpha (0.2f));
    g.fillRoundedRectangle (keyArea.toFloat(), 4.0f);
    g.setColour (keyColour (key));
    g.setFont (Theme::ui (13.0f, true));
    g.drawText (analysis::camelot (key), keyArea, juce::Justification::centred);
    if (deck.keyShift.load() != 0)
    {
        g.setFont (Theme::ui (8.0f, true));
        g.drawText ((deck.keyShift.load() > 0 ? "+" : "") + juce::String (deck.keyShift.load()), keyArea.translated (0, keyArea.getHeight() / 2 + 6), juce::Justification::centredTop);
    }

    if (t != nullptr)
    {
        const double pos = deck.posSec.load();
        g.setFont (Theme::mono (compact ? 12.0f : 14.0f, true));
        g.setColour (Theme::text);
        auto times = info.reduced (4, 0);
        g.drawText ("-" + timeString (t->lengthSeconds() - pos), times.removeFromTop (times.getHeight() / 2), juce::Justification::centredRight);
        g.setColour (Theme::textDim);
        g.setFont (Theme::mono (11.0f));
        g.drawText (timeString (pos), times, juce::Justification::centredRight);
    }

    // title / artist
    g.setColour (Theme::text);
    g.setFont (Theme::ui (compact ? 13.0f : 15.0f, true));
    if (loading.load())
        g.drawText ("Loading + analysing...", h, juce::Justification::centredLeft);
    else if (t != nullptr)
    {
        g.drawText (t->title, h.removeFromTop (h.getHeight() / 2 + 2), juce::Justification::bottomLeft);
        g.setColour (Theme::textDim);
        g.setFont (Theme::ui (12.0f));
        g.drawText (t->artist, h, juce::Justification::topLeft);
    }
    else
    {
        g.setColour (Theme::textFaint);
        g.drawText ("No track", h, juce::Justification::centredLeft);
    }
    if (notice.isNotEmpty())
    {
        g.setColour (Theme::red);
        g.setFont (Theme::ui (11.0f, true));
        g.drawText (notice, headerArea.withTrimmedLeft (50), juce::Justification::bottomLeft);
    }

    drawOverview (g, overviewArea);

    if (! compact && deck.loopAdjustMode.load() != 0)
    {
        g.setColour (Theme::green);
        g.setFont (Theme::ui (10.0f, true));
        g.drawText (deck.loopAdjustMode.load() == 1 ? "JOG: LOOP IN ADJUST" : "JOG: LOOP OUT ADJUST", overviewArea, juce::Justification::centred);
    }
}

void DeckView::mouseDown (const juce::MouseEvent& e)
{
    if (overviewArea.contains (e.getPosition()))
        if (auto t = deck.track())
            deck.post (Deck::Cmd::seekSeconds, 0, (e.x - overviewArea.getX()) / (double) overviewArea.getWidth() * t->lengthSeconds());
}

void DeckView::filesDropped (const juce::StringArray& files, int, int)
{
    if (files.size() > 0 && onLoadFile) onLoadFile (index, juce::File (files[0]));
}

void DeckView::itemDropped (const SourceDetails& s)
{
    const juce::File f (s.description.toString());
    if (f.existsAsFile() && onLoadFile) onLoadFile (index, f);
}
