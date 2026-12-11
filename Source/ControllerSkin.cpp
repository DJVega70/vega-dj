#include "ControllerSkin.h"

// =====================================================================  layout helpers
namespace
{
    juce::Rectangle<float> at (float cx, float cy, float w, float h) { return { cx - w * 0.5f, cy - h * 0.5f, w, h }; }
    juce::Rectangle<float> circ (float cx, float cy, float r) { return { cx - r, cy - r, r * 2, r * 2 }; }

    const juce::Colour cDrums { 0xff2f6bff }, cVocal { 0xff19d3a2 }, cInst { 0xffff3b4a };
    const juce::Colour cOrange { 0xffff8a1f }, cGreen { 0xff27e36a }, cBlue { 0xff2f8cff }, cPrint { 0xffe2e2e8 }, cPrintDim { 0xffa2a2ac };

    const juce::Colour cPurple { 0xff9b6bff };

    // Layout follows the DDJ-1000 top panel: positions are taken from a photo of one deck (px, py in photo pixels)
    // and scaled by K into the 1600 x 760 design space. Both decks share one layout, like the hardware.
    constexpr float K = 0.7f;
    constexpr float mixX = 550, mixW = 500;               // mixer panel in design space
    constexpr float deckOx[] { 0, 1050 };
    inline float DX (int side, float px) { return deckOx[side] + 10 + (px - 65) * K; }
    inline float DY (float py) { return 6 + (py - 75) * K; }
    inline float MX (float px) { return mixX + 10 + (px - 820) * K; }

    // channel strips left to right: 3 1 2 4
    constexpr int stripChannel[] { 2, 0, 1, 3 };
    constexpr float stripPx[] { 983, 1093, 1203, 1313 };
    constexpr float micPx = 872, mstPx = 1446;
    constexpr float jogR = 328 * K, jogLedR = 258 * K, jogDispR = 86;   // outer ring, silver platter edge, screen
    constexpr float dispK = jogDispR / 100.0f;                          // the screen is laid out at radius 100

    juce::Point<float> jogCentre (int side) { return { DX (side, 442), DY (508) }; }
    juce::Rectangle<float> deckPlate (int side) { return { deckOx[side] + 4, 3, mixX - 7, 754 }; }
    juce::Rectangle<float> meterRect (int k)   // 0-3 channel strips, 4/5 master L/R, 6 mic
    {
        const float y0 = DY (205), h = DY (522) - DY (205);
        if (k < 4) return { MX (stripPx[k] - 45) - 2.5f, y0, 5, h };
        if (k < 6) return { MX (k == 4 ? 1386 : 1400) - 3, y0, 6, h };
        return { MX (835) - 2, y0, 4, h };
    }
    juce::Rectangle<float> beatFxRect() { return { MX (mstPx) - 38, DY (590) - 22, 76, 44 }; }

    void txt (juce::Graphics& g, float x, float y, float w, float h, const juce::String& t, float size, juce::Colour c,
              juce::Justification j = juce::Justification::centred, bool bold = true)
    {
        g.setColour (c);
        g.setFont (Theme::ui (juce::jmax (size, 6.5f), bold));   // small print stays readable when the skin is scaled down
        if (t.containsChar ('\n')) g.drawFittedText (t, juce::Rectangle<float> (x, y, w, h).toNearestInt(), j, 2, 1.0f);
        else g.drawText (t, juce::Rectangle<float> (x, y, w, h), j, false);
    }
    void txtC (juce::Graphics& g, float cx, float cy, const juce::String& t, float size, juce::Colour c, bool bold = true)
    {
        txt (g, cx - 80, cy - size, 160, size * 2, t, size, c, juce::Justification::centred, bold);
    }

    void arcText (juce::Graphics& g, juce::Point<float> c, float radius, float startAngle, const juce::String& t, float size, juce::Colour col)
    {
        const auto f = Theme::ui (size, true);
        g.setFont (f);
        g.setColour (col);
        float a = startAngle;
        for (auto ch : t)
        {
            const auto s = juce::String::charToString (ch);
            const float w = juce::GlyphArrangement::getStringWidth (f, s);
            const float mid = a + w * 0.5f / radius;
            const auto p = c.getPointOnCircumference (radius, mid);
            g.saveState();
            g.addTransform (juce::AffineTransform::rotation (mid, p.x, p.y));
            g.drawText (s, juce::Rectangle<float> (p.x - w, p.y - size, w * 2, size * 2), juce::Justification::centred, false);
            g.restoreState();
            a += (w + size * 0.08f) / radius;
        }
    }

    void castShadow (juce::Graphics&, juce::Rectangle<float>, bool ellipse, float corner, float depth);
    void recess (juce::Graphics&, juce::Rectangle<float>, float corner);

    juce::String mmss (double s)
    {
        s = juce::jmax (0.0, s);
        const int m = (int) (s / 60.0), sec = (int) std::fmod (s, 60.0), tenth = (int) (std::fmod (s, 1.0) * 10.0);
        return juce::String (m).paddedLeft ('0', 2) + ":" + juce::String (sec).paddedLeft ('0', 2) + "." + juce::String (tenth);
    }

    const char* shortFxName (int t)
    {
        static const char* n[] { "LOW CUT ECHO", "ECHO", "MT DELAY", "SPIRAL", "REVERB", "TRANS", "ENIGMA JET", "FLANGER", "PHASER",
                                 "PITCH", "SLIP ROLL", "ROLL", "MOBIUS SAW", "MOBIUS TRI" };
        return n[juce::jlimit (0, 13, t)];
    }
    constexpr int chPositions[] { 0, 1, 2, 3, 5, 6, 4 };   // CH SELECT knob: 1 2 3 4 MIC SP MST
}

// =====================================================================  construction
ControllerSkin::ControllerSkin (Engine& e, Ddj1000& c) : engine (e), ctl (c)
{
    for (auto& ch : isoLevel) ch = { 0.5f, 0.5f, 0.5f };
    for (int i = 0; i < 4; ++i) inputSel[(size_t) i] = engine.channels[(size_t) i].usbSource.load() ? 0 : 1;
    setOpaque (true);
    setWantsKeyboardFocus (false);
    build();
    sigs.assign (ctls.size(), 0);
}

ControllerSkin::~ControllerSkin()
{
    for (auto& d : engine.decks) for (auto& l : d->stemLevel) l.store (1.0f);
}

ControllerSkin::Ctl& ControllerSkin::add (Kind k, juce::Rectangle<float> r, juce::String label, juce::Colour col, int side)
{
    Ctl c;
    c.kind = k; c.r = r; c.label = std::move (label); c.col = col; c.side = side;
    ctls.push_back (std::move (c));
    return ctls.back();
}

void ControllerSkin::toast (const juce::String& t)
{
    toastText = t;
    toastUntil = juce::Time::getMillisecondCounter() + 2600;
}

void ControllerSkin::build()
{
    ctls.reserve (220);
    buildDeck (0);
    buildDeck (1);
    buildMixer();
}

void ControllerSkin::buildDeck (int side)
{
    using C = Deck::Cmd;
    auto D = [this, side]() -> Deck& { return deck (side); };
    auto P = [side] (float px, float py) { return juce::Point<float> (DX (side, px), DY (py)); };
    auto R = [&] (float px, float py, float w, float h) { const auto p = P (px, py); return at (p.x, p.y, w * K, h * K); };
    auto O = [&] (float px, float py, float r) { const auto p = P (px, py); return circ (p.x, p.y, r * K); };

    // ---- LOOP: IN (1/2X), OUT (2X), 4 BEAT LOOP / EXIT  (SHIFT: IN ADJUST, OUT ADJUST, ACTIVE LOOP)
    {
        auto& in = add (Kind::round, O (120, 140, 25), "", cOrange, side);
        in.solid = true;
        in.lit = [D] { return D().looping.load() || D().loopAdjustMode.load() == 1; };
        in.press = [this, D] (bool down)
        {
            if (! down) return;
            auto& d = D();
            if (shifted()) { d.loopAdjustMode.store (d.loopAdjustMode.load() == 1 ? 0 : 1); return; }
            if (d.loopAdjustMode.load() == 1) d.loopAdjustMode.store (0);
            else d.post (d.looping.load() ? C::loopHalve : C::loopIn);
        };
        auto& out = add (Kind::round, O (198, 140, 25), "", cOrange, side);
        out.solid = true;
        out.lit = [D] { return D().looping.load() || D().loopAdjustMode.load() == 2; };
        out.press = [this, D] (bool down)
        {
            if (! down) return;
            auto& d = D();
            if (shifted()) { d.loopAdjustMode.store (d.loopAdjustMode.load() == 2 ? 0 : 2); return; }
            if (d.loopAdjustMode.load() == 2) d.loopAdjustMode.store (0);
            else d.post (d.looping.load() ? C::loopDouble : C::loopOut);
        };
        auto& four = add (Kind::button, R (300, 137, 104, 30), "4 BEAT LOOP / EXIT", cOrange, side);
        four.lit = [D] { return D().looping.load(); };
        four.press = [this, D] (bool down) { if (down) { D().loopAdjustMode.store (0); D().post (shifted() ? C::reloop : C::fourBeatExit); } };
    }

    // ---- QUANTIZE (SHIFT: set 1.1), SLIP (SHIFT: VINYL)
    {
        auto& q = add (Kind::button, R (560, 137, 50, 28), "QUANTIZE", cInst, side);
        q.lit = [D] { return D().quantize.load(); };
        q.press = [this, D] (bool down)
        {
            if (! down) return;
            if (shifted()) { D().post (C::gridDownbeat); toast ("Beat grid: 1.1 set at the playhead"); return; }
            const bool on = ! D().quantize.load();
            for (auto& d : engine.decks) d->quantize.store (on);
        };
        auto& s = add (Kind::button, R (623, 137, 46, 28), "SLIP", cInst, side);
        s.lit = [this, D] { return shifted() ? D().vinyl.load() : D().slip.load(); };
        s.press = [this, D] (bool down)
        {
            if (! down) return;
            if (shifted()) { D().vinyl.store (! D().vinyl.load()); toast (D().vinyl.load() ? "Jog: VINYL (scratch)" : "Jog: CDJ (nudge)"); }
            else D().slip.store (! D().slip.load());
        };
    }

    // ---- rotary selector (turn: browse, push: load), BACK, VIEW
    {
        add (Kind::selector, O (735, 135, 37), "BROWSE", Theme::text, side);
        auto& b = add (Kind::button, R (705, 219, 50, 26), "BACK", Theme::text, side);
        b.press = [this] (bool down) { if (down && onBack) onBack(); };
        auto& v = add (Kind::button, R (763, 219, 50, 26), "VIEW", Theme::text, side);
        v.press = [this] (bool down) { if (down && onView) onView(); };
    }

    // ---- SLIP REVERSE (SHIFT: REVERSE latch)
    {
        auto& r = add (Kind::button, R (135, 218, 84, 26), "SLIP REVERSE", cInst, side);
        r.lit = [D] { return D().reversing.load(); };
        r.press = [this, D] (bool down)
        {
            if (shifted()) { if (down) D().post (C::reverseLatch); }
            else D().post (down ? C::reverseDown : C::reverseUp);
        };
    }

    // ---- DECK SELECT, JOG ADJUST
    {
        auto& d = add (Kind::round, O (120, 312, 22), "", Theme::text, side);
        d.text = [this, side] { return juce::String (deckOf (side) + 1) + "/" + juce::String (deckOf (side) == side ? side + 3 : side + 1); };
        d.litCol = [this, side] { return Theme::deck (deckOf (side)); };
        d.lit = [] { return true; };
        d.press = [this, side] (bool down)
        {
            if (! down) return;
            if (ctl.connected.load())   // the DDJ decides which deck each side plays; switching here would put them out of step
            {
                toast ("Use DECK SELECT on the DDJ-1000 - the screen follows it");
                return;
            }
            const int now = deckOf (side), other = now < 2 ? now + 2 : now - 2;
            ctl.activeDeck[(size_t) side].store (other);
            toast ((side == 0 ? "Left" : "Right") + juce::String (" side now plays DECK ") + juce::String (other + 1));
            if (onChanged) onChanged();
        };
        auto& f = add (Kind::knob, O (763, 305, 23), "JOG ADJUST", Theme::text, side);
        f.get = [this] { return jogFeel; };
        f.set = [this] (float v) { jogFeel = v; if (onChanged) onChanged(); };
    }

    // ---- jog wheel
    {
        const auto jc = jogCentre (side);
        add (Kind::jog, circ (jc.x, jc.y, jogR), "", Theme::text, side);
    }

    // ---- SHIFT, CUE/LOOP MEMORY (SHIFT: DELETE), SEARCH << >> (SHIFT: CUE/LOOP CALL)
    {
        auto& s = add (Kind::round, O (113, 698, 17), "SHIFT", Theme::text, side);
        s.text = [] { return juce::String(); };
        s.lit = [this] { return shiftLatch; };
        s.press = [this] (bool down) { if (down) { shiftLatch = ! shiftLatch; usedShift = false; } };
        auto& m = add (Kind::button, R (135, 746, 62, 22), "MEMORY", Theme::text, side);
        m.press = [this, D] (bool down) { if (down) D().post (shifted() ? C::memoryDelete : C::memoryStore); };
        auto& a = add (Kind::round, O (131, 808, 22), "<<", Theme::text, side);
        a.press = [this, D] (bool down)
        {
            if (shifted()) { if (down) D().post (C::memoryPrev); return; }
            D().post (C::searchHold, down ? -1 : 0);
        };
        auto& b = add (Kind::round, O (186, 808, 22), ">>", Theme::text, side);
        b.press = [this, D] (bool down)
        {
            if (shifted()) { if (down) D().post (C::memoryNext); return; }
            D().post (C::searchHold, down ? 1 : 0);
        };
    }

    // ---- CUE, PLAY / PAUSE
    {
        auto& cue = add (Kind::round, O (160, 918, 52), "CUE", cOrange, side);
        cue.lit = [D] { const auto& d = D(); return ! d.playing.load() && d.track() != nullptr && std::abs (d.posSec.load() - d.cueSec.load()) < 0.05; };
        cue.press = [this, D] (bool down)
        {
            if (shifted()) { if (down) D().post (C::jumpStart); return; }
            D().post (down ? C::cueDown : C::cueUp);
        };
        auto& play = add (Kind::round, O (160, 1058, 52), "PLAY", cGreen, side);
        play.lit = [D] { return D().playing.load(); };
        play.press = [this, D] (bool down) { if (down) D().post (C::playToggle); };
    }

    // ---- BEAT SYNC (SHIFT: MASTER)
    {
        auto& s = add (Kind::round, O (773, 692, 21.4f), "BEAT\nSYNC", Theme::text, side);
        s.lit = [this, D] { return shifted() ? D().syncMaster.load() : D().sync.load(); };
        s.litCol = [this, D] { return D().syncMaster.load() && shifted() ? cOrange : cBlue; };
        s.press = [this, side, D] (bool down)
        {
            if (! down) return;
            if (shifted()) engine.setSyncMaster (D().syncMaster.load() ? -1 : deckOf (side));
            else engine.toggleSync (deckOf (side));
        };
    }

    // ---- PAD MODE (SHIFT: the second row of modes), PAGE (SHIFT: SAMPLER BANK)
    {
        struct M { const char* name; int mode, shiftMode; float x; };
        for (auto m : { M { "HOT CUE", Ddj1000::hotCue, Ddj1000::keyboard, 290 }, M { "PAD FX1", Ddj1000::padFx1, Ddj1000::padFx2, 360 },
                        M { "BEAT JUMP", Ddj1000::beatJump, Ddj1000::beatLoop, 430 }, M { "SAMPLER", Ddj1000::samplerMode, Ddj1000::keyShiftMode, 500 } })
        {
            auto& b = add (Kind::button, R (m.x, 883, 64, 24), m.name, cPurple, side);
            const int mode = m.mode, sm = m.shiftMode;
            b.lit = [this, side, mode, sm] { const int p = ctl.padMode[(size_t) deckOf (side)].load(); return p == mode || p == sm; };
            b.text = [this, side, sm, m]
            {
                static const char* sn[] { "", "", "", "", "KEYBOARD", "PAD FX2", "BEAT LOOP", "KEY SHIFT" };
                return ctl.padMode[(size_t) deckOf (side)].load() == sm || shifted() ? juce::String (sn[sm]) : juce::String (m.name);
            };
            b.press = [this, side, mode, sm] (bool down)
            {
                if (! down) return;
                const int d = deckOf (side);
                ctl.padMode[(size_t) d].store (shifted() ? sm : mode);
                ctl.padPage[(size_t) d].store (0);
            };
        }
        auto& pl = add (Kind::button, R (568, 883, 30, 22), "<", cInst, side);
        pl.lit = [this, side] { return ctl.padPage[(size_t) deckOf (side)].load() == 0; };
        pl.press = [this, side] (bool down) { if (down) ctl.padPage[(size_t) deckOf (side)].store (0); };
        auto& pr = add (Kind::button, R (612, 883, 30, 22), ">", cInst, side);
        pr.lit = [this, side] { return ctl.padPage[(size_t) deckOf (side)].load() == 1; };
        pr.press = [this, side] (bool down) { if (down) ctl.padPage[(size_t) deckOf (side)].store (1); };
    }

    // ---- 8 performance pads
    for (int p = 0; p < 8; ++p)
    {
        const auto pc = P (295 + (float) (p % 4) * 98.0f, 973 + (float) (p / 4) * 98.0f);
        auto& pad = add (Kind::pad, at (pc.x, pc.y, 82 * K, 82 * K), {}, Theme::text, side);
        pad.litCol = [this, side, p]
        {
            const int d = deckOf (side);
            return Ddj1000::padColour (engine, d, ctl.padMode[(size_t) d].load(), p, ctl.padPage[(size_t) d].load());
        };
        pad.text = [this, side, p]
        {
            const int d = deckOf (side);
            return Ddj1000::padLabel (ctl.padMode[(size_t) d].load(), p, ctl.padPage[(size_t) d].load());
        };
        pad.press = [this, side, p] (bool down)
        {
            const int d = deckOf (side);
            Ddj1000::padAction (engine, d, ctl.padMode[(size_t) d].load(), p, ctl.padPage[(size_t) d].load(), shifted(), down);
        };
    }

    // ---- MASTER TEMPO (SHIFT: TEMPO RANGE), KEY SYNC, KEY RESET
    {
        auto& mt = add (Kind::button, R (676, 880, 46, 30), "MASTER\nTEMPO", cInst, side);
        mt.lit = [D] { return D().keylock.load(); };
        mt.press = [this, D] (bool down)
        {
            if (! down) return;
            if (shifted())
            {
                D().tempoRange.store ((D().tempoRange.load() + 1) % 4);
                static const char* rn[] { "6%", "10%", "16%", "WIDE" };
                toast ("Tempo range " + juce::String (rn[D().tempoRange.load()]));
            }
            else { D().keylock.store (! D().keylock.load()); toast (D().keylock.load() ? "MASTER TEMPO on (key lock)" : "MASTER TEMPO off"); }
        };
        auto& k = add (Kind::button, R (676, 992, 46, 30), "KEY\nSYNC", cBlue, side);
        k.lit = [D] { return D().keyShift.load() != 0; };
        k.press = [this, side] (bool down) { if (down) engine.keySync (deckOf (side)); };
        auto& kr = add (Kind::button, R (676, 1053, 46, 30), "KEY\nRESET", Theme::text, side);
        kr.press = [D] (bool down) { if (down) D().keyShift.store (0); };
    }

    // ---- TEMPO fader (top = minus). Double-click: back to 0
    {
        auto& t = add (Kind::tempo, { DX (side, 726), DY (760), 48 * K, DY (1085) - DY (760) }, "TEMPO", Theme::text, side);
        t.get = [D] { return 0.5f - D().tempo.load() * 0.5f; };
        t.set = [D] (float v) { float x = (0.5f - v) * 2.0f; if (std::abs (x) < 0.012f) x = 0.0f; D().tempo.store (x); };
    }
}

