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

}

// =====================================================================================  WaveformStack
WaveformStack::WaveformStack (Engine& e) : engineRef (e), engine (e) { setOpaque (true); }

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
    if (dropLane >= 0)
    {
        auto b = laneBounds (dropLane).toFloat().reduced (1.0f);
        g.setColour (Theme::accent.withAlpha (0.18f));
        g.fillRect (b);
        g.setColour (Theme::accent);
        g.drawRect (b, 2.0f);
        g.setFont (Theme::ui (14.0f, true));
        g.drawText ("LOAD TO DECK " + juce::String (laneDecks[(size_t) dropLane] + 1), b.toNearestInt(), juce::Justification::centred);
    }
}

void WaveformStack::drawLane (juce::Graphics& g, juce::Rectangle<int> r, int d)
{
    auto& deck = *engine.decks[(size_t) d];
    const auto col = Theme::deck (d);
    g.setColour (juce::Colour (0xff050506));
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
        if (dropLane >= 0 && laneDecks[(size_t) dropLane] == d) return;
        g.setColour (Theme::textFaint);
        g.setFont (Theme::ui (12.0f));
        g.drawText ("DECK " + juce::String (d + 1) + "  -  drop a track or press LOAD on the DDJ-1000", r, juce::Justification::centred);
        return;
    }

    const int w = r.getWidth(), h = r.getHeight();
    if (laneImage.getWidth() != w || laneImage.getHeight() != h)
        laneImage = juce::Image (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());   // rewritten every frame: keep it in RAM
    const double pos = shown[(size_t) d];
    const double rate = juce::jmax (0.05, deck.rate.load());
    const double span = windowSec * rate;                    // track seconds across the lane
    const double secPerPx = span / w;
    const double colsPerSec = t->sampleRate / Track::waveHop;
    const int nCols = (int) t->wLow.size();
    const float mid = h * 0.5f;

    {
        juce::Image::BitmapData bd (laneImage, juce::Image::BitmapData::writeOnly);
        const auto bgPx = argb (juce::Colour (0xff050506)), lowPx = argb (Theme::waveLow), midPx = argb (Theme::waveMid), hiPx = argb (Theme::waveHigh);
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
        const double beat = 60.0 / t->bpmAt (pos);
        const double tStart = pos - span * 0.5, tEnd = pos + span * 0.5;
        long k0 = (long) std::floor (t->beatAt (tStart)), k1 = (long) std::ceil (t->beatAt (tEnd));
        if (secPerPx * 4 < beat)
            for (long k = k0; k <= k1; ++k)
            {
                const float x = xFor (t->timeAtBeat ((double) k));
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

    // phrase band along the bottom of the lane, with labels at each section start
    for (const auto& ph : t->phrases)
    {
        const float x0 = juce::jmax ((float) r.getX(), xFor (ph.start)), x1 = juce::jmin ((float) r.getRight(), xFor (ph.end));
        if (x1 <= x0) continue;
        g.setColour (Theme::phrase (ph.kind).withAlpha (0.9f));
        g.fillRect (x0, (float) r.getBottom() - 6.0f, x1 - x0, 4.0f);
        const float lx = xFor (ph.start);
        if (lx >= r.getX() && lx < r.getRight() - 40)
        {
            g.setFont (Theme::ui (9.0f, true));
            g.drawText (Phrase::name (ph.kind), juce::Rectangle<float> (lx + 3, (float) r.getBottom() - 19.0f, 60.0f, 12.0f), juce::Justification::centredLeft);
        }
    }

    // phrase / beat counter (top left)
    if (t->bpm > 0)
    {
        const double beats = t->beatAt (pos);
        const long b = (long) std::floor (beats);
        const long bar = b >= 0 ? b / 4 + 1 : 0;
        const int inBar = b >= 0 ? (int) (b % 4) + 1 : 0;
        g.setFont (Theme::mono (11.0f, true));
        g.setColour (Theme::text.withAlpha (0.85f));
        juce::String next;
        int barsTo = 8 - (int) (((b >= 0 ? b : 0) % 32) / 4);
        for (const auto& ph : t->phrases)
            if (ph.start > pos + 0.05) { barsTo = (int) std::ceil ((t->beatAt (ph.start) - beats) / 4.0 - 0.01); next = Phrase::name (ph.kind); break; }
        g.drawText (juce::String (bar) + "." + juce::String (inBar) + "   " + juce::String (barsTo) + (next.isNotEmpty() ? " BARS TO " + next : " BARS TO PHRASE"),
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
      play ("PLAY", Theme::green), cue ("CUE", Theme::orange), syncKey ("BEAT SYNC", Theme::accent), keylockKey ("MT", Theme::accent),
      quantKey ("Q", Theme::accent), slipKey ("SLIP", Theme::accent), vinylKey ("VINYL", Theme::accent),
      loopIn ("IN", Theme::green), loopOut ("OUT", Theme::green), loopHalf ("<", Theme::accent), loop4 ("4", Theme::green),
      loopDouble (">", Theme::accent), loopExit ("MASTER", Theme::orange), jumpBack ("KEY SYNC", Theme::accent), jumpFwd ("<<", Theme::accent),
      rangeKey ("10%", Theme::accent), tempoFader (true, Theme::text)
{
    using C = Deck::Cmd;
    play.style = cue.style = ui::Key::Style::round;
    play.isOn = [this] { return deck.playing.load(); };
    play.onDown = [this] { deck.post (C::playToggle); };
    cue.isOn = [this] { return ! deck.playing.load() && std::abs (deck.posSec.load() - deck.cueSec.load()) < 0.01 && deck.track() != nullptr; };
    cue.onDown = [this] { deck.post (C::cueDown); };
    cue.onUp = [this] { deck.post (C::cueUp); };
    cue.fontH = 10.0f;

    syncKey.isOn = [this] { return deck.sync.load(); };
    syncKey.onDown = [this] { engine.toggleSync (index); };
    loopExit.isOn = [this] { return engine.syncMasterDeck.load() == index && deck.track() != nullptr; };     // MASTER
    loopExit.onDown = [this] { engine.setSyncMaster (deck.syncMaster.load() ? -1 : index); };
    jumpBack.isOn = [this] { return deck.keyShift.load() != 0; };                                            // KEY SYNC
    jumpBack.onDown = [this] { if (deck.keyShift.load() != 0) deck.keyShift.store (0); else engine.keySync (index); };
    keylockKey.isOn = [this] { return deck.keylock.load(); };
    keylockKey.onDown = [this] { deck.keylock.store (! deck.keylock.load()); };
    quantKey.isOn = [this] { return deck.quantize.load(); };
    quantKey.onDown = [this] { const bool q = ! deck.quantize.load(); for (auto& d : engine.decks) d->quantize.store (q); };
    slipKey.isOn = [this] { return deck.slip.load(); };
    slipKey.onDown = [this] { deck.slip.store (! deck.slip.load()); };
    vinylKey.isOn = [this] { return deck.vinyl.load(); };
    vinylKey.onDown = [this] { deck.vinyl.store (! deck.vinyl.load()); };

    // auto loop: < size > ; the size key starts / exits the loop
    loop4.isOn = [this] { return deck.looping.load(); };
    loop4.onDown = [this] { deck.post (C::autoLoop, 0, loopBeats); };
    loop4.fontH = 15.0f;
    loopHalf.onDown = [this] { if (deck.looping.load()) deck.post (C::loopHalve); loopBeats = juce::jmax (1.0 / 32, loopBeats * 0.5); };
    loopDouble.onDown = [this] { if (deck.looping.load()) deck.post (C::loopDouble); loopBeats = juce::jmin (64.0, loopBeats * 2.0); };
    loopIn.onDown = [this] { deck.post (C::loopIn); };
    loopOut.onDown = [this] { deck.post (C::loopOut); };
    jumpFwd.onDown = [this] { deck.post (C::beatJump, 0, -4); };
    rangeKey.onDown = [this] { deck.tempoRange.store ((deck.tempoRange.load() + 1) % 4); };
    tempoFader.get = [this] { return 0.5f - deck.tempo.load() * 0.5f; };     // top = minus, like the DDJ-1000
    tempoFader.set = [this] (float v) { deck.tempo.store ((0.5f - v) * 2.0f); };

    for (auto* k : { &play, &cue, &syncKey, &keylockKey, &quantKey, &slipKey, &vinylKey, &loopIn, &loopOut, &loopHalf, &loop4, &loopDouble,
                     &loopExit, &jumpBack, &rangeKey })
    {
        if (k->fontH == 11.0f) k->fontH = 9.5f;
        addAndMakeVisible (*k);
    }
    addChildComponent (jumpFwd);
    gridKey.fontH = 9.0f;
    gridKey.onDown = [this] { deck.post (C::gridDownbeat); gridFlash = juce::Time::getMillisecondCounter(); };
    gridKey.isOn = [this] { return juce::Time::getMillisecondCounter() - gridFlash < 400; };
    addAndMakeVisible (gridKey);
    addAndMakeVisible (tempoFader);

    for (int p = 0; p < 8; ++p)
    {
        auto* pad = pads.add (new ui::Key ({}, col));
        pad->fontH = 11.0f;
        pad->style = ui::Key::Style::list;
        pad->onDown = [this, p] { Ddj1000::padAction (engine, index, ctl.padMode[(size_t) index].load(), p, ctl.padPage[(size_t) index].load(),
                                                      juce::ModifierKeys::currentModifiers.isShiftDown(), true); };
        pad->onRightClick = [this, p] (const juce::MouseEvent&)   // right-click a hot cue pad: delete that cue
        {
            if (ctl.padMode[(size_t) index].load() == 0) deck.post (Deck::Cmd::hotDelete, p + 8 * ctl.padPage[(size_t) index].load());
        };
        pad->onUp = [this, p] { Ddj1000::padAction (engine, index, ctl.padMode[(size_t) index].load(), p, ctl.padPage[(size_t) index].load(), false, false); };
        addAndMakeVisible (*pad);
    }
}

void DeckView::setCompact (bool c)
{
    compact = c;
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
        pad->isBright = [c] { return c.getAlpha() > 0.9f; };
        pad->text = Ddj1000::padLabel (mode, p, page);
    }
    static const char* ranges[] { "6%", "10%", "16%", "WIDE" };
    rangeKey.text = ranges[deck.tempoRange.load()];
    loop4.text = loopBeats >= 1 ? juce::String ((int) loopBeats) : "1/" + juce::String ((int) std::lround (1.0 / loopBeats));
    repaint();
}

void DeckView::resized()
{
    const bool mirror = (index % 2) == 1;
    auto r = getLocalBounds().reduced (6, 4);
    headerArea = r.removeFromTop (compact ? 28 : 34);

    // header right side: KEY SYNC | BEAT SYNC / MASTER
    {
        auto h = headerArea;
        auto keys = h.removeFromRight (compact ? 118 : 136).reduced (0, compact ? 3 : 4);
        gridKey.setBounds (h.removeFromRight (compact ? 46 : 54).reduced (2, compact ? 3 : 4));
        const int kw = keys.getWidth() / 2;
        jumpBack.setBounds (keys.removeFromLeft (kw).reduced (2, 0));
        auto bs = keys.reduced (2, 0);
        syncKey.setBounds (bs.removeFromTop (bs.getHeight() / 2).withTrimmedBottom (1));
        loopExit.setBounds (bs.withTrimmedTop (1));
    }
    r.removeFromTop (3);
    overviewArea = r.removeFromTop (compact ? 30 : 48);
    r.removeFromTop (compact ? 4 : 6);
    infoArea = {};

    // body: [pad / FX list] [loop + CUE/PLAY] [jog] [SLIP Q MT] [tempo]  (mirrored on the right decks)
    auto body = r;
    auto take = [&body, mirror] (int w) { return mirror ? body.removeFromRight (w) : body.removeFromLeft (w); };
    auto takeFar = [&body, mirror] (int w) { return mirror ? body.removeFromLeft (w) : body.removeFromRight (w); };

    // tempo fader at the outer edge
    auto tempo = takeFar (compact ? 30 : 34);
    rangeKey.setBounds (tempo.removeFromBottom (18));
    tempo.removeFromBottom (3);
    tempoFader.vertical = true;
    tempoFader.setBounds (tempo);
    takeFar (6);

    const int bodyH = body.getHeight();
    const int jogSize = juce::jmin (bodyH, compact ? 130 : 220, body.getWidth() / 3);
    const int smallW = compact ? 40 : 46;
    const int loopW = compact ? 58 : 70;

    // pad / FX list gets what is left
    const int padW = juce::jmax (0, body.getWidth() - jogSize - smallW - loopW - 24);
    padListArea = take (padW);
    take (8);
    auto loopCol = take (loopW);
    take (8);
    jogArea = take (jogSize).withSizeKeepingCentre (jogSize, jogSize);
    take (8);
    auto small = take (smallW);

    // loop column: < 4 >, then CUE and PLAY circles
    {
        auto lc = loopCol;
        auto row = lc.removeFromTop (compact ? 24 : 30);
        loopHalf.setBounds (row.removeFromLeft (16));
        loopDouble.setBounds (row.removeFromRight (16));
        loop4.setBounds (row.reduced (2, 0));
        lc.removeFromTop (compact ? 2 : 4);
        const int d = juce::jmin (lc.getWidth(), (lc.getHeight() - 4) / 2);
        cue.setBounds (lc.removeFromTop (d).withSizeKeepingCentre (d, d));
        lc.removeFromTop (4);
        play.setBounds (lc.removeFromTop (d).withSizeKeepingCentre (d, d));
    }
    // small square keys
    {
        auto sc = small;
        const int kh = juce::jmin (compact ? 20 : 24, (sc.getHeight() - 12) / (compact ? 4 : 6));
        for (auto* k : { &slipKey, &quantKey, &keylockKey, &vinylKey })
        {
            k->setBounds (sc.removeFromTop (kh));
            sc.removeFromTop (4);
        }
        loopIn.setVisible (! compact);
        loopOut.setVisible (! compact);
        if (! compact)
        {
            loopIn.setBounds (sc.removeFromTop (kh)); sc.removeFromTop (4);
            loopOut.setBounds (sc.removeFromTop (kh));
        }
    }

    // pad list: title row + 2 columns x 4
    const bool padRoom = padListArea.getWidth() >= 120 && padListArea.getHeight() >= 60;
    for (auto* p : pads) p->setVisible (padRoom);
    padLabelArea = {};
    if (padRoom)
    {
        auto pl = padListArea.reduced (4);
        padLabelArea = pl.removeFromBottom (compact ? 16 : 20);
        const int cw = pl.getWidth() / 2, rh = juce::jmin (compact ? 20 : 30, pl.getHeight() / 4);
        for (int p = 0; p < 8; ++p)
        {
            // DDJ pad layout: 1-4 top row, 5-8 bottom row -> left column 1-4, right column 5-8 here
            const int colIdx = p / 4, rowIdx = p % 4;
            pads[p]->setBounds (pl.getX() + colIdx * cw, pl.getY() + rowIdx * rh, cw - 4, rh);
        }
    }
}

void DeckView::layoutPads (juce::Rectangle<int>) {}

void DeckView::drawJog (juce::Graphics& g, juce::Rectangle<int> area)
{
    auto r = area.toFloat().reduced (2.0f);
    const auto c = r.getCentre();
    const float rad = r.getWidth() * 0.5f;
    auto t = deck.track();

    g.setColour (juce::Colour (0xff0d0d0e));
    g.fillEllipse (r);
    g.setColour (juce::Colour (0xff3a3a40));
    g.drawEllipse (r.reduced (1.0f), 2.0f);
    const float ringW = juce::jmax (3.0f, rad * 0.06f);
    auto ringR = r.reduced (ringW + 3.0f);
    juce::Path bgRing; bgRing.addCentredArc (c.x, c.y, ringR.getWidth() / 2, ringR.getHeight() / 2, 0, 0, juce::MathConstants<float>::twoPi, true);
    g.setColour (juce::Colour (0xff222226));
    g.strokePath (bgRing, juce::PathStrokeType (ringW));

    if (t != nullptr)
    {
        const double pos = deck.posSec.load(), len = juce::jmax (0.001, t->lengthSeconds());
        // rotating position arc (one turn = 1.8 s at 33 1/3), like a platter
        const float ang = (float) std::fmod (pos * (100.0 / 3.0 / 60.0), 1.0) * juce::MathConstants<float>::twoPi;
        juce::Path arc; arc.addCentredArc (c.x, c.y, ringR.getWidth() / 2, ringR.getHeight() / 2, 0, ang - 0.35f, ang + 0.35f, true);
        const bool warn = len - pos < 30.0 && deck.playing.load() && (juce::Time::getMillisecondCounter() / 400) % 2 == 0;
        g.setColour (warn ? Theme::red : Theme::accent);
        g.strokePath (arc, juce::PathStrokeType (ringW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        // cue marker
        const float ca = (float) std::fmod (deck.cueSec.load() * (100.0 / 3.0 / 60.0), 1.0) * juce::MathConstants<float>::twoPi;
        const float cr = ringR.getWidth() / 2;
        g.setColour (Theme::orange);
        g.fillEllipse (c.x + cr * std::sin (ca) - 3.0f, c.y - cr * std::cos (ca) - 3.0f, 6.0f, 6.0f);
    }

    if (t == nullptr)   // empty deck: the logo on the platter
    {
        paint::vegaLogo (g, ringR.reduced (ringW + rad * 0.12f), 0.9f);
        return;
    }

    // centre: BPM + tempo
    const double bpm = deck.effBpm.load();
    g.setColour (Theme::text);
    g.setFont (Theme::mono (compact ? 13.0f : 19.0f, true));
    g.drawText (bpm > 0 ? juce::String (bpm, 2) : "--.--", r.withSizeKeepingCentre (r.getWidth(), 22.0f).translated (0, -6.0f), juce::Justification::centred);
    const double pct = (deck.rate.load() - 1.0) * 100.0;
    g.setFont (Theme::mono (compact ? 9.0f : 10.5f));
    g.setColour (std::abs (pct) < 0.005 ? Theme::textDim : Theme::red);
    g.drawText ((pct >= 0 ? "+" : "") + juce::String (pct, 1) + "%  " + rangeKey.text, r.withSizeKeepingCentre (r.getWidth(), 14.0f).translated (0, compact ? 9.0f : 13.0f), juce::Justification::centred);
    if (deck.loopAdjustMode.load() != 0)
    {
        g.setColour (Theme::green);
        g.setFont (Theme::ui (9.0f, true));
        g.drawText (deck.loopAdjustMode.load() == 1 ? "LOOP IN ADJ" : "LOOP OUT ADJ", r.withSizeKeepingCentre (r.getWidth(), 14.0f).translated (0, rad * 0.45f), juce::Justification::centred);
    }
}

void DeckView::drawOverview (juce::Graphics& g, juce::Rectangle<int> r)
{
    g.setColour (juce::Colour (0xff050506));
    g.fillRect (r);
    auto t = deck.track();
    if (t == nullptr || t->wLow.empty()) return;
    auto phraseBar = r.removeFromBottom (compact ? 6 : 11);
    auto wave = r.withTrimmedTop (8);      // top strip: hot cue markers
    if (overviewFor != deck.loadCounter.load() || overviewWidth != wave.getWidth() || ! overviewImage.isValid() || overviewImage.getHeight() != wave.getHeight())
    {
        overviewFor = deck.loadCounter.load();
        overviewWidth = wave.getWidth();
        overviewImage = juce::Image (juce::Image::ARGB, wave.getWidth(), wave.getHeight(), true);
        juce::Graphics ig (overviewImage);
        const int n = (int) t->wLow.size();
        const float h = (float) wave.getHeight();
        for (int x = 0; x < wave.getWidth(); ++x)
        {
            const int c0 = (int) ((juce::int64) x * n / wave.getWidth()), c1 = juce::jmax (c0 + 1, (int) ((juce::int64) (x + 1) * n / wave.getWidth()));
            int lo = 0, mi = 0, hi = 0;
            for (int c = c0; c < c1 && c < n; ++c)
            {
                lo = juce::jmax (lo, (int) t->wLow[(size_t) c]); mi = juce::jmax (mi, (int) t->wMid[(size_t) c]); hi = juce::jmax (hi, (int) t->wHigh[(size_t) c]);
            }
            // bottom-anchored overview (blue body, white peaks)
            const float a = juce::jmax (lo, mi) / 255.0f * h;
            ig.setColour (Theme::waveLow);  ig.fillRect ((float) x, h - a, 1.0f, a);
            ig.setColour (Theme::waveHigh.withAlpha (0.85f)); ig.fillRect ((float) x, h - hi / 255.0f * h * 0.6f, 1.0f, hi / 255.0f * h * 0.6f);
        }
    }
    g.drawImageAt (overviewImage, wave.getX(), wave.getY());
    const double len = juce::jmax (0.001, t->lengthSeconds());
    auto xFor = [&] (double s) { return (float) (r.getX() + s / len * r.getWidth()); };
    const float px = xFor (deck.posSec.load());
    g.setColour (juce::Colours::black.withAlpha (0.55f));
    g.fillRect (juce::Rectangle<float> ((float) wave.getX(), (float) wave.getY(), px - wave.getX(), (float) wave.getHeight()));
    if (deck.loopInSec.load() >= 0 && deck.loopOutSec.load() > deck.loopInSec.load())
    {
        g.setColour (Theme::orange.withAlpha (0.4f));
        g.fillRect (juce::Rectangle<float> (xFor (deck.loopInSec.load()), (float) wave.getY(), juce::jmax (2.0f, xFor (deck.loopOutSec.load()) - xFor (deck.loopInSec.load())), (float) wave.getHeight()));
    }
    // hot cue tags in the top strip
    for (int i = 0; i < Deck::numHotCues; ++i)
        if (deck.hotSec[(size_t) i].load() >= 0)
        {
            const float x = xFor (deck.hotSec[(size_t) i].load());
            g.setColour (Theme::hotCue (i));
            g.fillRect (x, (float) r.getY(), 9.0f, 8.0f);
            g.fillRect (x, (float) r.getY(), 1.0f, (float) r.getHeight());
        }
    for (auto m : deck.getMemoryCues())
    {
        g.setColour (Theme::red);
        const float x = xFor (m);
        juce::Path p; p.addTriangle (x - 4, (float) r.getY(), x + 4, (float) r.getY(), x, (float) r.getY() + 6);
        g.fillPath (p);
    }
    // phrase bar
    for (const auto& ph : t->phrases)
    {
        const float x0 = xFor (ph.start), x1 = xFor (ph.end);
        auto seg = juce::Rectangle<float> (x0, (float) phraseBar.getY() + 1, juce::jmax (1.0f, x1 - x0 - 1.0f), (float) phraseBar.getHeight() - 1);
        g.setColour (Theme::phrase (ph.kind));
        g.fillRect (seg);
        if (! compact && seg.getWidth() > 34)
        {
            g.setColour (juce::Colours::white);
            g.setFont (Theme::ui (8.0f, true));
            g.drawText (Phrase::name (ph.kind), seg.reduced (2, 0), juce::Justification::centredLeft, true);
        }
    }
    g.setColour (Theme::red);
    g.fillRect (px - 1.0f, (float) r.getY(), 2.0f, (float) r.getHeight() + (float) phraseBar.getHeight());
}

void DeckView::paint (juce::Graphics& g)
{
    g.setColour (Theme::panel);
    g.fillRect (getLocalBounds());
    g.setColour (Theme::line);
    g.drawRect (getLocalBounds());
    auto t = deck.track();

    auto h = headerArea.withTrimmedRight (compact ? 170 : 196);
    // deck number
    auto num = h.removeFromLeft (compact ? 18 : 22);
    g.setColour (col);
    g.setFont (Theme::ui (compact ? 13.0f : 15.0f, true));
    g.drawText (juce::String (index + 1), num, juce::Justification::centredLeft);
    if (t != nullptr && artFor)
    {
        auto artBox = h.removeFromLeft (h.getHeight()).reduced (1).toFloat();
        auto img = artFor (t->file, 96);
        if (img.isValid()) g.drawImage (img, artBox);
        else paint::vegaLogo (g, artBox);
        h.removeFromLeft (8);
    }

    // time (remaining big, elapsed small) on the right of the header
    if (t != nullptr)
    {
        const double pos = deck.posSec.load(), len = t->lengthSeconds();
        auto tm = h.removeFromRight (compact ? 92 : 130);
        g.setColour (len - pos < 30.0 && deck.playing.load() ? Theme::red : Theme::text);
        g.setFont (Theme::mono (compact ? 13.0f : 16.0f, true));
        g.drawText ("-" + timeString (len - pos), tm.removeFromLeft (tm.getWidth() * 62 / 100), juce::Justification::centredRight);
        g.setColour (Theme::textDim);
        g.setFont (Theme::mono (compact ? 9.5f : 11.0f));
        g.drawText (timeString (pos), tm, juce::Justification::centredRight);

        // BPM (original) + key
        auto bk = h.removeFromRight (compact ? 90 : 116);
        const int key = deck.effectiveKey();
        g.setFont (Theme::mono (compact ? 10.5f : 12.0f));
        g.setColour (Theme::text);
        g.drawText ((t->usesMap() ? "~" : "") + juce::String (t->usesMap() ? t->bpmSmooth (pos) : t->bpm, 2), bk.removeFromLeft (bk.getWidth() * 55 / 100), juce::Justification::centredRight);
        g.setColour (keyColour (key));
        g.setFont (Theme::ui (compact ? 11.0f : 12.5f, true));
        g.drawText (analysis::keyName (key) + (deck.keyShift.load() != 0 ? "*" : ""), bk.withTrimmedLeft (6), juce::Justification::centredLeft);
    }

    // title / artist
    if (loading.load())
    {
        g.setColour (Theme::accent);
        g.setFont (Theme::ui (12.0f, true));
        g.drawText ("Loading + analysing...", h, juce::Justification::centredLeft);
    }
    else if (t != nullptr)
    {
        g.setColour (Theme::text);
        g.setFont (Theme::ui (compact ? 12.0f : 13.5f, true));
        g.drawText (t->title, h.removeFromTop (h.getHeight() / 2 + 1), juce::Justification::bottomLeft, true);
        g.setColour (Theme::textDim);
        g.setFont (Theme::ui (compact ? 10.0f : 11.0f));
        g.drawText (t->artist, h, juce::Justification::topLeft, true);
    }
    else
    {
        g.setColour (Theme::textFaint);
        g.setFont (Theme::ui (12.0f));
        g.drawText ("Load a track", h, juce::Justification::centredLeft);
    }

    drawOverview (g, overviewArea);
    if (stemText)
    {
        const auto st = stemText (index);
        if (st.isNotEmpty())
        {
            auto tag = overviewArea.withTrimmedTop (9).removeFromTop (14).removeFromRight (110).reduced (2, 0);
            g.setColour (juce::Colours::black.withAlpha (0.7f));
            g.fillRect (tag);
            g.setColour (st == "STEMS" ? Theme::green : (st.contains ("FAILED") ? Theme::red : Theme::yellow));
            g.setFont (Theme::ui (9.5f, true));
            g.drawText (st, tag, juce::Justification::centred);
        }
    }
    if (notice.isNotEmpty())
    {
        g.setColour (Theme::red);
        g.setFont (Theme::ui (11.0f, true));
        g.drawText (notice, overviewArea, juce::Justification::centred);
    }

    // pad / FX list panel
    if (! padListArea.isEmpty())
    {
        g.setColour (Theme::panel2);
        g.fillRect (padListArea);
        g.setColour (Theme::line);
        g.drawRect (padListArea);
        if (! padLabelArea.isEmpty())
        {
            static const char* modeNames[] { "HOT CUE", "PAD FX 1", "BEAT JUMP", "SAMPLER", "KEYBOARD", "PAD FX 2", "BEAT LOOP", "KEY SHIFT" };
            const int mode = ctl.padMode[(size_t) index].load();
            g.setColour (Theme::textDim);
            g.setFont (Theme::ui (9.5f, true));
            g.drawText (juce::String (modeNames[mode]) + "  v", padLabelArea, juce::Justification::centredLeft);
            auto pg = padLabelArea.withLeft (padLabelArea.getRight() - 40);
            const int page = ctl.padPage[(size_t) index].load();
            for (int k = 0; k < 2; ++k)
            {
                auto b = pg.removeFromLeft (20).reduced (2, 2).toFloat();
                g.setColour (k == page ? Theme::accent : juce::Colour (0xff2a2a2e));
                g.fillRoundedRectangle (b, 2.0f);
                g.setColour (juce::Colours::white);
                g.setFont (Theme::ui (9.0f, true));
                g.drawText (juce::String (k + 1), b, juce::Justification::centred);
            }
        }
    }

    drawJog (g, jogArea);
}

void DeckView::showPrepMenu()
{
    auto t = deck.track();
    if (t == nullptr) return;
    juce::PopupMenu m;
    m.addSectionHeader ("TRACK PREP");
    m.addItem (1, "Auto hot cues on phrase starts (A-H)", ! t->phrases.empty());
    m.addItem (2, "Clear all hot cues");
    m.addItem (3, "Clear all memory cues", deck.memoryCount.load() > 0);
    m.addSeparator();
    m.addSectionHeader ("BEAT GRID");
    m.addItem (10, "Halve BPM  (" + juce::String (t->bpm * 0.5, 2) + ")", ! t->usesMap());
    m.addItem (11, "Double BPM  (" + juce::String (t->bpm * 2.0, 2) + ")", ! t->usesMap());
    m.addItem (14, "BPM -0.01");
    m.addItem (15, "BPM +0.01");
    m.addItem (12, "Move grid 10 ms earlier");
    m.addItem (13, "Move grid 10 ms later");
    m.addItem (16, "SET 1.1 here (playhead = bar 1, beat 1)");
    m.addItem (20, "Fluid grid (follows a live drummer)", ! t->beatMap.empty(), t->usesMap());
    m.showMenuAsync ({}, [this, t] (int r)
    {
        using C = Deck::Cmd;
        switch (r)
        {
            case 1:
            {
                // one cue per phrase change, in order: INTRO, the first UP, the first CHORUS ... up to 8
                std::vector<double> at;
                at.push_back (juce::jmax (0.0, t->timeAtBeat (std::ceil (t->beatAt (0.0) / 4.0 - 1.0e-6) * 4.0)));
                int lastKind = -1;
                for (auto& ph : t->phrases)
                {
                    if (ph.kind != lastKind && ph.start > at.back() + 1.0) at.push_back (ph.start);
                    lastKind = ph.kind;
                    if (at.size() >= 8) break;
                }
                for (int i = 0; i < 8; ++i) deck.post (C::hotSet, i, i < (int) at.size() ? at[(size_t) i] : -1.0);
                break;
            }
            case 2: for (int i = 0; i < Deck::numHotCues; ++i) deck.post (C::hotSet, i, -1.0); break;
            case 3: deck.post (C::memoryClear); break;
            case 10: deck.post (C::gridScale, 0, 0.5); break;
            case 11: deck.post (C::gridScale, 0, 2.0); break;
            case 12: deck.post (C::gridSlide, 0, -10.0); break;
            case 13: deck.post (C::gridSlide, 0, 10.0); break;
            case 14: deck.post (C::gridBpm, 0, -1.0); break;
            case 15: deck.post (C::gridBpm, 0, 1.0); break;
            case 16: deck.post (C::gridDownbeat); break;
            case 20: t->fluid.store (! t->fluid.load()); deck.gridCounter.fetch_add (1); break;
            default: break;
        }
        repaint();
    });
}

void DeckView::mouseDown (const juce::MouseEvent& e)
{
    if (headerArea.contains (e.getPosition()) && (e.mods.isPopupMenu() || e.x < headerArea.getX() + headerArea.getWidth() / 3))
    {
        showPrepMenu();
        return;
    }
    if (padLabelArea.contains (e.getPosition()))
    {
        if (e.x > padLabelArea.getRight() - 40)
        {
            ctl.padPage[(size_t) index].store (e.x > padLabelArea.getRight() - 20 ? 1 : 0);
            return;
        }
        juce::PopupMenu m;
        static const char* names[] { "HOT CUE", "PAD FX 1", "BEAT JUMP", "SAMPLER", "KEYBOARD", "PAD FX 2", "BEAT LOOP", "KEY SHIFT" };
        for (int i = 0; i < 8; ++i) m.addItem (i + 1, names[i], true, ctl.padMode[(size_t) index].load() == i);
        m.showMenuAsync ({}, [this] (int r) { if (r >= 1 && r <= 8) { ctl.padMode[(size_t) index].store (r - 1); ctl.padPage[(size_t) index].store (0); } });
        return;
    }
    if (overviewArea.contains (e.getPosition()))
        if (auto t = deck.track())
            deck.post (Deck::Cmd::seekSeconds, 0, (e.x - overviewArea.getX()) / (double) overviewArea.getWidth() * t->lengthSeconds());
}

void DeckView::paintOverChildren (juce::Graphics& g)
{
    if (! dropHover) return;
    g.setColour (Theme::accent.withAlpha (0.12f));
    g.fillRect (getLocalBounds());
    g.setColour (Theme::accent);
    g.drawRect (getLocalBounds(), 2);
    g.setFont (Theme::ui (16.0f, true));
    g.drawText ("LOAD TO DECK " + juce::String (index + 1), getLocalBounds(), juce::Justification::centred);
}

void DeckView::filesDropped (const juce::StringArray& files, int, int)
{
    dropHover = false; repaint();
    if (files.size() > 0 && onLoadFile) onLoadFile (index, juce::File (files[0]));
}

void DeckView::itemDropped (const SourceDetails& s)
{
    dropHover = false; repaint();
    const juce::File f (s.description.toString().upToFirstOccurrenceOf ("\n", false, false));
    if (f.existsAsFile() && onLoadFile) onLoadFile (index, f);
}