void ControllerSkin::buildMixer()
{
    auto O = [] (float px, float py, float r) { return circ (MX (px), DY (py), r * K); };
    auto R = [] (float px, float py, float w, float h) { return at (MX (px), DY (py), w * K, h * K); };

    // ---- MIC
    {
        auto& sw = add (Kind::sw3, R (micPx, 152, 62, 22), "MIC");
        sw.stepNames = { "OFF", "ON", "TALK" };
        sw.get = [this] { return (float) engine.micMode.load(); };
        sw.set = [this] (float v)
        {
            const int m = juce::jlimit (0, 2, (int) v);
            if (m > 0 && engine.micMode.load() == 0)
            {
                const auto err = engine.enableMicInput();
                if (err.isNotEmpty()) { toast (err); return; }
                if (engine.mic1.load() == 0.0f && engine.mic2.load() == 0.0f) engine.mic1.store (0.6f);
            }
            engine.micMode.store (m);
            toast (m == 0 ? "MIC off" : m == 1 ? "MIC on (input 1 + 2)" : "MIC TALKOVER: the music dips while you talk");
        };
        auto& m1 = add (Kind::knob, O (micPx, 215, 23), "MIC 1");
        m1.get = [this] { return engine.mic1.load(); }; m1.set = [this] (float v) { engine.mic1.store (v); }; m1.def = 0.0f;
        auto& m2 = add (Kind::knob, O (micPx, 300, 23), "MIC 2");
        m2.get = [this] { return engine.mic2.load(); }; m2.set = [this] (float v) { engine.mic2.store (v); }; m2.def = 0.0f;
        auto& hi = add (Kind::knob, O (micPx, 390, 23), "HI");
        hi.get = [this] { return engine.micHi.load(); }; hi.set = [this] (float v) { engine.micHi.store (v); }; hi.bipolar = true;
        auto& lo = add (Kind::knob, O (micPx, 483, 23), "LOW");
        lo.get = [this] { return engine.micLow.load(); }; lo.set = [this] (float v) { engine.micLow.store (v); }; lo.bipolar = true;
    }

    // ---- SOUND COLOR FX: D.ECHO PITCH NOISE FILTER (SHIFT + D.ECHO: SPACE, SHIFT + NOISE: CRUSH)
    {
        struct T { const char* n; fx::ColorType t, alt; const char* altName; float x, y; };
        for (auto t : { T { "D.ECHO", fx::ColorType::dubEcho, fx::ColorType::space, "SPACE", 850, 560 }, T { "PITCH", fx::ColorType::pitch, fx::ColorType::pitch, "PITCH", 895, 560 },
                        T { "NOISE", fx::ColorType::noise, fx::ColorType::crush, "CRUSH", 850, 615 }, T { "FILTER", fx::ColorType::filter, fx::ColorType::filter, "FILTER", 895, 615 } })
        {
            auto& b = add (Kind::button, R (t.x, t.y, 40, 26), t.n, Theme::text);
            const int type = (int) t.t, alt = (int) t.alt;
            const juce::String name = t.n, altName = t.altName;
            b.lit = [this, type, alt] { const int c = engine.colorType.load(); return c == type || c == alt; };
            b.litCol = [] { return juce::Colours::white; };
            b.text = [this, alt, type, name, altName] { return engine.colorType.load() == alt && alt != type ? altName : name; };
            b.press = [this, type, alt] (bool down) { if (down) engine.colorType.store (shifted() ? alt : type); };
        }
    }

    // ---- channel strips (left to right: 3 1 2 4)
    for (int s = 0; s < 4; ++s)
    {
        const int ch = stripChannel[s];
        const float px = stripPx[s];
        auto& C = engine.channels[(size_t) ch];

        auto& in = add (Kind::sw3, R (px, 152, 62, 22), "INPUT");
        in.stepNames = { "USB A", "LINE", "USB B" };
        in.get = [this, ch] { return (float) inputSel[(size_t) ch]; };
        in.set = [this, ch, &C] (float v)
        {
            inputSel[(size_t) ch] = juce::jlimit (0, 2, (int) v);
            C.usbSource.store (inputSel[(size_t) ch] == 0);
            if (inputSel[(size_t) ch] != 0) toast ("CH" + juce::String (ch + 1) + ": set to " + (inputSel[(size_t) ch] == 1 ? "PHONO/LINE" : "USB B") + " - the app's deck is muted on this channel");
        };

        auto& trim = add (Kind::knob, O (px, 215, 24), "TRIM");
        trim.get = [&C] { return C.trim.load(); }; trim.set = [&C] (float v) { C.trim.store (v); };

        const char* eqNames[] { "HI", "MID", "LOW" };
        const float eqY[] { 300, 390, 483 };
        for (int k = 0; k < 3; ++k)
        {
            auto& eq = add (Kind::knob, O (px, eqY[k], 24), eqNames[k]);
            eq.bipolar = true;
            std::atomic<float>* a = k == 0 ? &C.hi : k == 1 ? &C.mid : &C.low;
            const int stem = k == 0 ? Deck::vocal : k == 1 ? Deck::inst : Deck::drums;   // PART ISO: HI vocal, MID inst, LOW drums
            eq.get = [this, ch, k, a] { return partIso[(size_t) ch] ? isoLevel[(size_t) ch][(size_t) k] : a->load(); };
            eq.set = [this, ch, k, a, stem] (float v)
            {
                if (partIso[(size_t) ch])
                {
                    isoLevel[(size_t) ch][(size_t) k] = v;
                    engine.decks[(size_t) ch]->stemLevel[(size_t) stem].store (juce::jmin (1.0f, v * 2.0f));
                }
                else a->store (v);
            };
            eq.litCol = [this, ch, k] { return partIso[(size_t) ch] ? (k == 0 ? cVocal : k == 1 ? cInst : cDrums) : juce::Colours::white; };
        }

        auto& col = add (Kind::knob, O (px, 585, 27), "COLOR");
        col.bipolar = true;
        col.get = [&C] { return C.color.load(); }; col.set = [&C] (float v) { C.color.store (v); };

        auto& cue = add (Kind::button, R (px, 695, 56, 22), "CUE", cOrange);
        cue.lit = [&C] { return C.cue.load(); };
        cue.press = [this, &C, ch] (bool down)
        {
            if (! down) return;
            if (shifted())   // SHIFT + CUE: PART ISO (the EQ knobs turn the vocal / inst / drum parts up and down)
            {
                partIso[(size_t) ch] = ! partIso[(size_t) ch];
                if (! partIso[(size_t) ch]) for (auto& l : engine.decks[(size_t) ch]->stemLevel) l.store (1.0f);
                else
                    for (int k = 0; k < 3; ++k)
                        engine.decks[(size_t) ch]->stemLevel[(size_t) (k == 0 ? Deck::vocal : k == 1 ? Deck::inst : Deck::drums)].store (juce::jmin (1.0f, isoLevel[(size_t) ch][(size_t) k] * 2.0f));
                toast (partIso[(size_t) ch] ? "CH" + juce::String (ch + 1) + " PART ISO: HI = vocal, MID = inst, LOW = drums" : "CH" + juce::String (ch + 1) + " EQ");
                return;
            }
            C.cue.store (! C.cue.load());
        };

        auto& f = add (Kind::vfader, { MX (px) - 18, DY (752), 36, DY (918) - DY (752) }, "");
        f.get = [&C] { return C.fader.load(); }; f.set = [&C] (float v) { C.fader.store (v); }; f.def = 1.0f;

        auto& xf = add (Kind::sw3, R (px, 966, 66, 28), "XF");
        xf.stepNames = { "A", "THRU", "B" };
        xf.get = [&C] { return (float) C.xf.load(); };
        xf.set = [&C] (float v) { C.xf.store (juce::jlimit (0, 2, (int) v)); };
    }

    // ---- master column: MASTER LEVEL, BOOTH MONITOR, MASTER CUE
    {
        auto& lv = add (Kind::knob, O (mstPx, 215, 24), "MASTER LEVEL");
        lv.get = [this] { return juce::jlimit (0.0f, 1.0f, engine.masterVol.load() * 0.8f); };
        lv.set = [this] (float v) { engine.masterVol.store (v / 0.8f); };
        lv.def = 0.8f;
        auto& bo = add (Kind::knob, O (mstPx, 300, 24), "BOOTH MONITOR");
        bo.get = [this] { return juce::jlimit (0.0f, 1.0f, engine.boothVol.load() * 0.8f); };
        bo.set = [this] (float v) { engine.boothVol.store (v / 0.8f); };
        bo.def = 0.8f;
        auto& mc = add (Kind::button, R (mstPx, 395, 56, 22), "CUE", cOrange);
        mc.lit = [this] { return engine.hardwareHeadphones.load() ? ctl.hardwareMasterCue.load() : engine.masterCue.load(); };
        mc.press = [this] (bool down)
        {
            if (! down) return;
            if (engine.hardwareHeadphones.load()) { toast ("MASTER CUE is done by the DDJ-1000 itself - press it on the controller"); return; }
            engine.masterCue.store (! engine.masterCue.load());
        };
    }

    // ---- SAMPLER, HEADPHONES
    {
        auto& sc = add (Kind::button, R (micPx, 695, 56, 22), "CUE", cOrange);
        sc.lit = [this] { return engine.samplerCue.load(); };
        sc.press = [this] (bool down) { if (down) engine.samplerCue.store (! engine.samplerCue.load()); };
        auto& sv = add (Kind::knob, O (micPx, 760, 24), "SAMPLER VOL");
        sv.get = [this] { return engine.samplerVol.load(); }; sv.set = [this] (float v) { engine.samplerVol.store (v); }; sv.def = 0.8f;
        auto& hm = add (Kind::knob, O (micPx, 862, 24), "MIXING");
        hm.get = [this] { return engine.headMix.load(); }; hm.set = [this] (float v) { engine.headMix.store (v); }; hm.bipolar = true;
        auto& hl = add (Kind::knob, O (micPx, 962, 24), "LEVEL");
        hl.get = [this] { return juce::jlimit (0.0f, 1.0f, engine.headVol.load() * 0.7f); };
        hl.set = [this] (float v) { engine.headVol.store (v / 0.7f); };
        hl.def = 0.7f;
    }

    // ---- crossfader
    {
        auto& x = add (Kind::xfader, { MX (1048), DY (1095) - 15, MX (1292) - MX (1048), 30 }, "CROSSFADER");
        x.get = [this] { return engine.crossfader.load(); }; x.set = [this] (float v) { engine.crossfader.store (v); };
    }

    // ---- BEAT FX: BEAT < >, FX SELECT, CH SELECT, LEVEL/DEPTH, ON/OFF (SHIFT: momentary)
    {
        auto& bl = add (Kind::button, R (mstPx - 24, 695, 38, 22), "<", Theme::text);
        bl.press = [this] (bool down) { if (down) engine.beatFrac.store (juce::jmax (0, engine.beatFrac.load() - 1)); };
        auto& br = add (Kind::button, R (mstPx + 24, 695, 38, 22), ">", Theme::text);
        br.press = [this] (bool down) { if (down) engine.beatFrac.store (juce::jmin (fx::numBeatFractions - 1, engine.beatFrac.load() + 1)); };

        auto& type = add (Kind::steps, O (mstPx, 778, 24), "FX SELECT");
        type.steps = (int) fx::BeatType::count;
        type.get = [this] { return (float) engine.beatType.load(); };
        type.set = [this] (float v) { engine.beatType.store (juce::jlimit (0, (int) fx::BeatType::count - 1, (int) v)); };

        auto& chs = add (Kind::steps, O (mstPx, 886, 21), "CH SELECT");
        chs.steps = 7;
        chs.stepNames = { "1", "2", "3", "4", "MIC", "SP", "MST" };
        chs.get = [this] { for (int i = 0; i < 7; ++i) if (chPositions[i] == engine.beatChannel.load()) return (float) i; return 6.0f; };
        chs.set = [this] (float v) { engine.beatChannel.store (chPositions[juce::jlimit (0, 6, (int) v)]); };

        auto& lvl = add (Kind::knob, O (mstPx, 982, 24), "LEVEL/DEPTH");
        lvl.get = [this] { return engine.beatLevel.load(); }; lvl.set = [this] (float v) { engine.beatLevel.store (v); };

        auto& on = add (Kind::round, O (mstPx, 1072, 33), "", cBlue);
        on.lit = [this] { return engine.beatOn.load(); };
        on.press = [this] (bool down)
        {
            if (shifted()) { engine.beatOn.store (down); return; }   // SHIFT: momentary (RELEASE FX)
            if (down) engine.beatOn.store (! engine.beatOn.load());
        };
    }
}

// =====================================================================  geometry
juce::Point<float> ControllerSkin::toDesign (juce::Point<float> p) const
{
    return p.transformedBy (toScreen.inverted());
}

int ControllerSkin::sideAt (int x) const
{
    const float dx = toDesign ({ (float) x, 0.0f }).x;
    return dx < mixX ? 0 : dx > mixX + mixW ? 1 : -1;
}

int ControllerSkin::hit (juce::Point<float> p) const
{
    for (int i = (int) ctls.size() - 1; i >= 0; --i)
    {
        const auto& c = ctls[(size_t) i];
        const bool roundish = c.kind == Kind::round || c.kind == Kind::knob || c.kind == Kind::steps || c.kind == Kind::jog
                              || c.kind == Kind::ring || c.kind == Kind::selector;
        if (roundish)
        {
            const float rad = c.r.getWidth() * 0.5f + (c.kind == Kind::jog ? 0.0f : 4.0f);
            if (p.getDistanceFrom (c.r.getCentre()) <= rad) return i;
        }
        else if (c.r.expanded (2.0f).contains (p)) return i;
    }
    return -1;
}

// =====================================================================  mouse
namespace
{
    float faderValue (const juce::Rectangle<float>& r, juce::Point<float> p, bool horizontal)
    {
        if (horizontal)
        {
            const float cap = 22.0f;
            return juce::jlimit (0.0f, 1.0f, (p.x - r.getX() - cap * 0.5f) / (r.getWidth() - cap));
        }
        const float cap = 22.0f;
        return juce::jlimit (0.0f, 1.0f, 1.0f - (p.y - r.getY() - cap * 0.5f) / (r.getHeight() - cap));
    }
}

void ControllerSkin::mouseMove (const juce::MouseEvent& e)
{
    const int h = hit (toDesign (e.position));
    if (h != hover)
    {
        hover = h;
        auto k = h >= 0 ? ctls[(size_t) h].kind : Kind::button;
        setMouseCursor (h < 0 ? juce::MouseCursor::NormalCursor
                        : (k == Kind::knob || k == Kind::steps || k == Kind::vfader || k == Kind::tempo || k == Kind::selector) ? juce::MouseCursor::UpDownResizeCursor
                        : k == Kind::xfader ? juce::MouseCursor::LeftRightResizeCursor
                        : juce::MouseCursor::PointingHandCursor);
    }
}

void ControllerSkin::mouseDown (const juce::MouseEvent& e)
{
    const auto p = toDesign (e.position);
    active = hit (p);
    dragged = false;
    if (active < 0) return;
    auto& c = ctls[(size_t) active];
    rightShift = e.mods.isPopupMenu();
    mouseShift = e.mods.isShiftDown() || rightShift;
    const bool isShiftKey = c.label == "SHIFT";
    if (shiftLatch && ! isShiftKey) usedShift = true;

    switch (c.kind)
    {
        case Kind::button: case Kind::round: case Kind::pad:
            if (c.press) c.press (true);
            break;
        case Kind::knob:
            dragStart = c.get ? c.get() : 0.0f;
            break;
        case Kind::steps: case Kind::selector:
            dragStart = p.y; stepAccum = 0;
            break;
        case Kind::vfader: case Kind::tempo:
            if (c.get) grab = c.get() - faderValue (c.r, p, false);
            if (std::abs (grab) > 0.12f) { grab = 0; if (c.set) c.set (faderValue (c.r, p, false)); }   // click on the track: jump there
            break;
        case Kind::xfader:
            if (c.get) grab = c.get() - faderValue (c.r, p, true);
            if (std::abs (grab) > 0.12f) { grab = 0; if (c.set) c.set (faderValue (c.r, p, true)); }
            break;
        case Kind::sw3:
        {
            const int pos = juce::jlimit (0, 2, (int) ((p.x - c.r.getX()) / c.r.getWidth() * 3.0f));
            if (c.set) c.set ((float) pos);
            break;
        }
        case Kind::ring:
        {
            const auto d = p - c.r.getCentre();
            int stem = -1;   // centre: whole channel
            if (d.getDistanceFromOrigin() > c.r.getWidth() * 0.22f)
            {
                const float ang = std::atan2 (d.y, d.x);                         // 0 = right, -pi/2 = top
                if (ang < -juce::MathConstants<float>::pi * 0.25f && ang > -juce::MathConstants<float>::pi * 0.75f) stem = Deck::vocal;   // top
                else if (d.x > 0) stem = Deck::inst;                                                                                       // right
                else stem = Deck::drums;                                                                                                   // left
            }
            engine.beatStem.store (engine.beatStem.load() == stem ? -1 : stem);
            static const char* n[] { "VOCAL", "INST", "DRUMS" };
            toast (engine.beatStem.load() < 0 ? juce::String ("BEAT FX on the whole channel") : "BEAT FX on " + juce::String (n[engine.beatStem.load()]) + " only");
            break;
        }
        case Kind::jog:
        {
            const auto d = p - c.r.getCentre();
            jogLastAngle = std::atan2 ((double) d.y, (double) d.x);
            jogOuter = d.getDistanceFromOrigin() > jogLedR + 2;
            if (! jogOuter) deck (c.side).jogTouch.store (true);
            break;
        }
        default: break;
    }
}

void ControllerSkin::mouseDrag (const juce::MouseEvent& e)
{
    if (active < 0) return;
    auto& c = ctls[(size_t) active];
    const auto p = toDesign (e.position);
    if (e.getDistanceFromDragStart() > 3) dragged = true;
    switch (c.kind)
    {
        case Kind::knob:
        {
            const float speed = (e.mods.isShiftDown() ? 0.0012f : 0.0055f) / juce::jmax (0.3f, scale);
            if (c.set) c.set (juce::jlimit (0.0f, 1.0f, dragStart - (float) e.getDistanceFromDragStartY() * speed));
            break;
        }
        case Kind::steps: case Kind::selector:
        {
            const int want = (int) ((dragStart - p.y) / 12.0f);
            if (want != stepAccum)
            {
                const int delta = want - stepAccum;
                stepAccum = want;
                if (c.kind == Kind::selector) { browseTurn += (float) -delta * 0.3f; if (onBrowse) onBrowse (-delta); }
                else stepKnob (c, delta);
            }
            break;
        }
        case Kind::vfader: case Kind::tempo:
            if (c.set) c.set (juce::jlimit (0.0f, 1.0f, faderValue (c.r, p, false) + grab));
            break;
        case Kind::xfader:
            if (c.set) c.set (juce::jlimit (0.0f, 1.0f, faderValue (c.r, p, true) + grab));
            break;
        case Kind::jog:
        {
            const auto d = p - c.r.getCentre();
            const double a = std::atan2 ((double) d.y, (double) d.x);
            double da = a - jogLastAngle;
            if (da > juce::MathConstants<double>::pi) da -= juce::MathConstants<double>::twoPi;
            if (da < -juce::MathConstants<double>::pi) da += juce::MathConstants<double>::twoPi;
            jogLastAngle = a;
            auto& dk = deck (c.side);
            const double feel = std::pow (4.0, (double) jogFeel - 0.5);     // 0.5x .. 2x
            const int ticks = (int) std::lround (da / juce::MathConstants<double>::twoPi * dk.jogTicksPerRev.load() * feel);
            if (ticks == 0) { jogLastAngle -= 0; break; }
            if (shifted()) dk.jogSearchTicks.fetch_add (ticks / 16 != 0 ? ticks / 16 : (ticks > 0 ? 1 : -1));
            else if (jogOuter) dk.jogBendTicks.fetch_add (ticks);
            else if (dk.playing.load() || dk.vinyl.load()) dk.jogScratchTicks.fetch_add (ticks);
            else dk.post (Deck::Cmd::seekRelSeconds, 0, da / juce::MathConstants<double>::twoPi * 1.8 * feel);   // paused, CDJ mode: move the cue point
            break;
        }
        default: break;
    }
}

void ControllerSkin::mouseUp (const juce::MouseEvent&)
{
    if (active < 0) return;
    auto& c = ctls[(size_t) active];
    switch (c.kind)
    {
        case Kind::button: case Kind::round: case Kind::pad:
            if (c.press) c.press (false);
            break;
        case Kind::jog:
            deck (c.side).jogTouch.store (false);
            break;
        case Kind::selector:
            if (! dragged && onLoad) onLoad (deckOf (c.side));
            break;
        case Kind::steps:
            if (! dragged) stepKnob (c, rightShift ? -1 : 1);   // click: next position (right-click: previous)
            break;
        default: break;
    }
    if (c.label != "SHIFT" && usedShift) { shiftLatch = false; usedShift = false; }
    mouseShift = rightShift = false;
    active = -1;
}

void ControllerSkin::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int h = hit (toDesign (e.position));
    if (h < 0) return;
    auto& c = ctls[(size_t) h];
    if ((c.kind == Kind::knob || c.kind == Kind::vfader || c.kind == Kind::tempo || c.kind == Kind::xfader) && c.set) c.set (c.def);
}

void ControllerSkin::stepKnob (Ctl& c, int delta)
{
    if (! c.get || ! c.set) return;
    const int n = juce::jmax (1, c.steps);
    const int v = ((int) c.get() + delta % n + n) % n;
    c.set ((float) v);
}

void ControllerSkin::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const int h = hit (toDesign (e.position));
    if (h < 0) return;
    auto& c = ctls[(size_t) h];
    const float dy = w.deltaY != 0 ? w.deltaY : -w.deltaX;
    const int dir = dy > 0 ? 1 : dy < 0 ? -1 : 0;
    switch (c.kind)
    {
        case Kind::knob: case Kind::vfader: case Kind::tempo: case Kind::xfader:
            if (c.get && c.set) c.set (juce::jlimit (0.0f, 1.0f, c.get() + dy * (c.kind == Kind::tempo ? 0.02f : 0.08f) * (c.kind == Kind::xfader ? -1.0f : 1.0f)));
            break;
        case Kind::steps: if (dir != 0) stepKnob (c, dir); break;
        case Kind::selector: if (dir != 0) { browseTurn += (float) -dir * 0.3f; if (onBrowse) onBrowse (-dir); } break;
        case Kind::jog: deck (c.side).jogBendTicks.fetch_add ((int) (dy * 400.0f)); break;   // nudge
        default: break;
    }
}

void ControllerSkin::filesDropped (const juce::StringArray& files, int x, int)
{
    const int side = sideAt (x);
    dropSide = -1;
    if (side >= 0 && files.size() > 0 && onLoadFile) onLoadFile (deckOf (side), juce::File (files[0]));
}

void ControllerSkin::itemDropped (const SourceDetails& s)
{
    const int side = sideAt (s.localPosition.x);
    dropSide = -1;
    const juce::File f (s.description.toString().upToFirstOccurrenceOf ("\n", false, false));
    if (side >= 0 && f.existsAsFile() && onLoadFile) onLoadFile (deckOf (side), f);
}

// =====================================================================  frames: redraw only what changed
juce::Rectangle<int> ControllerSkin::screenRect (juce::Rectangle<float> r, float pad) const
{
    return r.expanded (pad).transformedBy (toScreen).getSmallestIntegerContainer().expanded (1);
}

namespace
{
    inline juce::uint64 mix (juce::uint64 h, juce::uint64 v) { return (h ^ (v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2))); }
    inline juce::uint64 fbits (float f) { juce::uint32 u; std::memcpy (&u, &f, 4); return u; }
}

juce::uint64 ControllerSkin::signature (const Ctl& c, int index) const
{
    juce::uint64 h = 1469598103934665603ULL;
    h = mix (h, (juce::uint64) (index == hover) | ((juce::uint64) (index == active) << 1) | ((juce::uint64) shifted() << 2));
    if (c.lit) h = mix (h, c.lit() ? 7u : 3u);
    if (c.litCol) h = mix (h, c.litCol().getARGB());
    if (c.text) h = mix (h, (juce::uint64) c.text().hashCode64());
    if (c.get) h = mix (h, fbits (c.get()));
    if (c.kind == Kind::selector) h = mix (h, fbits (browseTurn));
    if (c.kind == Kind::ring) h = mix (h, (juce::uint64) (engine.beatStem.load() + 2));
    if (c.kind == Kind::tempo && c.side >= 0) { const auto& d = deck (c.side); h = mix (h, (juce::uint64) d.tempoRange.load() * 31 + (juce::uint64) d.sync.load()); }
    return h;
}

static void DBG_LOG (const ControllerSkin::Ctl& c) { std::fprintf (stderr, "dirty %s %d %.0f,%.0f\n", c.label.toRawUTF8(), (int) c.kind, c.r.getX(), c.r.getY()); }
void ControllerSkin::frame()
{
    if (! isShowing() || getWidth() <= 0) return;
    ++frameCount;
    if (std::getenv ("VEGA_SKIN_DEBUG") != nullptr && frameCount % 120 == 0) std::fprintf (stderr, "fps %.1f\n", 120.0 / (juce::Time::getMillisecondCounterHiRes() * 0.001 - fpsMark)), fpsMark = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    if (lastFrameTime > 0 && now - lastFrameTime < 0.0145) return;   // cap at ~60 fps on 90/120 Hz screens
    const double dt = lastFrameTime > 0 ? juce::jlimit (0.0, 0.1, now - lastFrameTime) : 0.0;
    lastFrameTime = now;

    // playheads glide between audio blocks (the audio thread only reports a new position every block)
    for (int i = 0; i < 4; ++i)
    {
        const auto& d = *engine.decks[(size_t) i];
        const double raw = d.posSec.load();
        auto& s = shownPos[(size_t) i];
        if (! shownValid[(size_t) i] || ! d.playing.load() || d.jogTouch.load()) { s = raw; shownValid[(size_t) i] = true; continue; }
        const double predicted = s + dt * d.rate.load() * (d.reversing.load() ? -1.0 : 1.0);
        const double err = raw - predicted;
        s = std::abs (err) > 0.08 ? raw : predicted + err * 0.12;   // big jump (cue, loop, beat jump): snap
    }

    // the jog screens: every frame while they move, a few times a second otherwise
    for (int side = 0; side < 2; ++side)
    {
        const auto& d = deck (side);
        const bool moving = d.playing.load() || d.jogTouch.load() || std::abs (shownPos[(size_t) deckOf (side)] - d.posSec.load()) > 1.0e-4;
        juce::uint64 h = mix ((juce::uint64) deckOf (side), fbits ((float) d.posSec.load()));
        h = mix (h, (juce::uint64) (juce::pointer_sized_int) d.track().get());
        h = mix (h, fbits (d.tempo.load())); h = mix (h, fbits ((float) d.effBpm.load()));
        h = mix (h, (juce::uint64) (d.keyShift.load() + 64) | ((juce::uint64) d.sync.load() << 8) | ((juce::uint64) d.syncMaster.load() << 9)
                    | ((juce::uint64) d.keylock.load() << 10) | ((juce::uint64) d.looping.load() << 11) | ((juce::uint64) d.slip.load() << 12) | ((juce::uint64) d.tempoRange.load() << 13));
        for (int k = 0; k < 8; ++k) h = mix (h, fbits ((float) d.hotSec[(size_t) k].load()));
        h = mix (h, fbits ((float) d.cueSec.load())); h = mix (h, fbits ((float) d.loopInSec.load()));
        const bool blink = d.track() != nullptr && d.track()->lengthSeconds() - d.posSec.load() < 30.0;
        h = mix (h, (juce::uint64) d.jogTouch.load());
        const auto jc = jogCentre (side);
        const bool stateChanged = h != jogSig[(size_t) side];
        const bool timeChanged = stateChanged || moving || blink;   // position-only changes don't alter h when posSec is equal
        if (stateChanged && ! moving) { jogSig[(size_t) side] = h; repaint (screenRect (circ (jc.x, jc.y, jogLedR + 4), 2)); }
        else if (timeChanged || frameCount % 15 == 0)
        {
            jogSig[(size_t) side] = h;
            repaint (screenRect (circ (jc.x, jc.y, jogLedR + 4), 2));   // whole platter: a screen-only square left a visible seam on some GPUs
        }
    }

    // controls whose state changed
    if (sigs.size() != ctls.size()) sigs.assign (ctls.size(), 0);
    for (size_t i = 0; i < ctls.size(); ++i)
    {
        if (ctls[i].kind == Kind::jog) continue;
        const auto s = signature (ctls[i], (int) i);
        if (s != sigs[i]) { sigs[i] = s; if (std::getenv ("VEGA_SKIN_DEBUG") != nullptr) DBG_LOG (ctls[i]); repaint (screenRect (ctls[i].r, ctls[i].kind == Kind::steps ? 22.0f : ctls[i].kind == Kind::tempo ? 20.0f : 10.0f)); }
    }

    // meters: each column only when one of its segments changes (the knobs around them stay untouched)
    {
        auto seg = [] (float pk) { return juce::jlimit (0, 15, (int) std::floor ((juce::Decibels::gainToDecibels (pk, -60.0f) + 24.0f) / (27.0f / 14.0f)) + 1); };
        std::array<int, 7> now {};
        for (int s2 = 0; s2 < 4; ++s2) now[(size_t) s2] = seg (engine.channels[(size_t) stripChannel[s2]].peak.load());
        now[4] = seg (engine.masterPeakL.load()); now[5] = seg (engine.masterPeakR.load());
        now[6] = engine.micMode.load() != 0 ? seg (engine.micPeak.load()) + 16 * engine.micMode.load() : 0;
        for (size_t k = 0; k < now.size(); ++k)
            if (now[k] != meterSeg[k]) { meterSeg[k] = now[k]; repaint (screenRect (meterRect ((int) k), 1)); }
    }

    // BEAT FX screen, toast, SHIFT hint
    {
        juce::uint64 h = (juce::uint64) engine.beatType.load();
        h = h * 64 + (juce::uint64) engine.beatFrac.load(); h = h * 8 + (juce::uint64) engine.beatChannel.load();
        h = h * 8 + (juce::uint64) (engine.beatStem.load() + 1); h = h * 2 + (juce::uint64) engine.beatOn.load();
        h = h * 128 + (juce::uint64) std::lround (engine.beatLevel.load() * 100.0f);
        if (h != fxSig) { fxSig = h; repaint (screenRect (beatFxRect(), 2)); }
        const bool toastOn = toastText.isNotEmpty() && juce::Time::getMillisecondCounter() < toastUntil;
        const juce::uint64 g = (juce::uint64) toastText.hashCode64() * 4 + (juce::uint64) toastOn * 2 + (juce::uint64) shiftLatch + (juce::uint64) (dropSide + 1) * 1000003ULL;
        if (g != globalSig)
        {
            if ((g / 1000003ULL) != (globalSig / 1000003ULL)) repaint();   // drop highlight: whole skin
            globalSig = g;
            repaint (screenRect ({ mixX + 35, 2, 430, 26 }, 2));
            repaint (screenRect ({ mixX, 738, mixW, 20 }, 2));
        }
    }
}

// =====================================================================  painting
void ControllerSkin::paint (juce::Graphics& g)
{
    g.fillAll (Theme::bg);
    const float w = (float) getWidth(), h = (float) getHeight();
    scale = juce::jmin (w / designW, h / designH);
    toScreen = juce::AffineTransform::scale (scale).translated ((w - designW * scale) * 0.5f, (h - designH * scale) * 0.5f);

    const float ps = g.getInternalContext().getPhysicalPixelScaleFactor();
    if (! staticLayer.isValid() || staticScale != ps)
    {
        staticScale = ps;
        staticLayer = juce::Image (juce::Image::ARGB, juce::jmax (1, (int) std::ceil (w * ps)), juce::jmax (1, (int) std::ceil (h * ps)), true);
        juce::Graphics sg (staticLayer);
        sg.addTransform (juce::AffineTransform::scale (ps));
        sg.addTransform (toScreen);
        drawStatic (sg);
    }
    g.drawImage (staticLayer, juce::Rectangle<float> (0, 0, w, h));

    g.addTransform (toScreen);
    for (size_t i = 0; i < ctls.size(); ++i)
    {
        const float pad = ctls[i].kind == Kind::jog ? 2.0f : ctls[i].kind == Kind::steps ? 22.0f : ctls[i].kind == Kind::tempo ? 20.0f : 10.0f;
        if (! g.clipRegionIntersects (ctls[i].r.expanded (pad).getSmallestIntegerContainer())) continue;
        drawCtl (g, ctls[i], (int) i == hover, (int) i == active);
    }
    drawMeters (g);
    drawBeatFxDisplay (g);

    // drop target / toast
    if (dropSide >= 0)
    {
        const auto pl = deckPlate (dropSide);
        g.setColour (Theme::accent.withAlpha (0.12f));
        g.fillRoundedRectangle (pl, 10);
        g.setColour (Theme::accent);
        g.drawRoundedRectangle (pl, 10, 2.5f);
        txt (g, pl.getX(), 360, pl.getWidth(), 40, "LOAD TO DECK " + juce::String (deckOf (dropSide) + 1), 22, Theme::accent);
    }
    if (toastText.isNotEmpty() && juce::Time::getMillisecondCounter() < toastUntil)
    {
        auto r = juce::Rectangle<float> (mixX + 35, 4, 430, 22);
        g.setColour (juce::Colours::black.withAlpha (0.85f));
        g.fillRoundedRectangle (r, 5);
        g.setColour (Theme::accent);
        g.drawRoundedRectangle (r, 5, 1);
        txt (g, r.getX(), r.getY(), r.getWidth(), r.getHeight(), toastText, 10.5f, Theme::text);
    }
    if (shiftLatch)
        txt (g, mixX, 742, mixW, 14, "SHIFT is on - the next button uses its second function", 9.5f, Theme::yellow);
}

void ControllerSkin::drawStatic (juce::Graphics& g)
{
    // chassis
    juce::Rectangle<float> body (0, 0, designW, designH);
    g.setColour (juce::Colour (0xff0d0d0f));
    g.fillRoundedRectangle (body, 14);
    g.setColour (juce::Colour (0xff4a4a50));
    g.drawRoundedRectangle (body.reduced (0.6f), 14, 1.2f);

    // deck plates: dark brushed metal
    for (int side = 0; side < 2; ++side)
    {
        const auto plate = deckPlate (side);
        castShadow (g, plate, false, 9, 6.0f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1f1f22), plate.getX(), plate.getY(), juce::Colour (0xff121214), plate.getRight(), plate.getBottom(), false));
        g.fillRoundedRectangle (plate, 9);
        juce::Random rnd (17 + side);
        for (float y = plate.getY() + 1; y < plate.getBottom() - 1; y += 1.5f)
        {
            g.setColour (juce::Colours::white.withAlpha (0.006f + rnd.nextFloat() * 0.010f));
            g.drawHorizontalLine ((int) y, plate.getX() + 3, plate.getRight() - 3);
        }
        // bevelled edge: light along the top / left, shade along the bottom / right
        g.setColour (juce::Colours::black.withAlpha (0.6f));
        g.drawRoundedRectangle (plate.reduced (0.5f), 9, 1.2f);
        g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.16f), plate.getX(), plate.getY(), juce::Colours::transparentWhite, plate.getX() + 140, plate.getY() + 260, false));
        g.drawRoundedRectangle (plate.reduced (1.5f), 8, 1.0f);
    }

    // mixer: gloss black between two silver rails
    {
        juce::Rectangle<float> mx (mixX, 0, mixW, designH);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff121214), 0, 0, juce::Colour (0xff060607), 0, designH, false));
        g.fillRect (mx.reduced (0, 2));
        juce::Path sheen;
        sheen.startNewSubPath (mixX + 300, 2); sheen.lineTo (mixX + mixW, 2); sheen.lineTo (mixX + mixW, 260); sheen.lineTo (mixX + 260, designH - 2); sheen.lineTo (mixX + 200, designH - 2);
        sheen.closeSubPath();
        g.setColour (juce::Colours::white.withAlpha (0.03f));
        g.fillPath (sheen);
        for (float x : { mixX, mixX + mixW - 3 })
        {
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff8a8a90), x, 0, juce::Colour (0xff3a3a3f), x + 3, 0, false));
            g.fillRect (x, 2.0f, 3.0f, designH - 4);
        }
        // SOUND COLOR FX band: hatched grey panel
        const juce::Rectangle<float> band (mixX + 4, DY (538), mixW - 8, DY (640) - DY (538));
        g.setColour (juce::Colour (0xff1b1b1e));
        g.fillRect (band);
        g.saveState();
        g.reduceClipRegion (band.toNearestInt());
        g.setColour (juce::Colours::white.withAlpha (0.05f));
        for (float x = band.getX() - band.getHeight(); x < band.getRight(); x += 3.0f)
            g.drawLine (x, band.getBottom(), x + band.getHeight(), band.getY(), 0.6f);
        g.restoreState();
        // SAMPLER / channel number band
        g.setColour (juce::Colour (0xff232327));
        g.fillRect (mixX + 4, DY (645), mixW - 8, DY (672) - DY (645));
        // column rules
        g.setColour (juce::Colour (0xff26262a));
        g.drawVerticalLine ((int) MX (928), DY (95), DY (1040));
        g.drawVerticalLine ((int) MX (1368), DY (95), DY (1150));
    }

    // ---- decks
    for (int side = 0; side < 2; ++side)
    {
        auto T = [&] (float px, float py, const juce::String& s, float size, juce::Colour c, bool bold = true)
        {
            txtC (g, DX (side, px), DY (py), s, size, c, bold);
        };
        auto line = [&] (float px0, float px1, float py) { g.setColour (cPrintDim); g.drawHorizontalLine ((int) DY (py), DX (side, px0), DX (side, px1)); };

        // jog: rubber ring with raised bumps and two rows of grip dots
        const auto jc = jogCentre (side);
        // the jog sits proud of the panel: wide soft shadow, then a dark well around its base
        for (int k = 6; k >= 1; --k)
        {
            g.setColour (juce::Colours::black.withAlpha (0.07f + (6 - k) * 0.035f));
            g.fillEllipse (circ (jc.x + 1.5f, jc.y + 3.0f + k * 1.4f, jogR + k * 2.2f));
        }
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff232327), jc.x - jogR, jc.y - jogR, juce::Colour (0xff0c0c0e), jc.x + jogR, jc.y + jogR, false));
        g.fillEllipse (circ (jc.x, jc.y, jogR));
        const float bumpR = (jogR + jogLedR) * 0.5f + 2;
        for (int k = 0; k < 36; ++k)
        {
            const float a = (k + 0.5f) * juce::MathConstants<float>::twoPi / 36.0f;
            const auto p = jc.getPointOnCircumference (bumpR, a);
            juce::Path bump;
            bump.addRoundedRectangle (-10.5f, -15.0f, 21.0f, 30.0f, 9.5f);
            bump.applyTransform (juce::AffineTransform::rotation (a).translated (p.x, p.y));
            g.setColour (juce::Colours::black.withAlpha (0.45f));
            g.fillPath (bump, juce::AffineTransform::translation (0.6f, 1.8f));
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff36363b), p.x - 9, p.y - 12, juce::Colour (0xff1a1a1d), p.x + 9, p.y + 12, false));
            g.fillPath (bump);
            g.setColour (juce::Colours::white.withAlpha (0.07f));
            g.strokePath (bump, juce::PathStrokeType (0.6f));
        }
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        for (int k = 0; k < 72; ++k)
        {
            const auto p = jc.getPointOnCircumference (jogR - 5.5f, k * juce::MathConstants<float>::twoPi / 72.0f);
            g.fillEllipse (circ (p.x, p.y, 0.9f));
        }
        {
            // rim bevel: highlight top-left, shade bottom-right
            const float pi = juce::MathConstants<float>::pi;
            juce::Path hi, lo;
            hi.addCentredArc (jc.x, jc.y, jogR - 0.8f, jogR - 0.8f, 0, -pi * 0.75f, pi * 0.15f, true);
            lo.addCentredArc (jc.x, jc.y, jogR - 0.8f, jogR - 0.8f, 0, pi * 0.25f, pi * 1.15f, true);
            g.setColour (juce::Colours::white.withAlpha (0.14f)); g.strokePath (hi, juce::PathStrokeType (1.4f));
            g.setColour (juce::Colours::black.withAlpha (0.6f)); g.strokePath (lo, juce::PathStrokeType (1.6f));
            // inner edge where the rubber meets the platter: a step down
            g.setColour (juce::Colours::black.withAlpha (0.7f));
            g.drawEllipse (circ (jc.x, jc.y + 1.0f, jogLedR + 3.0f), 2.5f);
        }

        // printed around the jog: GRID ADJUST / SLIDE (SHIFT + top / ring), - REV and + FWD
        arcText (g, jc, jogR + 5, -0.80f, "GRID ADJUST / SLIDE", 6.5f, cPrintDim);
        {
            const float pi = juce::MathConstants<float>::pi;
            juce::Path a1, a2;
            a1.addCentredArc (jc.x, jc.y, jogR + 7, jogR + 7, 0, pi * 1.05f, pi * 1.17f, true);
            a2.addCentredArc (jc.x, jc.y, jogR + 7, jogR + 7, 0, pi * 0.95f, pi * 0.83f, true);
            g.setColour (cPrintDim);
            for (auto* p : { &a1, &a2 })
            {
                g.strokePath (*p, juce::PathStrokeType (0.9f));
                juce::Path head; head.addArrow ({ p->getPointAlongPath (p->getLength() - 6.0f), p->getPointAlongPath (p->getLength()) }, 0.0f, 5.0f, 6.0f);
                g.fillPath (head);
            }
            T (300, 812, juce::String::fromUTF8 ("\xe2\x88\x92"), 9, cPrint); T (300, 830, "REV", 7, cPrint);
            T (584, 812, "+", 9, cPrint); T (584, 830, "FWD", 7, cPrint);
        }

        T (120, 101, juce::String::fromUTF8 ("IN \xc2\xb7 1/2X"), 7.5f, cPrint);
        T (198, 101, juce::String::fromUTF8 ("OUT \xc2\xb7 2X"), 7.5f, cPrint);
        T (120, 174, "IN ADJUST", 6, cPrintDim);
        T (198, 174, "OUT ADJUST / RELOOP", 6, cPrintDim);
        T (300, 162, "ACTIVE LOOP", 6, cPrintDim);
        T (560, 162, "SET 1.1", 6, cPrintDim);
        T (623, 162, "VINYL", 6, cPrintDim);
        T (735, 186, "PUSH: LOAD", 6.5f, cPrint);
        T (135, 242, "REVERSE", 6, cPrintDim);
        T (705, 243, "LIBRARY", 6, cPrintDim);
        T (763, 243, "BIG LIST", 6, cPrintDim);
        T (120, 264, "DECK", 7.5f, cPrint); T (120, 278, "SELECT", 7.5f, cPrint);
        T (763, 268, "JOG ADJUST", 7.5f, cPrint);
        T (743, 340, "LIGHT", 5.5f, cPrintDim); T (785, 340, "HEAVY", 5.5f, cPrintDim);
        T (113, 674, "SHIFT", 7, cPrint);
        T (118, 724, "CUE / LOOP", 6.5f, cPrint);
        {
            const juce::Rectangle<float> del (DX (side, 150), DY (724) - 4.5f, 16, 9);
            g.setColour (cPrintDim); g.fillRoundedRectangle (del, 1.5f);
            txt (g, del.getX(), del.getY(), del.getWidth(), del.getHeight(), "DEL", 5.5f, juce::Colours::black);
        }
        T (158, 779, "SEARCH", 7, cPrint);
        T (158, 840, "CUE/LOOP CALL", 6, cPrintDim);
        T (773, 722, "MASTER", 6, cPrintDim);
        T (160, 996, "PLAY/PAUSE", 7, cPrint);

        T (395, 862, "PAD MODE", 7.5f, cPrint);
        line (258, 355, 862); line (435, 532, 862);
        T (590, 862, "PAGE", 7.5f, cPrint);
        line (552, 568, 862); line (612, 628, 862);
        {
            const char* sub[] { "KEYBOARD", "PAD FX 2", "BEAT LOOP", "KEY SHIFT" };
            const float xs[] { 290, 360, 430, 500 };
            for (int k = 0; k < 4; ++k)
            {
                const juce::Rectangle<float> r (DX (side, xs[k]) - 64 * K * 0.5f, DY (907) - 4.5f, 64 * K, 9);
                g.setColour (juce::Colour (0xff4a4a50)); g.fillRoundedRectangle (r, 1.5f);
                txt (g, r.getX(), r.getY(), r.getWidth(), r.getHeight(), sub[k], 5.5f, juce::Colours::white);
            }
            const juce::Rectangle<float> r (DX (side, 590) - 26, DY (906) - 4.5f, 52, 9);
            g.setColour (juce::Colour (0xff4a4a50)); g.fillRoundedRectangle (r, 1.5f);
            txt (g, r.getX(), r.getY(), r.getWidth(), r.getHeight(), juce::String::fromUTF8 ("\xe2\x97\x80 SAMPLER BANK \xe2\x96\xb6"), 5.5f, juce::Colours::white);
            const juce::Rectangle<float> tr (DX (side, 676) - 22, DY (911) - 4.5f, 44, 9);
            g.setColour (juce::Colour (0xff4a4a50)); g.fillRoundedRectangle (tr, 1.5f);
            txt (g, tr.getX(), tr.getY(), tr.getWidth(), tr.getHeight(), "TEMPO RANGE", 5.5f, juce::Colours::white);
        }

        // tempo: frame, slot, scale
        {
            const juce::Rectangle<float> fr (DX (side, 712), DY (733), 62 * K + 14, DY (1118) - DY (733));
            recess (g, fr, 4);
            g.setColour (juce::Colour (0xff0d0d0f)); g.fillRoundedRectangle (fr.reduced (1.5f), 3);
            g.setColour (juce::Colour (0xff4a4a50)); g.drawRoundedRectangle (fr.reduced (0.5f), 4, 1.0f);
            const float sx = DX (side, 750);
            recess (g, { sx - 2.5f, DY (770), 5, DY (1075) - DY (770) }, 2.5f);
            g.setColour (cPrintDim);
            for (int k = 0; k <= 16; ++k)
            {
                const float y = DY (770) + 11.0f + k * ((DY (1075) - DY (770) - 22.0f) / 16.0f);
                g.drawHorizontalLine ((int) y, DX (side, 717), DX (side, k == 8 ? 731.0f : 725.0f));
            }
            g.setColour (cGreen.withAlpha (0.8f));
            g.fillEllipse (circ (DX (side, 721), DY (922), 1.6f));
            T (750, 1102, "TEMPO", 7, cPrint);
        }
    }

    // ---- mixer prints
    {
        auto T = [&] (float px, float py, const juce::String& s, float size, juce::Colour c, bool bold = true) { txtC (g, MX (px), DY (py), s, size, c, bold); };
        auto range = [&] (float px, float py, const char* lo, const char* hi)
        {
            T (px - 21, py, juce::String::fromUTF8 (lo), 5.5f, cPrintDim);
            T (px + 21, py, juce::String::fromUTF8 (hi), 5.5f, cPrintDim);
        };
        const char* inf = "\xe2\x88\x92\xe2\x88\x9e";
        txt (g, MX (1040), DY (90), MX (1260) - MX (1040), 18, "VEGA PRODUCTIONS", 11.5f, Theme::gold);

        // MIC column
        T (micPx, 103, "MIC", 8.5f, cPrint);
        T (micPx, 129, "OFF  ON  TALKOVER", 5.5f, cPrintDim);
        T (micPx, 169, "MIC 1", 7, cPrint); T (micPx, 254, "MIC 2", 7, cPrint);
        T (micPx + 44, 290, "LEVEL", 5.5f, cPrintDim);
        range (micPx, 245, inf, "0"); range (micPx, 330, inf, "0");
        T (micPx, 344, "HI", 7, cPrint); T (micPx, 436, "LOW", 7, cPrint);
        range (micPx, 418, "-12", "+12"); range (micPx, 512, "-12", "+12");
        T (micPx + 44, 440, "EQ", 6, cPrintDim);
        T (micPx, 588, "SOUND COLOR FX", 6.5f, cPrint);
        T (micPx, 658, "SAMPLER", 8, cPrint);
        T (micPx, 714, "SAMPLER VOL", 6.5f, cPrint);
        range (micPx, 793, inf, "0");
        {
            const juce::Rectangle<float> hb (MX (micPx) - 34, DY (812) - 6, 68, 12);
            g.setColour (juce::Colour (0xff2a2a2e)); g.fillRect (hb);
            txt (g, hb.getX(), hb.getY(), hb.getWidth(), hb.getHeight(), "HEADPHONES", 7, cPrint);
        }
        T (micPx, 822, "MIXING", 6.5f, cPrint);
        range (micPx, 903, "CUE", "MASTER");
        T (micPx, 920, "LEVEL", 6.5f, cPrint);
        range (micPx, 993, inf, "0");
        T (micPx, 1076, "PERFORMANCE", 6.5f, cPrint);
        T (micPx, 1089, "DJ CONTROLLER", 6.5f, cPrint);
        T (micPx, 1110, "VEGA DJ-4", 12, Theme::text);

        // channel strips
        for (int s = 0; s < 4; ++s)
        {
            const float px = stripPx[s];
            T (px, 129, "USB A  LINE  USB B", 5.5f, cPrintDim);
            T (px, 169, "TRIM", 7, cPrint); range (px, 245, inf, "+9");
            T (px, 254, "HI", 7, cPrint); range (px, 330, "-26", "+6");
            T (px, 344, "MID", 7, cPrint); range (px, 418, "-26", "+6");
            T (px, 436, "LOW", 7, cPrint); range (px, 512, "-26", "+6");
            T (px + 44, 398, "EQ", 6, cPrintDim);
            T (px, 538, "COLOR", 7, cPrint);
            range (px, 624, "LOW", "HI");
            T (px, 659, juce::String (stripChannel[s] + 1), 14, Theme::text);
            T (px, 717, "PART ISO", 5.5f, cPrintDim);
            // fader slot + scale 10 .. 0
            const float cx = MX (px);
            recess (g, { cx - 2.5f, DY (760), 5, DY (910) - DY (760) }, 2.5f);
            for (int k = 0; k <= 10; ++k)
            {
                const float y = DY (752) + 11 + k * ((DY (918) - DY (752) - 22) / 10.0f);
                g.setColour (cPrintDim);
                g.drawHorizontalLine ((int) y, cx + 21, cx + 25);
                txt (g, cx + 26, y - 4, 12, 8, juce::String (10 - k), 5.5f, cPrintDim, juce::Justification::centredLeft);
            }
            T (px, 934, "A   THRU   B", 5.5f, cPrintDim);
            // meter well
            const auto m = meterRect (s);
            recess (g, m.expanded (1.0f), 1);
        }
        txt (g, MX (930), DY (1009) - 5, MX (1368) - MX (930), 10, "CROSS FADER ASSIGN", 6.5f, cPrint);
        g.setColour (cPrintDim);
        g.drawHorizontalLine ((int) DY (1009), MX (935), MX (1105)); g.drawHorizontalLine ((int) DY (1009), MX (1235), MX (1362));

        // crossfader slot
        T (1028, 1095, "A", 11, cPrint); T (1312, 1095, "B", 11, cPrint);
        recess (g, { MX (1058), DY (1095) - 2.5f, MX (1282) - MX (1058), 5 }, 2.5f);
        g.setColour (cPrintDim);
        for (int k = 0; k <= 10; ++k)
        {
            const float x = MX (1060) + k * (MX (1280) - MX (1060)) / 10.0f;
            g.drawVerticalLine ((int) x, DY (1095) - 13, DY (1095) - 9);
        }
        T (1170, 1132, "CROSSFADER", 6, cPrintDim);

        // master column
        T (mstPx, 103, "MASTER", 8.5f, cPrint);
        T (mstPx - 51, 129, "L    R", 5.5f, cPrintDim);
        T (mstPx, 169, "MASTER LEVEL", 6.5f, cPrint); range (mstPx, 245, inf, "0");
        T (mstPx, 254, "BOOTH MONITOR", 6.5f, cPrint); range (mstPx, 330, inf, "0");
        T (mstPx, 368, "MASTER CUE", 6.5f, cPrint);
        for (int k = 4; k < 6; ++k) recess (g, meterRect (k).expanded (1.0f), 1);
        T (mstPx, 658, "BEAT FX", 8, cPrint);
        T (mstPx, 718, "BEAT", 6, cPrintDim);
        T (mstPx, 734, "FX SELECT", 6.5f, cPrint);
        T (mstPx, 824, "CH SELECT", 6.5f, cPrint);
        T (mstPx, 938, "LEVEL/DEPTH", 6.5f, cPrint);
        T (mstPx, 1117, "ON/OFF", 6.5f, cPrint);
        T (mstPx, 1132, "SHIFT: RELEASE FX", 5.5f, cPrintDim);
        recess (g, meterRect (6).expanded (1.0f), 1);
    }
}

// =====================================================================  controls
namespace
{
    /** Soft shadow cast down onto the panel (light from above, a little to the left). */
    void castShadow (juce::Graphics& g, juce::Rectangle<float> r, bool ellipse, float corner, float depth)
    {
        for (int k = 4; k >= 1; --k)
        {
            const auto e = r.expanded ((float) k * 0.9f).translated (depth * 0.15f, depth * (0.35f + 0.16f * (float) k));
            g.setColour (juce::Colours::black.withAlpha (0.11f + (4 - k) * 0.05f));
            if (ellipse) g.fillEllipse (e); else g.fillRoundedRectangle (e, corner + (float) k);
        }
    }

    /** A recessed slot (fader track, meter well): dark inside, shadow along the top edge, light catch along the bottom. */
    void recess (juce::Graphics& g, juce::Rectangle<float> r, float corner)
    {
        g.setColour (juce::Colour (0xff020203));
        g.fillRoundedRectangle (r, corner);
        g.setGradientFill (juce::ColourGradient (juce::Colours::black.withAlpha (0.8f), 0, r.getY(), juce::Colours::transparentBlack, 0, r.getY() + juce::jmin (6.0f, r.getHeight() * 0.5f), false));
        g.fillRoundedRectangle (r, corner);
        g.setColour (juce::Colours::white.withAlpha (0.09f));
        g.drawLine (r.getX() + corner, r.getBottom() + 0.5f, r.getRight() - corner, r.getBottom() + 0.5f, 0.8f);
    }

    void drawKnobBody (juce::Graphics& g, juce::Rectangle<float> r, float v, bool bipolar, bool over, juce::Colour pointer, bool scaleDots = true)
    {
        const auto c = r.getCentre();
        const float rad = r.getWidth() * 0.5f;
        const float a0 = -juce::MathConstants<float>::pi * 0.75f, a1 = juce::MathConstants<float>::pi * 0.75f;
        if (scaleDots)
        {
            g.setColour (cPrintDim);
            for (int k = 0; k <= 10; ++k)
            {
                const float a = a0 + (a1 - a0) * k / 10.0f;
                const auto p = c.getPointOnCircumference (rad + 5.0f, a);
                const float d = (k == 0 || k == 10 || (bipolar && k == 5)) ? 1.7f : 1.0f;
                g.fillEllipse (p.x - d, p.y - d, d * 2, d * 2);
            }
        }
        castShadow (g, r, true, 0, rad * 0.35f + 2.0f);
        // knurled skirt
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff3c3c42), c.x, c.y - rad, juce::Colour (0xff0f0f11), c.x, c.y + rad, false));
        g.fillEllipse (r);
        g.setColour (juce::Colour (0xff09090a));
        for (int k = 0; k < 24; ++k)
        {
            const float a = k * juce::MathConstants<float>::twoPi / 24.0f;
            g.drawLine (juce::Line<float> (c.getPointOnCircumference (rad * 0.82f, a), c.getPointOnCircumference (rad, a)), 0.8f);
        }
        // cap
        const auto cap = r.reduced (rad * 0.2f);
        g.setGradientFill (juce::ColourGradient (over ? juce::Colour (0xff4a4a52) : juce::Colour (0xff36363c), c.x, cap.getY(), juce::Colour (0xff141416), c.x, cap.getBottom(), false));
        g.fillEllipse (cap);
        g.setColour (juce::Colours::white.withAlpha (0.08f));
        g.drawEllipse (cap, 0.8f);
        // specular highlight (top left) and a darker lower rim
        g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.16f), c.x - rad * 0.35f, c.y - rad * 0.5f,
                                                 juce::Colours::transparentWhite, c.x, c.y, true));
        g.fillEllipse (cap.reduced (rad * 0.05f));
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        { juce::Path rim; rim.addCentredArc (c.x, c.y, rad - 0.5f, rad - 0.5f, 0, juce::MathConstants<float>::pi * 0.6f, juce::MathConstants<float>::pi * 1.4f, true); g.strokePath (rim, juce::PathStrokeType (1.2f)); }
        const float a = a0 + (a1 - a0) * juce::jlimit (0.0f, 1.0f, v);
        g.setColour (pointer);
        g.drawLine (juce::Line<float> (c.getPointOnCircumference (rad * 0.18f, a), c.getPointOnCircumference (rad * 0.92f, a)), juce::jmax (1.6f, rad * 0.12f));
    }

    void glow (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c, float corner, bool ellipse)
    {
        for (int k = 3; k >= 1; --k)
        {
            g.setColour (c.withAlpha (0.07f * (4 - k)));
            const auto e = r.expanded ((float) k * 2.0f);
            if (ellipse) g.fillEllipse (e); else g.fillRoundedRectangle (e, corner + k * 2.0f);
        }
    }
}

void ControllerSkin::drawCtl (juce::Graphics& g, const Ctl& c, bool over, bool down)
{
    const bool lit = c.lit ? c.lit() : false;
    const juce::Colour lc = c.litCol ? c.litCol() : c.col;
    switch (c.kind)
    {
        case Kind::button:
        {
            auto r = c.r;
            const juce::String label = c.text ? c.text() : c.label;
            if (down) r = r.translated (0, 1.0f);
            else castShadow (g, r, false, 3, 2.5f);
            if (lit) glow (g, r, lc, 3, false);
            g.setGradientFill (juce::ColourGradient (down ? juce::Colour (0xff0b0b0d) : juce::Colour (0xff26262b), 0, r.getY(),
                                                     down ? juce::Colour (0xff060607) : juce::Colour (0xff0f0f11), 0, r.getBottom(), false));
            g.fillRoundedRectangle (r, 3);
            if (! down)
            {
                g.setColour (juce::Colours::white.withAlpha (0.10f));
                g.drawLine (r.getX() + 3, r.getY() + 0.8f, r.getRight() - 3, r.getY() + 0.8f, 0.8f);
            }
            const bool coloured = c.col != Theme::text && c.col != cPrintDim;
            g.setColour (lit ? lc : over ? juce::Colour (0xff7a7a82) : coloured ? c.col.withMultipliedAlpha (0.55f) : juce::Colour (0xff4a4a50));
            g.drawRoundedRectangle (r.reduced (0.5f), 3, lit ? 1.5f : 1.1f);
            float fs = juce::jlimit (5.5f, 9.0f, r.getHeight() * (label.containsChar ('\n') ? 0.36f : 0.55f));
            {
                float widest = 0;
                for (auto& line : juce::StringArray::fromLines (label)) widest = juce::jmax (widest, juce::GlyphArrangement::getStringWidth (Theme::ui (fs, true), line));
                if (widest > r.getWidth() - 5) fs = juce::jmax (5.0f, fs * (r.getWidth() - 5) / widest);
            }
            const bool printOnly = c.col == cPrintDim && ! lit;
            txt (g, r.getX() + 1, r.getY(), r.getWidth() - 2, r.getHeight(), label, fs,
                 lit ? lc.brighter (0.3f) : printOnly ? cPrintDim : lc.withMultipliedAlpha (lc == Theme::text ? 0.8f : 0.6f));
            break;
        }
        case Kind::round:
        {
            const auto r = c.r;
            const auto ctr = r.getCentre();
            const float rad = r.getWidth() * 0.5f;
            const juce::String label = c.text ? c.text() : c.label;
            const bool ringStyle = rad > 16;      // cue / play / FX ON: lit ring
            if (lit) glow (g, r, lc, 0, true);
            if (! down) castShadow (g, r, true, 0, rad * 0.2f + 2.0f);
            if (c.solid)                          // LOOP IN / OUT: the whole cap glows
            {
                g.setGradientFill (juce::ColourGradient (lit ? lc.brighter (0.5f) : lc.darker (0.35f), ctr.x - rad * 0.3f, ctr.y - rad * 0.4f,
                                                         lit ? lc.darker (0.2f) : lc.darker (0.9f), ctr.x + rad, ctr.y + rad, true));
                g.fillEllipse (r);
                g.setColour (down ? juce::Colours::black.withAlpha (0.3f) : (over ? juce::Colours::white.withAlpha (0.25f) : juce::Colours::black.withAlpha (0.35f)));
                g.drawEllipse (r.reduced (0.6f), 1.2f);
            }
            else if (ringStyle)
            {
                g.setColour (lit ? lc : lc.withMultipliedAlpha (0.35f));
                g.fillEllipse (r);
                const auto in = r.reduced (rad * (c.label == "CUE" || c.label == "PLAY" ? 0.16f : 0.12f));
                g.setGradientFill (juce::ColourGradient (down ? juce::Colour (0xff111113) : juce::Colour (0xff2a2a2f), ctr.x, in.getY(), juce::Colour (0xff0c0c0e), ctr.x, in.getBottom(), false));
                g.fillEllipse (in);
                if (c.label == "PLAY")
                {
                    juce::Path tri;
                    const float s = rad * 0.34f;
                    tri.addTriangle (ctr.x - s * 1.25f, ctr.y - s, ctr.x - s * 1.25f, ctr.y + s, ctr.x + s * 0.2f, ctr.y);
                    g.setColour (lit ? lc : lc.withMultipliedAlpha (0.6f));
                    g.fillPath (tri);
                    g.fillRect (ctr.x + s * 0.45f, ctr.y - s, s * 0.28f, s * 2);
                    g.fillRect (ctr.x + s * 0.95f, ctr.y - s, s * 0.28f, s * 2);
                }
                else if (label.isNotEmpty())
                    txtC (g, ctr.x, ctr.y, label, juce::jmin (13.0f, rad * 0.45f), lit ? lc.brighter (0.3f) : lc.withMultipliedAlpha (0.7f));
            }
            else
            {
                g.setGradientFill (juce::ColourGradient (down ? juce::Colour (0xff101012) : (lit ? lc.withAlpha (0.35f) : juce::Colour (0xff2c2c31)), ctr.x, r.getY(), juce::Colour (0xff0e0e10), ctr.x, r.getBottom(), false));
                g.fillEllipse (r);
                g.setColour (lit ? lc : (over ? juce::Colour (0xff70707a) : juce::Colour (0xff44444a)));
                g.drawEllipse (r.reduced (0.5f), lit ? 1.6f : 1.0f);
                if (label == "<<" || label == ">>")   // SEARCH: double arrow
                {
                    const float s = rad * 0.3f, dir = label == ">>" ? 1.0f : -1.0f;
                    juce::Path p;
                    for (float o : { -s * 0.9f, s * 0.9f })
                        p.addTriangle (ctr.x + o - dir * s, ctr.y - s, ctr.x + o - dir * s, ctr.y + s, ctr.x + o + dir * s * 0.8f, ctr.y);
                    g.setColour (cPrint);
                    g.fillPath (p);
                }
                else if (label.isNotEmpty())
                    txtC (g, ctr.x, ctr.y, label, juce::jlimit (6.0f, 10.0f, rad * (label.length() > 2 ? 0.5f : 0.8f)), lit ? lc.brighter (0.4f) : cPrint);
            }
            break;
        }
        case Kind::pad:
        {
            const auto r = c.r;
            const juce::Colour pc = lc;
            const bool has = pc.getAlpha() > 0 && pc != juce::Colour();
            const bool bright = down;
            castShadow (g, r, false, 5, bright ? 1.5f : 4.0f);
            if (has && bright) glow (g, r, pc, 5, false);
            g.setColour (has ? pc.withMultipliedAlpha (bright ? 1.0f : 0.85f) : juce::Colour (0xff2c2c31));
            g.fillRoundedRectangle (r, 5);
            const auto in = r.reduced (3.0f);
            g.setGradientFill (juce::ColourGradient (bright && has ? pc.withAlpha (0.55f) : juce::Colour (0xff1d1d21), in.getX(), in.getY(),
                                                     juce::Colour (0xff09090a), in.getRight(), in.getBottom(), false));
            g.fillRoundedRectangle (in, 3.5f);
            g.setColour (juce::Colours::white.withAlpha (bright ? 0.05f : 0.11f));   // top bevel catches the light
            g.drawLine (in.getX() + 3, in.getY() + 0.7f, in.getRight() - 3, in.getY() + 0.7f, 1.0f);
            g.setColour (juce::Colours::black.withAlpha (0.5f));
            g.drawLine (in.getX() + 3, in.getBottom() - 0.5f, in.getRight() - 3, in.getBottom() - 0.5f, 1.0f);
            const auto t = c.text ? c.text() : juce::String();
            if (t.isNotEmpty())
                txt (g, in.getX() + 2, in.getBottom() - 15, in.getWidth() - 4, 13, t, t.length() > 6 ? 6.5f : 8.0f,
                     has ? pc.brighter (0.4f) : cPrintDim);
            break;
        }
        case Kind::knob:
            drawKnobBody (g, c.r, c.get ? c.get() : 0.0f, c.bipolar, over || down, c.litCol ? c.litCol() : juce::Colours::white);
            break;
        case Kind::steps:
        {
            const int n = juce::jmax (1, c.steps);
            const float v = c.get ? c.get() / (float) juce::jmax (1, n - 1) : 0.0f;
            drawKnobBody (g, c.r, v, false, over || down, juce::Colours::white, false);
            // position marks + names
            const auto ctr = c.r.getCentre();
            const float rad = c.r.getWidth() * 0.5f;
            const float a0 = -juce::MathConstants<float>::pi * 0.75f, a1 = juce::MathConstants<float>::pi * 0.75f;
            for (int k = 0; k < n; ++k)
            {
                const float a = a0 + (a1 - a0) * k / (float) juce::jmax (1, n - 1);
                const bool sel = (int) (c.get ? c.get() : -1) == k;
                const auto p = ctr.getPointOnCircumference (rad + 5, a);
                g.setColour (sel ? cBlue : cPrintDim);
                g.fillEllipse (p.x - 1.3f, p.y - 1.3f, 2.6f, 2.6f);
                if (! c.stepNames.isEmpty())
                {
                    const auto tp = ctr.getPointOnCircumference (rad + 14, a);
                    txtC (g, tp.x, tp.y, c.stepNames[k], 6.0f, sel ? cBlue.brighter (0.4f) : cPrintDim);
                }
            }
            break;
        }
        case Kind::selector:
        {
            const auto ctr = c.r.getCentre();
            const float rad = c.r.getWidth() * 0.5f;
            castShadow (g, c.r, true, 0, 9.0f);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff3a3a40), ctr.x, ctr.y - rad, juce::Colour (0xff0c0c0e), ctr.x, ctr.y + rad, false));
            g.fillEllipse (c.r);
            g.setColour (juce::Colour (0xff070708));
            for (int k = 0; k < 40; ++k)
            {
                const float a = browseTurn + k * juce::MathConstants<float>::twoPi / 40.0f;
                g.drawLine (juce::Line<float> (ctr.getPointOnCircumference (rad * 0.8f, a), ctr.getPointOnCircumference (rad, a)), 1.1f);
            }
            g.setGradientFill (juce::ColourGradient (over || down ? juce::Colour (0xff4a4a52) : juce::Colour (0xff2e2e34), ctr.x, ctr.y - rad * 0.7f, juce::Colour (0xff121214), ctr.x, ctr.y + rad * 0.7f, false));
            g.fillEllipse (c.r.reduced (rad * 0.25f));
            break;
        }
        case Kind::vfader: case Kind::tempo:
        {
            const float v = c.get ? c.get() : 0.0f;
            const float capH = 22.0f;
            const float y = c.r.getBottom() - capH * 0.5f - v * (c.r.getHeight() - capH);
            auto cap = juce::Rectangle<float> (c.r.getX(), y - capH * 0.5f, c.r.getWidth(), capH);
            castShadow (g, cap, false, 3, 5.0f);
            g.setGradientFill (juce::ColourGradient (over || down ? juce::Colour (0xff5a5a62) : juce::Colour (0xff45454c), cap.getX(), cap.getY(), juce::Colour (0xff17171a), cap.getX(), cap.getBottom(), false));
            g.fillRoundedRectangle (cap, 3);
            g.setColour (juce::Colours::white.withAlpha (0.18f));
            g.drawLine (cap.getX() + 2, cap.getY() + 0.7f, cap.getRight() - 2, cap.getY() + 0.7f, 1.0f);
            g.setColour (juce::Colours::black.withAlpha (0.6f));
            for (int k = -2; k <= 2; ++k) if (k != 0) g.drawHorizontalLine ((int) (cap.getCentreY() + k * 3.5f), cap.getX() + 4, cap.getRight() - 4);
            g.setColour (juce::Colours::white);
            g.fillRect (cap.getX() + 3, cap.getCentreY() - 1.0f, cap.getWidth() - 6, 2.0f);
            if (c.kind == Kind::tempo && c.side >= 0)
            {
                const auto& d = deck (c.side);
                static const char* rn[] { "6%", "10%", "16%", "WIDE" };
                const double pct = d.tempo.load() * Deck::rangeFor (d.tempoRange.load()) * 100.0;
                txt (g, c.r.getX() - 14, c.r.getY() - 16, c.r.getWidth() + 28, 10,
                     (pct >= 0 ? "+" : "") + juce::String (pct, 1) + "%  " + rn[juce::jlimit (0, 3, d.tempoRange.load())], 6.5f, d.sync.load() ? cBlue : cPrint);
            }
            break;
        }
        case Kind::xfader:
        {
            const float v = c.get ? c.get() : 0.5f;
            const float capW = 22.0f;
            const float x = c.r.getX() + capW * 0.5f + v * (c.r.getWidth() - capW);
            auto cap = juce::Rectangle<float> (x - capW * 0.5f, c.r.getY(), capW, c.r.getHeight());
            castShadow (g, cap, false, 3, 5.0f);
            g.setGradientFill (juce::ColourGradient (over || down ? juce::Colour (0xff5a5a62) : juce::Colour (0xff45454c), cap.getX(), cap.getY(), juce::Colour (0xff17171a), cap.getX(), cap.getBottom(), false));
            g.fillRoundedRectangle (cap, 3);
            g.setColour (juce::Colours::white.withAlpha (0.18f));
            g.drawLine (cap.getX() + 2, cap.getY() + 0.7f, cap.getRight() - 2, cap.getY() + 0.7f, 1.0f);
            g.setColour (juce::Colours::white);
            g.fillRect (cap.getCentreX() - 1.0f, cap.getY() + 3, 2.0f, cap.getHeight() - 6);
            break;
        }
        case Kind::sw3:
        {
            const int pos = (int) (c.get ? c.get() : 0.0f);
            recess (g, c.r, 3);
            const float seg = c.r.getWidth() / 3.0f;
            auto lever = juce::Rectangle<float> (c.r.getX() + seg * pos + 2, c.r.getY() + 2, seg - 4, c.r.getHeight() - 4);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff6a6a72), lever.getX(), lever.getY(), juce::Colour (0xff2a2a2f), lever.getX(), lever.getBottom(), false));
            g.fillRoundedRectangle (lever, 2);
            if (c.label == "MIC" && pos > 0)
            {
                g.setColour (Theme::red);
                g.fillEllipse (c.r.getX() - 8, c.r.getCentreY() - 2.5f, 5, 5);
            }
            if (c.label == "MIC" || c.label == "XF")
                for (int k = 0; k < 3; ++k)
                    txt (g, c.r.getX() + seg * k, c.r.getY(), seg, c.r.getHeight(), c.stepNames[k], 5.5f, k == pos ? juce::Colours::black : cPrintDim);
            break;
        }
        case Kind::ring:
        {
            const auto ctr = c.r.getCentre();
            const float rad = c.r.getWidth() * 0.5f;
            const int sel = engine.beatStem.load();
            struct Seg { int stem; float a0, a1; juce::Colour col; const char* name; };
            const float pi = juce::MathConstants<float>::pi;
            for (auto s : { Seg { Deck::vocal, -pi * 0.25f, pi * 0.25f, cVocal, "VOCAL" }, Seg { Deck::inst, pi * 0.27f, pi * 0.98f, cInst, "INST" },
                            Seg { Deck::drums, pi * 1.02f, pi * 1.73f, cDrums, "DRUMS" } })
            {
                juce::Path p;
                p.addCentredArc (ctr.x, ctr.y, rad - 6, rad - 6, 0, s.a0, s.a1, true);
                const bool on = sel == s.stem;
                g.setColour (on ? s.col : s.col.withMultipliedAlpha (0.4f));
                g.strokePath (p, juce::PathStrokeType (on ? 10.0f : 8.0f));
                const auto tp = ctr.getPointOnCircumference (rad - 6, (s.a0 + s.a1) * 0.5f);
                g.saveState();
                g.addTransform (juce::AffineTransform::rotation ((s.a0 + s.a1) * 0.5f, tp.x, tp.y));
                txtC (g, tp.x, tp.y, s.name, 5.5f, on ? juce::Colours::black : juce::Colours::white.withAlpha (0.8f));
                g.restoreState();
            }
            g.setColour (sel < 0 ? juce::Colour (0xff3a3a40) : juce::Colour (0xff1a1a1d));
            g.fillEllipse (circ (ctr.x, ctr.y, rad * 0.42f));
            g.setColour (sel < 0 ? juce::Colours::white : cPrintDim);
            g.drawEllipse (circ (ctr.x, ctr.y, rad * 0.42f), 1.2f);
            txtC (g, ctr.x, ctr.y, "ALL", 6.5f, sel < 0 ? juce::Colours::white : cPrintDim);
            break;
        }
        case Kind::jog:
            drawJog (g, c);
            break;
    }
}

void ControllerSkin::drawJog (juce::Graphics& g, const Ctl& c)
{
    const auto ctr = c.r.getCentre();
    const auto& d = deck (c.side);
    const int di = deckOf (c.side);
    const auto col = Theme::deck (di);
    const auto t = d.track();
    const bool touched = d.jogTouch.load();

    const double shown = shownPos[(size_t) di];
    const float rot = (float) std::fmod (shown * (100.0 / 3.0 / 60.0) * juce::MathConstants<double>::twoPi, juce::MathConstants<double>::twoPi);
    const float R = 100.0f;                     // the screen is drawn at radius 100 and scaled to jogDispR
    const auto disp = circ (ctr.x, ctr.y, R);

    // platter, silver edge and the screen's bezel only change with the deck / touch / sync state: drawn once into an image
    const float px = scale * juce::jmax (1.0f, staticScale);
    const float RR = jogLedR + 3;
    const auto layerArea = circ (ctr.x, ctr.y, RR);
    const juce::uint64 key = (juce::uint64) di | ((juce::uint64) touched << 3) | ((juce::uint64) d.sync.load() << 4) | ((juce::uint64) d.syncMaster.load() << 5)
                             | ((juce::uint64) std::lround (px * 1000.0f) << 8);
    auto& layer = jogLayer[(size_t) c.side];
    if (! layer.isValid() || jogLayerKey[(size_t) c.side] != key)
    {
        jogLayerKey[(size_t) c.side] = key;
        const int size = juce::jmax (8, (int) std::ceil (RR * 2 * px));
        layer = juce::Image (juce::Image::ARGB, size, size, true);
        juce::Graphics lg (layer);
        lg.addTransform (juce::AffineTransform::translation (-(ctr.x - RR), -(ctr.y - RR)).scaled (px));
        // silver platter edge (glows in the deck colour while touched)
        lg.setGradientFill (juce::ColourGradient (juce::Colour (0xffe4e4ea), ctr.x - jogLedR, ctr.y - jogLedR, juce::Colour (0xff5a5a62), ctr.x + jogLedR, ctr.y + jogLedR, false));
        lg.fillEllipse (circ (ctr.x, ctr.y, jogLedR + 1.5f));
        if (touched) { lg.setColour (col.withAlpha (0.75f)); lg.drawEllipse (circ (ctr.x, ctr.y, jogLedR), 3.0f); }
        // black platter with a soft sheen
        lg.setGradientFill (juce::ColourGradient (juce::Colour (0xff202024), ctr.x - 90, ctr.y - 130, juce::Colour (0xff050506), ctr.x + 90, ctr.y + 130, false));
        lg.fillEllipse (circ (ctr.x, ctr.y, jogLedR - 2.0f));
        lg.setColour (juce::Colours::white.withAlpha (0.025f));
        for (int k = 0; k < 6; ++k) lg.drawEllipse (circ (ctr.x, ctr.y, jogDispR + 22 + k * 11.0f), 0.7f);
        // the screen's bezel, at screen scale: DECK, deck numbers, SYNC / BEAT SYNC / MASTER
        lg.addTransform (juce::AffineTransform::scale (dispK, dispK, ctr.x, ctr.y));
        lg.setGradientFill (juce::ColourGradient (juce::Colour (0xff6a6a72), ctr.x, ctr.y - R - 16, juce::Colour (0xff1a1a1d), ctr.x, ctr.y + R + 16, false));
        lg.fillEllipse (disp.expanded (16));
        lg.setColour (juce::Colour (0xff0b0b0d));
        lg.fillEllipse (disp.expanded (14));
        lg.setColour (juce::Colours::black);
        lg.fillEllipse (disp);
        const int other = di < 2 ? di + 2 : di - 2;
        txtC (lg, ctr.x, ctr.y - R - 7, "DECK", 7.0f, cPrint);
        const auto pl = ctr.getPointOnCircumference (R + 7, -0.5f), pr = ctr.getPointOnCircumference (R + 7, 0.5f);
        txtC (lg, pl.x, pl.y, juce::String (other + 1), 9.0f, cPrintDim);
        txtC (lg, pr.x, pr.y, juce::String (di + 1), 10.0f, col);
        auto arcLabel = [&] (const juce::String& s, float angle, juce::Colour tc)
        {
            const auto p = ctr.getPointOnCircumference (R + 7, angle);
            lg.saveState();
            lg.addTransform (juce::AffineTransform::rotation (angle - juce::MathConstants<float>::pi, p.x, p.y));
            txtC (lg, p.x, p.y, s, 6.5f, tc);
            lg.restoreState();
        };
        arcLabel ("SYNC", juce::MathConstants<float>::pi * 1.22f, d.sync.load() ? cBlue.brighter (0.3f) : cPrintDim);
        arcLabel ("BEAT SYNC", juce::MathConstants<float>::pi, cPrint);
        arcLabel ("MASTER", juce::MathConstants<float>::pi * 0.78f, d.syncMaster.load() ? cOrange : cPrintDim);
    }
    g.drawImage (layer, layerArea);

    juce::Graphics::ScopedSaveState screenScale (g);
    g.addTransform (juce::AffineTransform::scale (dispK, dispK, ctr.x, ctr.y));

    if (t == nullptr)
    {
        paint::vegaLogo (g, circ (ctr.x, ctr.y - 4, R - 22), 0.95f);
        txtC (g, ctr.x, ctr.y - R + 12, "DECK " + juce::String (di + 1), 8, col);
        txtC (g, ctr.x, ctr.y + R - 12, "drop a track or push BROWSE", 6.5f, cPrintDim, false);
        return;
    }

    const double len = t->lengthSeconds(), pos = shown;
    const double remain = len - pos;
    const bool warn = remain < 30.0 && d.playing.load() && (juce::Time::getMillisecondCounter() / 400) % 2 == 0;

    g.saveState();

    // artwork (top)
    if (artFor)
    {
        auto art = artFor (t->file, 64);
        const juce::Rectangle<float> ar (ctr.x - 15, ctr.y - R + 8, 30, 30);
        if (art.isValid()) g.drawImage (art, ar, juce::RectanglePlacement::centred | juce::RectanglePlacement::fillDestination);
        else paint::vegaLogo (g, ar.expanded (3));
    }

    // key (left), BPM (centre), tempo + range (right)
    {
        const int ks = d.keyShift.load();
        const juce::String key = (ks > 0 ? "+" : ks < 0 ? "" : juce::String::fromUTF8 ("\xc2\xb1")) + juce::String (ks) + " "
                                 + (t->key >= 0 ? analysis::keyName (d.effectiveKey()) : juce::String ("-"));
        txt (g, ctr.x - R + 20, ctr.y - 50, 46, 12, key, 8, ks != 0 ? cBlue.brighter (0.4f) : Theme::yellow, juce::Justification::centredLeft);
        static const char* rn[] { "6", "10", "16", "W" };
        const double pct = d.tempo.load() * Deck::rangeFor (d.tempoRange.load()) * 100.0;
        txt (g, ctr.x + R - 70, ctr.y - 50, 36, 12, (pct >= 0 ? "" : "-") + juce::String (std::abs (pct), 1) + "%", 8, cPrint, juce::Justification::centredRight);
        const juce::Rectangle<float> badge (ctr.x + R - 32, ctr.y - 49, 14, 10);
        g.setColour (Theme::red.withAlpha (0.85f)); g.fillRoundedRectangle (badge, 2);
        txt (g, badge.getX(), badge.getY(), badge.getWidth(), badge.getHeight(), rn[juce::jlimit (0, 3, d.tempoRange.load())], 6.5f, juce::Colours::white);
        if (d.keylock.load()) txt (g, ctr.x + R - 70, ctr.y - 38, 52, 9, "MT", 6.5f, Theme::red, juce::Justification::centredRight);
        g.setColour (juce::Colours::white);
        g.setFont (Theme::mono (24.0f, true));
        g.drawText (d.effBpm.load() > 0 ? juce::String (d.effBpm.load(), 1) : juce::String ("---.-"), juce::Rectangle<float> (ctr.x - 50, ctr.y - 60, 100, 28), juce::Justification::centred);
    }

    // scrolling waveform strip with beat grid, hot cues, loop and playhead
    const juce::Rectangle<float> strip (ctr.x - R, ctr.y - 20, R * 2, 40);
    if (! t->wLow.empty())
    {
        const double rate = juce::jmax (0.05, d.rate.load());
        const double span = 7.0 * rate;                            // seconds across the strip
        const float ps = scale * juce::jmax (1.0f, staticScale) * dispK;
        const int w = juce::jmax (8, (int) (strip.getWidth() * ps)), h = juce::jmax (8, (int) (strip.getHeight() * ps));
        auto& img = stripImg[(size_t) di];
        if (img.getWidth() != w || img.getHeight() != h) img = juce::Image (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
        {
            juce::Image::BitmapData bd (img, juce::Image::BitmapData::writeOnly);
            auto px = [] (juce::Colour c) { return juce::PixelARGB (c.getAlpha(), c.getRed(), c.getGreen(), c.getBlue()); };
            const auto bg = px (juce::Colours::black), lowP = px (Theme::waveLow), midP = px (Theme::waveMid), hiP = px (Theme::waveHigh);
            const auto lowD = px (Theme::waveLow.darker (0.9f)), midD = px (Theme::waveMid.darker (1.1f)), hiD = px (Theme::waveHigh.darker (1.6f));
            const double colsPerSec = t->sampleRate / Track::waveHop, secPerPx = span / w;
            const int nCols = (int) t->wLow.size();
            const float mid = h * 0.5f;
            const juce::PixelARGB clear (0, 0, 0, 0);
            const float r2 = (R - 1.0f) * (R - 1.0f);
            for (int x = 0; x < w; ++x)
            {
                const float dx = ((float) x + 0.5f) / (float) w * 2.0f * R - R;
                const double t0 = pos + (x - w * 0.5) * secPerPx;
                const int c0 = (int) std::floor (t0 * colsPerSec), c1 = juce::jmax (c0 + 1, (int) std::floor ((t0 + secPerPx) * colsPerSec));
                int lo = 0, mi = 0, hi = 0;
                for (int c = juce::jmax (0, c0); c < juce::jmin (nCols, c1); ++c)
                {
                    lo = juce::jmax (lo, (int) t->wLow[(size_t) c]); mi = juce::jmax (mi, (int) t->wMid[(size_t) c]); hi = juce::jmax (hi, (int) t->wHigh[(size_t) c]);
                }
                const bool past = x < w / 2;
                const int aLo = (int) (lo / 255.0f * mid), aMi = (int) (mi / 255.0f * mid * 0.8f), aHi = (int) (hi / 255.0f * mid * 0.55f);
                for (int y = 0; y < h; ++y)
                {
                    const int dy = (int) std::abs (y - mid);
                    auto p = bg;
                    if (dy <= aHi) p = past ? hiD : hiP; else if (dy <= aMi) p = past ? midD : midP; else if (dy <= aLo) p = past ? lowD : lowP;
                    const float ddy = ((float) y + 0.5f) / (float) h * 40.0f - 20.0f;
                    if (dx * dx + ddy * ddy > r2) p = clear;
                    *(juce::PixelARGB*) bd.getPixelPointer (x, y) = p;
                }
            }
        }
        g.drawImage (img, strip);
        auto xFor = [&] (double sec) { return (float) (strip.getCentreX() + (sec - pos) / span * strip.getWidth()); };
        const float halfIn = std::sqrt (R * R - 22.0f * 22.0f) - 1.0f, halfFlag = std::sqrt (R * R - 31.0f * 31.0f) - 5.0f;
        auto inside = [&] (float x, float half) { return std::abs (x - ctr.x) <= half; };
        // loop
        const double li = d.loopInSec.load(), lo = d.loopOutSec.load();
        if (li >= 0)
        {
            const float x0 = juce::jlimit (ctr.x - halfIn, ctr.x + halfIn, xFor (li)), x1 = juce::jlimit (ctr.x - halfIn, ctr.x + halfIn, lo > li ? xFor (lo) : xFor (li) + 1.5f);
            g.setColour (cOrange.withAlpha (d.looping.load() ? 0.28f : 0.12f));
            g.fillRect (juce::Rectangle<float> (x0, strip.getY(), x1 - x0, strip.getHeight()));
        }
        // beat grid: ticks under the strip, downbeats in red
        if (t->bpm > 0)
        {
            const double b0 = std::ceil (t->beatAt (pos - span * 0.5)), b1 = t->beatAt (pos + span * 0.5);
            for (double b = b0; b <= b1 && b - b0 < 64; b += 1.0)
            {
                const float x = xFor (t->timeAtBeat (b));
                if (! inside (x, halfIn)) continue;
                const bool bar = std::fmod (b, 4.0) == 0.0;
                g.setColour (bar ? Theme::red : juce::Colours::white.withAlpha (0.55f));
                g.fillRect (x - 0.5f, strip.getBottom() - (bar ? 6.0f : 4.0f), 1.0f, bar ? 6.0f : 4.0f);
                g.fillRect (x - 0.5f, strip.getY(), 1.0f, bar ? 6.0f : 4.0f);
            }
        }
        // hot cues: coloured flags above the strip
        for (int i = 0; i < 16; ++i)
        {
            const double hs = d.hotSec[(size_t) i].load();
            if (hs < 0 || std::abs (hs - pos) > span * 0.5) continue;
            const float x = xFor (hs);
            if (! inside (x, halfFlag)) continue;
            g.setColour (Theme::hotCue (i));
            g.fillRect (x - 0.5f, strip.getY(), 1.0f, strip.getHeight());
            const juce::Rectangle<float> flag (x - 4.5f, strip.getY() - 10, 9, 9);
            g.fillRoundedRectangle (flag, 1.5f);
            txt (g, flag.getX(), flag.getY(), flag.getWidth(), flag.getHeight(), juce::String::charToString ((juce::juce_wchar) ('A' + i)), 6.0f, juce::Colours::black);
        }
        // cue point
        const float cx = xFor (d.cueSec.load());
        if (inside (cx, halfFlag))
        {
            juce::Path tri; tri.addTriangle (cx - 3.5f, strip.getBottom() + 6, cx + 3.5f, strip.getBottom() + 6, cx, strip.getBottom());
            g.setColour (cOrange); g.fillPath (tri);
        }
        // playhead
        g.setColour (juce::Colours::white);
        g.fillRect (strip.getCentreX() - 0.75f, strip.getY() - 2, 1.5f, strip.getHeight() + 4);
    }

    // platter needle (turns like the record) - drawn faintly so the screen stays readable
    {
        g.setColour (juce::Colours::white.withAlpha (0.85f));
        g.drawLine (juce::Line<float> (ctr.getPointOnCircumference (R - 15, rot), ctr.getPointOnCircumference (R - 3, rot)), 3.0f);
    }

    // time remaining + title
    g.setFont (Theme::mono (20.0f, true));
    g.setColour (warn ? Theme::red : juce::Colours::white);
    g.drawText ("-" + mmss (remain).dropLastCharacters (2), juce::Rectangle<float> (ctr.x - 60, ctr.y + 26, 120, 24), juce::Justification::centred);
    juce::String title = t->title.isNotEmpty() ? t->title : t->file.getFileNameWithoutExtension();
    txt (g, ctr.x - R * 0.7f, ctr.y + 50, R * 1.4f, 11, title, 7.5f, cPrint, juce::Justification::centred, false);
    if (t->artist.isNotEmpty()) txt (g, ctr.x - R * 0.6f, ctr.y + 61, R * 1.2f, 10, t->artist, 6.5f, cPrintDim, juce::Justification::centred, false);
    if (d.looping.load())
    {
        const double lb = t->bpm > 0 ? (d.loopOutSec.load() - d.loopInSec.load()) * t->bpm / 60.0 : 0.0;
        txtC (g, ctr.x, ctr.y + 76, "LOOP " + (lb >= 1 ? juce::String ((int) std::lround (lb)) : "1/" + juce::String ((int) std::lround (1.0 / juce::jmax (0.01, lb)))), 7, cOrange);
    }
    else if (d.slip.load()) txtC (g, ctr.x, ctr.y + 76, "SLIP", 7, Theme::red);
    g.restoreState();

    // progress ring on the screen edge: white = played, red when < 30 s left, hot cues + cue point marked
    {
        const double prog = len > 0 ? juce::jlimit (0.0, 1.0, pos / len) : 0.0;
        juce::Path bg, fg;
        bg.addCentredArc (ctr.x, ctr.y, R + 1, R + 1, 0, 0, juce::MathConstants<float>::twoPi, true);
        g.setColour (juce::Colour (0xff26262b));
        g.strokePath (bg, juce::PathStrokeType (2.5f));
        fg.addCentredArc (ctr.x, ctr.y, R + 1, R + 1, 0, 0, (float) (prog * juce::MathConstants<double>::twoPi), true);
        g.setColour (warn ? Theme::red : juce::Colours::white);
        g.strokePath (fg, juce::PathStrokeType (2.5f));
        for (int i = 0; i < 8; ++i)
        {
            const double hs = d.hotSec[(size_t) i].load();
            if (hs < 0 || len <= 0) continue;
            const auto p = ctr.getPointOnCircumference (R + 1, (float) (hs / len * juce::MathConstants<double>::twoPi));
            g.setColour (Theme::hotCue (i));
            g.fillEllipse (circ (p.x, p.y, 2.4f));
        }
    }
}

void ControllerSkin::drawMeters (juce::Graphics& g)
{
    auto column = [&g] (float x, float y, float w, float h, float peak)
    {
        const int segs = 15;
        const float db = juce::Decibels::gainToDecibels (peak, -60.0f);
        const float segH = h / segs;
        for (int k = 0; k < segs; ++k)
        {
            const float segDb = -24.0f + k * (27.0f / (segs - 1));   // -24 .. +3
            const bool on = db >= segDb;
            const auto col = k >= segs - 2 ? Theme::red : k >= segs - 5 ? Theme::yellow : cGreen;
            g.setColour (on ? col : col.withAlpha (0.12f));
            g.fillRect (x, y + h - (k + 1) * segH + 1, w, segH - 2);
        }
    };
    for (int s = 0; s < 4; ++s)
    {
        const auto m = meterRect (s);
        column (m.getX(), m.getY(), m.getWidth(), m.getHeight(), engine.channels[(size_t) stripChannel[s]].peak.load());
    }
    const auto l = meterRect (4), r = meterRect (5), mic = meterRect (6);
    column (l.getX(), l.getY(), l.getWidth(), l.getHeight(), engine.masterPeakL.load());
    column (r.getX(), r.getY(), r.getWidth(), r.getHeight(), engine.masterPeakR.load());
    if (engine.micMode.load() != 0) column (mic.getX(), mic.getY(), mic.getWidth(), mic.getHeight(), engine.micPeak.load());
}

void ControllerSkin::drawBeatFxDisplay (juce::Graphics& g)
{
    const auto r = beatFxRect();
    g.setColour (juce::Colour (0xff050a14));
    g.fillRoundedRectangle (r, 3);
    g.setColour (juce::Colour (0xff2a3550));
    g.drawRoundedRectangle (r, 3, 1);
    const bool on = engine.beatOn.load();
    const auto blue = juce::Colour (0xff8fc4ff);
    txt (g, r.getX() + 2, r.getY() + 2, r.getWidth() - 4, 12, shortFxName (engine.beatType.load()), 8, on ? juce::Colours::white : blue);
    txt (g, r.getX() + 3, r.getY() + 15, 34, 14, fx::beatFractionName (engine.beatFrac.load()), 11, on ? Theme::red : juce::Colours::white, juce::Justification::centredLeft);
    static const char* chn[] { "CH1", "CH2", "CH3", "CH4", "MST", "MIC", "SP" };
    juce::String target = chn[juce::jlimit (0, 6, engine.beatChannel.load())];
    static const char* sn[] { "VOC", "INST", "DRM" };
    if (engine.beatStem.load() >= 0 && engine.beatChannel.load() < 4) target << " " << sn[engine.beatStem.load()];
    txt (g, r.getX() + 30, r.getY() + 15, 38, 14, target, 7, blue, juce::Justification::centredRight);
    const int pct = (int) std::lround (engine.beatLevel.load() * 100.0f);
    txt (g, r.getX() + 3, r.getY() + 29, r.getWidth() - 6, 11, on ? "ON  " + juce::String (pct) + "%" : "OFF  " + juce::String (pct) + "%", 6.5f, on ? Theme::red : cPrintDim);
}
