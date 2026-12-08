#include "ControllerSkin.h"

// =====================================================================  layout helpers
namespace
{
    juce::Rectangle<float> at (float cx, float cy, float w, float h) { return { cx - w * 0.5f, cy - h * 0.5f, w, h }; }
    juce::Rectangle<float> circ (float cx, float cy, float r) { return { cx - r, cy - r, r * 2, r * 2 }; }

    const juce::Colour cDrums { 0xff2f6bff }, cVocal { 0xff19d3a2 }, cInst { 0xffff3b4a };
    const juce::Colour cOrange { 0xffff8a1f }, cGreen { 0xff27e36a }, cBlue { 0xff2f8cff }, cPrint { 0xffe2e2e8 }, cPrintDim { 0xffa2a2ac };

    // channel strips left to right: 3 1 2 4
    constexpr int stripChannel[] { 2, 0, 1, 3 };
    constexpr float stripX[] { 133, 215, 297, 379 };
    constexpr float mixX = 545;    // mixer panel left edge in design space
    constexpr float jogR = 185, jogLedR = 150, jogDispR = 100;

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
    for (int i = 0; i < 4; ++i) inputSel[(size_t) i] = engine.channels[(size_t) i].usbSource.load() ? 1 : 0;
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
    const float ox = side == 0 ? 0.0f : 1055.0f;
    using C = Deck::Cmd;
    auto D = [this, side]() -> Deck& { return deck (side); };

    // ---- ACTIVE PART: DRUMS / VOCAL / INST (stem on / off)
    struct StemBtn { const char* name; int stem; juce::Colour col; float x; };
    for (auto sb : { StemBtn { "DRUMS", Deck::drums, cDrums, 44 }, StemBtn { "VOCAL", Deck::vocal, cVocal, 102 }, StemBtn { "INST", Deck::inst, cInst, 160 } })
    {
        auto& b = add (Kind::button, at (ox + sb.x, 46, 48, 16), sb.name, sb.col, side);
        const int st = sb.stem;
        b.lit = [this, side, st] { return deck (side).stemOn[(size_t) st].load(); };
        b.press = [this, side, st] (bool down)
        {
            if (! down) return;
            auto& d = deck (side);
            if (! d.stemsReady.load() && d.track() != nullptr) toast ("Deck " + juce::String (d.index + 1) + ": parts are still being separated");
            if (shifted())   // SHIFT: solo this part
            {
                for (int k = 0; k < 3; ++k) d.stemOn[(size_t) k].store (k == st);
                return;
            }
            d.stemOn[(size_t) st].store (! d.stemOn[(size_t) st].load());
        };
    }

    // ---- CALL < > (memory cues) and the rotary selector
    {
        auto& a = add (Kind::round, circ (ox + 330, 46, 10), "<", Theme::text, side);
        a.press = [this, side] (bool down) { if (down) deck (side).post (shifted() ? Deck::Cmd::memoryDelete : Deck::Cmd::memoryPrev); };
        auto& b = add (Kind::round, circ (ox + 376, 46, 10), ">", Theme::text, side);
        b.press = [this, side] (bool down) { if (down) deck (side).post (shifted() ? Deck::Cmd::memoryStore : Deck::Cmd::memoryNext); };
        add (Kind::selector, circ (ox + 491, 50, 27), "BROWSE", Theme::text, side);
    }

    // ---- LOOP: IN (1/2X), OUT (2X), 4 BEAT / EXIT
    {
        auto& in = add (Kind::round, circ (ox + 44, 102, 17), "", cOrange, side);
        in.lit = [D] { return D().looping.load(); };
        in.press = [this, D] (bool down) { if (down) D().post (shifted() ? C::loopHalve : C::loopIn); };
        auto& out = add (Kind::round, circ (ox + 100, 102, 17), "", cOrange, side);
        out.lit = [D] { return D().looping.load(); };
        out.press = [this, D] (bool down) { if (down) D().post (shifted() ? C::loopDouble : C::loopOut); };
        auto& four = add (Kind::round, circ (ox + 156, 102, 17), "4", cOrange, side);
        four.lit = [D] { return D().looping.load(); };
        four.press = [this, D] (bool down) { if (down) D().post (shifted() ? C::reloop : C::fourBeatExit); };
    }

    // ---- 8 BAR JUMP < > and LINK (Ableton Link)
    {
        auto& a = add (Kind::round, circ (ox + 330, 102, 9), "<", Theme::text, side);
        a.press = [this, D] (bool down) { if (down) D().post (C::beatJump, 0, shifted() ? -64.0 : -32.0); };
        auto& b = add (Kind::round, circ (ox + 376, 102, 9), ">", Theme::text, side);
        b.press = [this, D] (bool down) { if (down) D().post (C::beatJump, 0, shifted() ? 64.0 : 32.0); };
        auto& l = add (Kind::round, circ (ox + 421, 102, 13), "LINK", cGreen, side);
        l.lit = [this] { return linkOn ? linkOn() : false; };
        l.press = [this] (bool down) { if (down && onLink) onLink(); };
    }

    // ---- BACK / VIEW
    {
        auto& b = add (Kind::button, at (ox + 472, 102, 36, 16), "BACK", Theme::text, side);
        b.press = [this] (bool down) { if (down && onBack) onBack(); };
        auto& v = add (Kind::button, at (ox + 515, 102, 36, 16), "VIEW", Theme::text, side);
        v.press = [this] (bool down) { if (down && onView) onView(); };
    }

    // ---- SLIP REVERSE, QUANTIZE, SLIP
    {
        auto& r = add (Kind::button, at (ox + 52, 155, 60, 16), "SLIP REVERSE", cInst, side);
        r.lit = [D] { return D().reversing.load(); };
        r.press = [this, D] (bool down)
        {
            if (shifted()) { if (down) D().post (C::reverseLatch); }
            else D().post (down ? C::reverseDown : C::reverseUp);
        };
        auto& q = add (Kind::button, at (ox + 472, 155, 40, 16), "QUANTIZE", cInst, side);
        q.lit = [D] { return D().quantize.load(); };
        q.press = [this, D] (bool down)
        {
            if (! down) return;
            if (shifted()) { D().post (C::gridDownbeat); toast ("Beat grid: 1.1 set at the playhead"); return; }
            const bool on = ! D().quantize.load();
            for (auto& d : engine.decks) d->quantize.store (on);
        };
        auto& s = add (Kind::button, at (ox + 515, 155, 36, 16), "SLIP", cInst, side);
        s.lit = [this, D] { return shifted() ? D().vinyl.load() : D().slip.load(); };
        s.press = [this, D] (bool down)
        {
            if (! down) return;
            if (shifted()) { D().vinyl.store (! D().vinyl.load()); toast (D().vinyl.load() ? "Jog: VINYL (scratch)" : "Jog: CDJ (nudge)"); }
            else D().slip.store (! D().slip.load());
        };
    }

    // ---- DECK SELECT, JOG FEEL
    {
        auto& d = add (Kind::round, circ (ox + 44, 222, 16), "", Theme::text, side);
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
        auto& f = add (Kind::knob, circ (ox + 507, 218, 14), "JOG FEEL", Theme::text, side);
        f.get = [this] { return jogFeel; };
        f.set = [this] (float v) { jogFeel = v; if (onChanged) onChanged(); };
    }

    // ---- jog wheel
    add (Kind::jog, circ (ox + 275, 345, jogR), "", Theme::text, side);

    // ---- SHIFT, 4 BEAT JUMP < >
    {
        auto& s = add (Kind::button, at (ox + 50, 492, 40, 16), "SHIFT", Theme::text, side);
        s.lit = [this] { return shiftLatch; };
        s.press = [this] (bool down) { if (down) { shiftLatch = ! shiftLatch; usedShift = false; } };
        auto& a = add (Kind::button, at (ox + 34, 540, 28, 22), "<", Theme::text, side);
        a.press = [this, D] (bool down) { if (down) D().post (C::beatJump, 0, shifted() ? -16.0 : -4.0); };
        auto& b = add (Kind::button, at (ox + 68, 540, 28, 22), ">", Theme::text, side);
        b.press = [this, D] (bool down) { if (down) D().post (C::beatJump, 0, shifted() ? 16.0 : 4.0); };
    }

    // ---- CUE, PLAY / PAUSE
    {
        auto& cue = add (Kind::round, circ (ox + 62, 612, 34), "CUE", cOrange, side);
        cue.lit = [D] { const auto& d = D(); return ! d.playing.load() && d.track() != nullptr && std::abs (d.posSec.load() - d.cueSec.load()) < 0.05; };
        cue.press = [this, D] (bool down)
        {
            if (shifted()) { if (down) D().post (C::jumpStart); return; }
            D().post (down ? C::cueDown : C::cueUp);
        };
        auto& play = add (Kind::round, circ (ox + 62, 702, 34), "PLAY", cGreen, side);
        play.lit = [D] { return D().playing.load(); };
        play.press = [this, D] (bool down) { if (down) D().post (shifted() ? C::jumpStart : C::playToggle); };
    }

    // ---- PAD MODE (shift: the second row of modes), PAGE
    {
        struct M { const char* name; int mode, shiftMode; float x; };
        for (auto m : { M { "HOT CUE", Ddj1000::hotCue, Ddj1000::keyboard, 159 }, M { "PAD FX1", Ddj1000::padFx1, Ddj1000::padFx2, 213 },
                        M { "BEAT JUMP", Ddj1000::beatJump, Ddj1000::beatLoop, 267 }, M { "SAMPLER", Ddj1000::samplerMode, Ddj1000::keyShiftMode, 321 } })
        {
            auto& b = add (Kind::button, at (ox + m.x, 592, 50, 16), m.name, cOrange, side);
            const int mode = m.mode, sm = m.shiftMode;
            b.lit = [this, side, mode, sm] { const int p = ctl.padMode[(size_t) deckOf (side)].load(); return p == mode || p == sm; };
            b.text = [this, side, mode, sm, m]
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
        auto& pl = add (Kind::button, at (ox + 372, 592, 22, 16), "<", cInst, side);
        pl.lit = [this, side] { return ctl.padPage[(size_t) deckOf (side)].load() == 1; };
        pl.press = [this, side] (bool down) { if (down) ctl.padPage[(size_t) deckOf (side)].store (0); };
        auto& pr = add (Kind::button, at (ox + 398, 592, 22, 16), ">", cInst, side);
        pr.lit = [this, side] { return ctl.padPage[(size_t) deckOf (side)].load() == 0; };
        pr.press = [this, side] (bool down) { if (down) ctl.padPage[(size_t) deckOf (side)].store (1); };
    }

    // ---- 8 performance pads
    for (int p = 0; p < 8; ++p)
    {
        const float x = ox + 141 + (float) (p % 4) * 70, y = 620 + (float) (p / 4) * 64;
        auto& pad = add (Kind::pad, { x, y, 58, 54 }, {}, Theme::text, side);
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

    // ---- BEAT SYNC (shift: MASTER), TEMPO RESET (shift: TEMPO RANGE), KEY SYNC (shift: MASTER TEMPO)
    {
        auto& s = add (Kind::button, at (ox + 446, 556, 36, 22), "BEAT\nSYNC", Theme::text, side);
        s.lit = [this, D] { return shifted() ? D().syncMaster.load() : D().sync.load(); };
        s.litCol = [this, D] { return D().syncMaster.load() && shifted() ? cOrange : cBlue; };
        s.press = [this, side, D] (bool down)
        {
            if (! down) return;
            if (shifted()) engine.setSyncMaster (D().syncMaster.load() ? -1 : deckOf (side));
            else engine.toggleSync (deckOf (side));
        };
        auto& r = add (Kind::round, circ (ox + 446, 618, 10), "", cGreen, side);
        r.lit = [D] { return std::abs (D().tempo.load()) < 0.0005f; };
        r.press = [this, D] (bool down)
        {
            if (! down) return;
            if (shifted())
            {
                D().tempoRange.store ((D().tempoRange.load() + 1) % 4);
                static const char* rn[] { "6%", "10%", "16%", "WIDE" };
                toast ("Tempo range " + juce::String (rn[D().tempoRange.load()]));
            }
            else D().tempo.store (0.0f);
        };
        auto& k = add (Kind::button, at (ox + 446, 680, 36, 22), "KEY\nSYNC", Theme::text, side);
        k.lit = [this, D] { return shifted() ? D().keylock.load() : D().keyShift.load() != 0; };
        k.litCol = [] { return cBlue; };
        k.press = [this, side, D] (bool down)
        {
            if (! down) return;
            if (shifted()) { D().keylock.store (! D().keylock.load()); toast (D().keylock.load() ? "MASTER TEMPO on (key lock)" : "MASTER TEMPO off"); }
            else if (D().keyShift.load() != 0) D().keyShift.store (0);
            else engine.keySync (deckOf (side));
        };
    }

    // ---- TEMPO fader (top = minus)
    {
        auto& t = add (Kind::tempo, { ox + 480, 470, 34, 262 }, "TEMPO", Theme::text, side);
        t.get = [D] { return 0.5f - D().tempo.load() * 0.5f; };
        t.set = [D] (float v) { float x = (0.5f - v) * 2.0f; if (std::abs (x) < 0.012f) x = 0.0f; D().tempo.store (x); };
    }
}

void ControllerSkin::buildMixer()
{
    const float X = mixX;

    // ---- MIC
    {
        auto& m1 = add (Kind::knob, circ (X + 45, 92, 13), "MIC 1");
        m1.get = [this] { return engine.mic1.load(); }; m1.set = [this] (float v) { engine.mic1.store (v); }; m1.def = 0.0f;
        auto& m2 = add (Kind::knob, circ (X + 45, 136, 13), "MIC 2");
        m2.get = [this] { return engine.mic2.load(); }; m2.set = [this] (float v) { engine.mic2.store (v); }; m2.def = 0.0f;
        auto& hi = add (Kind::knob, circ (X + 45, 182, 12), "HI");
        hi.get = [this] { return engine.micHi.load(); }; hi.set = [this] (float v) { engine.micHi.store (v); }; hi.bipolar = true;
        auto& lo = add (Kind::knob, circ (X + 45, 226, 12), "LOW");
        lo.get = [this] { return engine.micLow.load(); }; lo.set = [this] (float v) { engine.micLow.store (v); }; lo.bipolar = true;
        auto& sw = add (Kind::sw3, at (X + 45, 284, 60, 14), "MIC");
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
    }

    // ---- channel strips
    for (int s = 0; s < 4; ++s)
    {
        const int ch = stripChannel[s];
        const float cx = X + stripX[s];
        auto& C = engine.channels[(size_t) ch];

        auto& in = add (Kind::sw3, at (cx, 66, 58, 14), "INPUT");
        in.stepNames = { "LINE", "A", "B" };
        in.get = [this, ch] { return (float) inputSel[(size_t) ch]; };
        in.set = [this, ch, &C] (float v)
        {
            inputSel[(size_t) ch] = juce::jlimit (0, 2, (int) v);
            C.usbSource.store (inputSel[(size_t) ch] == 1);
            if (inputSel[(size_t) ch] != 1) toast ("CH" + juce::String (ch + 1) + ": set to " + (inputSel[(size_t) ch] == 0 ? "PHONO/LINE" : "USB B") + " - the app's deck is muted on this channel");
        };

        auto& trim = add (Kind::knob, circ (cx, 108, 16), "TRIM");
        trim.get = [&C] { return C.trim.load(); }; trim.set = [&C] (float v) { C.trim.store (v); };

        const char* eqNames[] { "HI", "MID", "LOW" };
        const float eqY[] { 165, 222, 279 };
        for (int k = 0; k < 3; ++k)
        {
            auto& eq = add (Kind::knob, circ (cx, eqY[k], 16), eqNames[k]);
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

        auto& col = add (Kind::knob, circ (cx, 360, 19), "COLOR");
        col.bipolar = true;
        col.get = [&C] { return C.color.load(); }; col.set = [&C] (float v) { C.color.store (v); };

        auto& cue = add (Kind::button, at (cx, 437, 44, 16), "CUE", cOrange);
        cue.lit = [&C] { return C.cue.load(); };
        cue.press = [this, &C, ch] (bool down)
        {
            if (! down) return;
            if (shifted()) { partIso[(size_t) ch] = ! partIso[(size_t) ch]; return; }
            C.cue.store (! C.cue.load());
        };
        auto& iso = add (Kind::button, at (cx, 455, 44, 11), "PART ISO", cPrintDim);
        iso.lit = [this, ch] { return partIso[(size_t) ch]; };
        iso.litCol = [] { return cVocal; };
        iso.press = [this, ch] (bool down)
        {
            if (! down) return;
            partIso[(size_t) ch] = ! partIso[(size_t) ch];
            if (! partIso[(size_t) ch]) for (auto& l : engine.decks[(size_t) ch]->stemLevel) l.store (1.0f);
            else
                for (int k = 0; k < 3; ++k)
                    engine.decks[(size_t) ch]->stemLevel[(size_t) (k == 0 ? Deck::vocal : k == 1 ? Deck::inst : Deck::drums)].store (juce::jmin (1.0f, isoLevel[(size_t) ch][(size_t) k] * 2.0f));
            toast (partIso[(size_t) ch] ? "CH" + juce::String (ch + 1) + " PART ISO: HI = vocal, MID = inst, LOW = drums" : "CH" + juce::String (ch + 1) + " EQ");
        };
        auto& fxl = add (Kind::button, at (cx, 471, 44, 11), "BEAT FX", cBlue);
        fxl.lit = [this, ch] { return engine.beatChannel.load() == ch; };
        fxl.press = [this, ch] (bool down) { if (down) engine.beatChannel.store (ch); };

        auto& f = add (Kind::vfader, { cx - 16, 488, 32, 118 }, "");
        f.get = [&C] { return C.fader.load(); }; f.set = [&C] (float v) { C.fader.store (v); }; f.def = 1.0f;

        auto& xf = add (Kind::sw3, at (cx, 634, 52, 16), "XF");
        xf.stepNames = { "A", "THRU", "B" };
        xf.get = [&C] { return (float) C.xf.load(); };
        xf.set = [&C] (float v) { C.xf.store (juce::jlimit (0, 2, (int) v)); };
    }

    // ---- master
    {
        auto& lv = add (Kind::knob, circ (X + 465, 52, 16), "MASTER LEVEL");
        lv.get = [this] { return juce::jlimit (0.0f, 1.0f, engine.masterVol.load() * 0.8f); };
        lv.set = [this] (float v) { engine.masterVol.store (v / 0.8f); };
        lv.def = 0.8f;
        auto& bo = add (Kind::knob, circ (X + 465, 106, 13), "BOOTH LEVEL");
        bo.get = [this] { return juce::jlimit (0.0f, 1.0f, engine.boothVol.load() * 0.8f); };
        bo.set = [this] (float v) { engine.boothVol.store (v / 0.8f); };
        bo.def = 0.8f;
        auto& mc = add (Kind::button, at (X + 465, 289, 44, 16), "CUE", cOrange);
        mc.lit = [this] { return engine.hardwareHeadphones.load() ? ctl.hardwareMasterCue.load() : engine.masterCue.load(); };
        mc.press = [this] (bool down)
        {
            if (! down) return;
            if (engine.hardwareHeadphones.load()) { toast ("MASTER CUE is done by the DDJ-1000 itself - press it on the controller"); return; }
            engine.masterCue.store (! engine.masterCue.load());
        };
    }

    // ---- SOUND COLOR FX selectors
    {
        struct T { const char* n; fx::ColorType t; float x, y; };
        for (auto t : { T { "SPACE", fx::ColorType::space, 28, 340 }, T { "D-ECHO", fx::ColorType::dubEcho, 66, 340 },
                        T { "CRUSH", fx::ColorType::crush, 28, 364 }, T { "PITCH", fx::ColorType::pitch, 66, 364 },
                        T { "NOISE", fx::ColorType::noise, 28, 388 }, T { "FILTER", fx::ColorType::filter, 66, 388 } })
        {
            auto& b = add (Kind::button, at (X + t.x, t.y, 34, 16), t.n, Theme::text);
            const int type = (int) t.t;
            b.lit = [this, type] { return engine.colorType.load() == type; };
            b.litCol = [] { return juce::Colours::white; };
            b.press = [this, type] (bool down) { if (down) engine.colorType.store (type); };
        }
    }

    // ---- FX PART SELECT ring
    add (Kind::ring, circ (X + 465, 368, 33), "FX PART SELECT");

    // ---- SAMPLER, HEADPHONES
    {
        auto& sc = add (Kind::button, at (X + 45, 436, 40, 16), "CUE", cOrange);
        sc.lit = [this] { return engine.samplerCue.load(); };
        sc.press = [this] (bool down) { if (down) engine.samplerCue.store (! engine.samplerCue.load()); };
        auto& sv = add (Kind::knob, circ (X + 45, 488, 16), "SAMPLER VOL");
        sv.get = [this] { return engine.samplerVol.load(); }; sv.set = [this] (float v) { engine.samplerVol.store (v); }; sv.def = 0.8f;
        auto& hm = add (Kind::knob, circ (X + 45, 560, 15), "MIX");
        hm.get = [this] { return engine.headMix.load(); }; hm.set = [this] (float v) { engine.headMix.store (v); }; hm.bipolar = true;
        auto& hl = add (Kind::knob, circ (X + 45, 622, 15), "LEVEL");
        hl.get = [this] { return juce::jlimit (0.0f, 1.0f, engine.headVol.load() * 0.7f); };
        hl.set = [this] (float v) { engine.headVol.store (v / 0.7f); };
        hl.def = 0.7f;
    }

    // ---- crossfader
    {
        auto& x = add (Kind::xfader, { X + 175, 690, 160, 36 }, "CROSSFADER");
        x.get = [this] { return engine.crossfader.load(); }; x.set = [this] (float v) { engine.crossfader.store (v); };
    }

    // ---- BEAT FX
    {
        auto& bl = add (Kind::button, at (X + 450, 478, 24, 15), "<", Theme::text);
        bl.press = [this] (bool down) { if (down) engine.beatFrac.store (juce::jmax (0, engine.beatFrac.load() - 1)); };
        auto& br = add (Kind::button, at (X + 480, 478, 24, 15), ">", Theme::text);
        br.press = [this] (bool down) { if (down) engine.beatFrac.store (juce::jmin (fx::numBeatFractions - 1, engine.beatFrac.load() + 1)); };
        auto& auto_ = add (Kind::button, at (X + 450, 497, 24, 11), "AUTO", cPrintDim);
        auto_.press = [this] (bool down) { if (down) { engine.beatFrac.store (5); toast ("BEAT FX: 1 beat"); } };
        auto& tap = add (Kind::button, at (X + 480, 497, 24, 11), "TAP", cPrintDim);
        tap.press = [this] (bool down) { if (down) engine.beatFrac.store (engine.beatFrac.load() == 5 ? 6 : 5); };

        auto& type = add (Kind::steps, circ (X + 465, 534, 17), "FX SELECT");
        type.steps = (int) fx::BeatType::count;
        type.get = [this] { return (float) engine.beatType.load(); };
        type.set = [this] (float v) { engine.beatType.store (juce::jlimit (0, (int) fx::BeatType::count - 1, (int) v)); };

        auto& chs = add (Kind::steps, circ (X + 465, 592, 14), "CH SELECT");
        chs.steps = 7;
        chs.stepNames = { "1", "2", "3", "4", "MIC", "SP", "MST" };
        chs.get = [this] { for (int i = 0; i < 7; ++i) if (chPositions[i] == engine.beatChannel.load()) return (float) i; return 6.0f; };
        chs.set = [this] (float v) { engine.beatChannel.store (chPositions[juce::jlimit (0, 6, (int) v)]); };

        auto& lvl = add (Kind::knob, circ (X + 465, 650, 16), "LEVEL/DEPTH");
        lvl.get = [this] { return engine.beatLevel.load(); }; lvl.set = [this] (float v) { engine.beatLevel.store (v); };

        auto& on = add (Kind::round, circ (X + 465, 713, 21), "", cBlue);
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
    return dx < mixX ? 0 : dx > mixX + 510 ? 1 : -1;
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
        const float ox = side == 0 ? 0.0f : 1055.0f;
        const juce::Point<float> jc (ox + 275, 345);
        const bool stateChanged = h != jogSig[(size_t) side];
        const bool timeChanged = stateChanged || moving || blink;   // position-only changes don't alter h when posSec is equal
        if (stateChanged && ! moving) { jogSig[(size_t) side] = h; repaint (screenRect (circ (jc.x, jc.y, jogLedR + 14), 2)); }
        else if (timeChanged || frameCount % 15 == 0)
        {
            jogSig[(size_t) side] = h;
            // moving: only the screen and the little platter marker need drawing
            repaint (screenRect (circ (jc.x, jc.y, jogDispR + 2), 1));
            const float rot = (float) std::fmod (shownPos[(size_t) deckOf (side)] * (100.0 / 3.0 / 60.0) * juce::MathConstants<double>::twoPi, juce::MathConstants<double>::twoPi);
            const auto m = jc.getPointOnCircumference (jogLedR - 14, rot);
            const auto mr = screenRect (circ (m.x, m.y, 4.0f), 1);
            repaint (lastMarker[(size_t) side]);
            repaint (mr);
            lastMarker[(size_t) side] = mr;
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
        const juce::Rectangle<float> cols[] { { mixX + stripX[0] - 38, 130, 5, 168 }, { mixX + stripX[1] - 38, 130, 5, 168 },
                                              { mixX + stripX[2] - 38, 130, 5, 168 }, { mixX + stripX[3] - 38, 130, 5, 168 },
                                              { mixX + 449, 138, 10, 136 }, { mixX + 471, 138, 10, 136 }, { mixX + 74, 80, 4, 160 } };
        for (size_t k = 0; k < now.size(); ++k)
            if (now[k] != meterSeg[k]) { meterSeg[k] = now[k]; repaint (screenRect (cols[k], 1)); }
    }

    // BEAT FX screen, toast, SHIFT hint
    {
        juce::uint64 h = (juce::uint64) engine.beatType.load();
        h = h * 64 + (juce::uint64) engine.beatFrac.load(); h = h * 8 + (juce::uint64) engine.beatChannel.load();
        h = h * 8 + (juce::uint64) (engine.beatStem.load() + 1); h = h * 2 + (juce::uint64) engine.beatOn.load();
        h = h * 128 + (juce::uint64) std::lround (engine.beatLevel.load() * 100.0f);
        if (h != fxSig) { fxSig = h; repaint (screenRect ({ mixX + 428, 423, 74, 46 }, 2)); }
        const bool toastOn = toastText.isNotEmpty() && juce::Time::getMillisecondCounter() < toastUntil;
        const juce::uint64 g = (juce::uint64) toastText.hashCode64() * 4 + (juce::uint64) toastOn * 2 + (juce::uint64) shiftLatch + (juce::uint64) (dropSide + 1) * 1000003ULL;
        if (g != globalSig)
        {
            if ((g / 1000003ULL) != (globalSig / 1000003ULL)) repaint();   // drop highlight: whole skin
            globalSig = g;
            repaint (screenRect ({ mixX + 40, 2, 430, 26 }, 2));
            repaint (screenRect ({ mixX, 740, 510, 18 }, 2));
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
        const float ox = dropSide == 0 ? 0.0f : 1055.0f;
        g.setColour (Theme::accent.withAlpha (0.12f));
        g.fillRoundedRectangle (ox + 8, 8, 537, 744, 10);
        g.setColour (Theme::accent);
        g.drawRoundedRectangle (ox + 8, 8, 537, 744, 10, 2.5f);
        txt (g, ox, 360, 545, 40, "LOAD TO DECK " + juce::String (deckOf (dropSide) + 1), 22, Theme::accent);
    }
    if (toastText.isNotEmpty() && juce::Time::getMillisecondCounter() < toastUntil)
    {
        auto r = juce::Rectangle<float> (mixX + 40, 4, 430, 22);
        g.setColour (juce::Colours::black.withAlpha (0.85f));
        g.fillRoundedRectangle (r, 5);
        g.setColour (Theme::accent);
        g.drawRoundedRectangle (r, 5, 1);
        txt (g, r.getX(), r.getY(), r.getWidth(), r.getHeight(), toastText, 10.5f, Theme::text);
    }
    if (shiftLatch)
        txt (g, mixX, 742, 510, 14, "SHIFT is on - the next button uses its second function", 9.5f, Theme::yellow);
}

void ControllerSkin::drawStatic (juce::Graphics& g)
{
    // body
    juce::Rectangle<float> body (0, 0, designW, designH);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2b2b2f), 0, 0, juce::Colour (0xff1b1b1e), 0, designH, false));
    g.fillRoundedRectangle (body, 16);
    g.setColour (juce::Colour (0xff45454b));
    g.drawRoundedRectangle (body.reduced (0.5f), 16, 1.2f);

    // deck plates (fine brushed texture)
    for (float ox : { 0.0f, 1055.0f })
    {
        juce::Rectangle<float> plate (ox + 8, 8, 537, 744);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff27272b), plate.getX(), plate.getY(), juce::Colour (0xff1e1e21), plate.getRight(), plate.getBottom(), false));
        g.fillRoundedRectangle (plate, 10);
        g.setColour (juce::Colours::white.withAlpha (0.025f));
        for (float y = plate.getY() + 2; y < plate.getBottom(); y += 3) g.drawHorizontalLine ((int) y, plate.getX() + 4, plate.getRight() - 4);
    }

    // mixer: gloss black with a diagonal sheen
    {
        juce::Rectangle<float> mx (mixX, 0, 510, designH);
        g.setColour (juce::Colour (0xff0c0c0e));
        g.fillRect (mx);
        juce::Path sheen;
        sheen.startNewSubPath (mixX + 330, 0); sheen.lineTo (mixX + 510, 0); sheen.lineTo (mixX + 510, 300); sheen.lineTo (mixX + 300, 760); sheen.lineTo (mixX + 250, 760);
        sheen.closeSubPath();
        g.setColour (juce::Colours::white.withAlpha (0.035f));
        g.fillPath (sheen);
        g.setColour (juce::Colour (0xff35353a));
        g.drawVerticalLine ((int) mixX, 0, designH);
        g.drawVerticalLine ((int) mixX + 510, 0, designH);
        // section rules
        g.setColour (juce::Colour (0xff2a2a2f));
        g.drawHorizontalLine (308, mixX + 8, mixX + 502);
        g.drawHorizontalLine (404, mixX + 8, mixX + 502);
        g.drawVerticalLine ((int) mixX + 88, 30, 760);
        g.drawVerticalLine ((int) mixX + 424, 30, 760);
    }

    // ---- deck prints
    for (int side = 0; side < 2; ++side)
    {
        const float ox = side == 0 ? 0.0f : 1055.0f;
        txt (g, ox + 190, 39, 80, 14, "ACTIVE PART", 8.5f, cPrint, juce::Justification::centredLeft);
        g.setColour (cPrintDim); g.drawHorizontalLine (58, ox + 20, ox + 184);
        txt (g, ox + 20, 58, 166, 10, "SHIFT: SOLO PART", 6.5f, cPrintDim);
        txt (g, ox + 330, 24, 46, 10, "CALL", 8, cPrint);
        txt (g, ox + 388, 39, 70, 14, "CUE/LOOP", 8.5f, cPrint, juce::Justification::centredLeft);
        txt (g, ox + 316, 58, 30, 8, "DELETE", 5.5f, cPrintDim); txt (g, ox + 362, 58, 30, 8, "MEMORY", 5.5f, cPrintDim);
        txt (g, ox + 446, 79, 90, 10, "PUSH: LOAD", 7, cPrint);
        txt (g, ox + 20, 75, 48, 10, "IN - 1/2X", 7.5f, cPrint); txt (g, ox + 76, 75, 48, 10, "OUT - 2X", 7.5f, cPrint);
        txt (g, ox + 126, 75, 62, 10, "4 BEAT/EXIT", 7.5f, cPrint);
        txt (g, ox + 180, 96, 40, 12, "LOOP", 8.5f, cPrint, juce::Justification::centredLeft);
        txt (g, ox + 136, 121, 40, 8, "RELOOP", 5.5f, cPrintDim);
        txt (g, ox + 318, 76, 72, 10, "8 BAR JUMP", 7.5f, cPrint);
        txt (g, ox + 400, 120, 42, 8, "ABLETON", 5.5f, cPrintDim);
        txt (g, ox + 30, 166, 46, 8, "LATCH", 5.5f, cPrintDim);
        txt (g, ox + 452, 166, 40, 8, "SET 1.1", 5.5f, cPrintDim); txt (g, ox + 497, 166, 36, 8, "VINYL", 5.5f, cPrintDim);
        txt (g, ox + 20, 186, 50, 18, "DECK\nSELECT", 7, cPrint);
        txt (g, ox + 480, 186, 54, 10, "JOG FEEL", 7.5f, cPrint);
        txt (g, ox + 478, 234, 20, 8, "LIGHT", 5.5f, cPrintDim); txt (g, ox + 516, 234, 24, 8, "HEAVY", 5.5f, cPrintDim);
        txt (g, ox + 16, 512, 74, 10, "4 BEAT JUMP", 7, cPrint);
        txt (g, ox + 16, 553, 74, 8, "SHIFT: 16 BEATS", 5.5f, cPrintDim);
        txt (g, ox + 126, 573, 250, 10, "PAD MODE", 8, cPrint);
        g.setColour (cPrintDim); g.drawHorizontalLine (578, ox + 136, ox + 225); g.drawHorizontalLine (578, ox + 278, ox + 344);
        txt (g, ox + 356, 573, 58, 10, "PAGE", 8, cPrint);
        txt (g, ox + 426, 538, 40, 8, "MASTER", 5.5f, cPrintDim);
        txt (g, ox + 418, 594, 56, 9, "TEMPO RESET", 6.5f, cPrint);
        txt (g, ox + 418, 630, 56, 8, "SHIFT: RANGE", 5.5f, cPrintDim);
        txt (g, ox + 418, 694, 56, 8, "SHIFT: MT", 5.5f, cPrintDim);
        txt (g, ox + 470, 738, 54, 12, "TEMPO", 8.5f, cPrint);

        // jog: textured outer ring (static part)
        const juce::Point<float> jc (ox + 275, 345);
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.fillEllipse (circ (jc.x, jc.y + 4, jogR + 4));
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2e2e33), jc.x, jc.y - jogR, juce::Colour (0xff121214), jc.x, jc.y + jogR, false));
        g.fillEllipse (circ (jc.x, jc.y, jogR));
        g.setColour (juce::Colour (0xff0b0b0c));
        for (int k = 0; k < 36; ++k)
        {
            const float a = k * juce::MathConstants<float>::twoPi / 36.0f;
            const auto p = jc.getPointOnCircumference (jogR - 12, a);
            g.fillEllipse (circ (p.x, p.y, 7));
        }
        g.setColour (juce::Colour (0xff3a3a40));
        g.drawEllipse (circ (jc.x, jc.y, jogR - 1), 1.2f);
        // engraved arc text
        g.setFont (Theme::ui (7.0f, true));
        g.setColour (cPrintDim);
        g.drawText ("SHIFT + JOG: SEARCH", juce::Rectangle<float> (jc.x - 150, jc.y - jogR - 2, 120, 10), juce::Justification::centredLeft);

        // tempo slot
        g.setColour (juce::Colour (0xff060607));
        g.fillRoundedRectangle (ox + 494, 478, 6, 246, 3);
        g.setColour (cPrintDim);
        for (int k = 0; k <= 16; ++k)
        {
            const float y = 489 + k * 14.0f;
            g.drawHorizontalLine ((int) y, ox + 482, ox + (k == 8 ? 492.0f : 488.0f));
        }
        g.setColour (cGreen.withAlpha (0.7f));
        g.drawHorizontalLine (601, ox + 480, ox + 492);
    }

    // ---- mixer prints
    {
        const float X = mixX;
        txt (g, X + 120, 4, 270, 24, "VEGA PRODUCTIONS", 15, Theme::gold);
        txt (g, X + 10, 30, 70, 12, "MIC", 9, cPrint);
        txt (g, X + 10, 63, 70, 8, "MIC 1", 6.5f, cPrint); txt (g, X + 10, 107, 70, 8, "MIC 2", 6.5f, cPrint);
        txt (g, X + 10, 154, 70, 8, "HI", 6.5f, cPrint); txt (g, X + 10, 198, 70, 8, "LOW", 6.5f, cPrint);
        txt (g, X + 6, 270, 78, 8, "OFF  ON  TALKOVER", 5.5f, cPrintDim);
        for (int s = 0; s < 4; ++s)
        {
            const float cx = X + stripX[s];
            txt (g, cx - 30, 49, 60, 9, "LINE    A    B", 6, cPrintDim);
            txt (g, cx - 30, 77, 60, 9, "TRIM", 8, cPrint);
            txt (g, cx - 30, 134, 60, 9, "HI", 8, cPrint);
            txt (g, cx - 30, 191, 60, 9, "MID", 8, cPrint);
            txt (g, cx - 30, 248, 60, 9, "LOW", 8, cPrint);
            txt (g, cx - 30, 318, 60, 10, "COLOR", 8, cPrint);
            txt (g, cx - 32, 376, 20, 8, "LOW", 5.5f, cPrintDim); txt (g, cx + 12, 376, 20, 8, "HI", 5.5f, cPrintDim);
            txt (g, cx - 30, 408, 60, 18, juce::String (stripChannel[s] + 1), 16, Theme::text);
            // fader slot + scale
            g.setColour (juce::Colour (0xff050506));
            g.fillRoundedRectangle (cx - 3, 494, 6, 106, 3);
            g.setColour (cPrintDim);
            for (int k = 0; k <= 10; ++k)
            {
                const float y = 499 + k * 9.6f;
                g.drawHorizontalLine ((int) y, cx - 24, cx - 18); g.drawHorizontalLine ((int) y, cx + 18, cx + 24);
            }
            txt (g, cx - 30, 616, 60, 8, "A  THRU  B", 6, cPrintDim);
            // meter frame
            g.setColour (juce::Colour (0xff050506));
            g.fillRect (cx - 39.0f, 128.0f, 7.0f, 172.0f);
        }
        txt (g, X + 120, 646, 270, 10, "CROSSFADER ASSIGN", 7.5f, cPrint);
        g.setColour (cPrintDim);
        g.drawHorizontalLine (651, X + 100, X + 160); g.drawHorizontalLine (651, X + 350, X + 410);
        txt (g, X + 150, 694, 20, 26, "A", 13, cPrint); txt (g, X + 340, 694, 20, 26, "B", 13, cPrint);
        g.setColour (juce::Colour (0xff050506));
        g.fillRoundedRectangle (X + 185, 705, 140, 6, 3);
        for (int k = 0; k <= 10; ++k)
        {
            const float x = X + 186 + k * 13.8f;
            g.setColour (cPrintDim);
            g.drawVerticalLine ((int) x, 694, 700); g.drawVerticalLine ((int) x, 716, 722);
        }
        txt (g, X + 430, 20, 70, 10, "MASTER LEVEL", 7, cPrint);
        txt (g, X + 430, 82, 70, 10, "BOOTH LEVEL", 7, cPrint);
        txt (g, X + 422, 126, 86, 8, "L  dB  R", 6, cPrintDim);
        g.setColour (juce::Colour (0xff050506));
        g.fillRect (X + 448.0f, 136.0f, 12.0f, 140.0f);
        g.fillRect (X + 470.0f, 136.0f, 12.0f, 140.0f);
        txt (g, X + 6, 316, 80, 10, "SOUND COLOR FX", 7, cPrint);
        txt (g, X + 428, 320, 74, 10, "FX PART SELECT", 7, cPrint);
        txt (g, X + 10, 412, 70, 12, "SAMPLER", 9, cPrint);
        txt (g, X + 6, 456, 78, 10, "SAMPLER VOL", 7.5f, cPrint);
        txt (g, X + 6, 514, 78, 12, "HEADPHONES", 8.5f, cPrint);
        txt (g, X + 10, 530, 70, 8, "MIX", 7, cPrint);
        txt (g, X + 18, 576, 30, 8, "CUE", 5.5f, cPrintDim); txt (g, X + 44, 576, 40, 8, "MASTER", 5.5f, cPrintDim);
        txt (g, X + 10, 592, 70, 8, "LEVEL", 7, cPrint);
        txt (g, X + 6, 680, 80, 10, "PERFORMANCE", 7.5f, cPrint);
        txt (g, X + 6, 690, 80, 10, "DJ CONTROLLER", 7.5f, cPrint);
        txt (g, X + 6, 704, 80, 18, "VEGA DJ-4", 13, Theme::text);
        txt (g, X + 430, 410, 70, 12, "BEAT FX", 9.5f, cPrint);
        txt (g, X + 430, 486, 70, 8, "", 6, cPrintDim);
        txt (g, X + 437, 552, 56, 8, "", 6, cPrintDim);
        txt (g, X + 430, 627, 70, 9, "LEVEL/DEPTH", 7, cPrint);
        txt (g, X + 430, 734, 70, 9, "ON/OFF", 7, cPrint);
        txt (g, X + 428, 744, 74, 8, "SHIFT: RELEASE FX", 5.5f, cPrintDim);
    }
}

// =====================================================================  controls
namespace
{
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
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.fillEllipse (r.translated (0, 2).expanded (1));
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
            if (lit) glow (g, r, lc, 3, false);
            g.setColour (down ? juce::Colour (0xff060607) : juce::Colour (0xff141416));
            g.fillRoundedRectangle (r, 3);
            g.setColour (lit ? lc : (over ? juce::Colour (0xff6a6a72) : juce::Colour (0xff3a3a40)));
            g.drawRoundedRectangle (r.reduced (0.5f), 3, lit ? 1.4f : 1.0f);
            const float fs = juce::jlimit (5.5f, 9.0f, r.getHeight() * (label.containsChar ('\n') ? 0.36f : 0.55f));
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
            const bool ringStyle = rad > 15;      // loop / cue / play / FX ON: lit ring
            if (lit) glow (g, r, lc, 0, true);
            g.setColour (juce::Colours::black.withAlpha (0.5f));
            g.fillEllipse (r.translated (0, 2));
            if (ringStyle)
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
                if (label.isNotEmpty())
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
            g.setColour (juce::Colours::black.withAlpha (0.6f));
            g.fillRoundedRectangle (r.translated (0, 2), 5);
            if (has && bright) glow (g, r, pc, 5, false);
            g.setColour (has ? pc.withMultipliedAlpha (bright ? 1.0f : 0.85f) : juce::Colour (0xff2c2c31));
            g.fillRoundedRectangle (r, 5);
            const auto in = r.reduced (3.0f);
            g.setGradientFill (juce::ColourGradient (bright && has ? pc.withAlpha (0.55f) : juce::Colour (0xff1d1d21), in.getX(), in.getY(),
                                                     juce::Colour (0xff09090a), in.getRight(), in.getBottom(), false));
            g.fillRoundedRectangle (in, 3.5f);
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
            g.setColour (juce::Colours::black.withAlpha (0.6f));
            g.fillEllipse (c.r.translated (0, 3).expanded (2));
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
            g.setColour (juce::Colours::black.withAlpha (0.5f));
            g.fillRoundedRectangle (cap.translated (0, 3), 3);
            g.setGradientFill (juce::ColourGradient (over || down ? juce::Colour (0xff5a5a62) : juce::Colour (0xff45454c), cap.getX(), cap.getY(), juce::Colour (0xff17171a), cap.getX(), cap.getBottom(), false));
            g.fillRoundedRectangle (cap, 3);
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
            g.setColour (juce::Colours::black.withAlpha (0.5f));
            g.fillRoundedRectangle (cap.translated (0, 3), 3);
            g.setGradientFill (juce::ColourGradient (over || down ? juce::Colour (0xff5a5a62) : juce::Colour (0xff45454c), cap.getX(), cap.getY(), juce::Colour (0xff17171a), cap.getX(), cap.getBottom(), false));
            g.fillRoundedRectangle (cap, 3);
            g.setColour (juce::Colours::white);
            g.fillRect (cap.getCentreX() - 1.0f, cap.getY() + 3, 2.0f, cap.getHeight() - 6);
            break;
        }
        case Kind::sw3:
        {
            const int pos = (int) (c.get ? c.get() : 0.0f);
            g.setColour (juce::Colour (0xff050506));
            g.fillRoundedRectangle (c.r, 3);
            g.setColour (juce::Colour (0xff3a3a40));
            g.drawRoundedRectangle (c.r.reduced (0.5f), 3, 1);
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
    const float R = jogDispR;
    const auto disp = circ (ctr.x, ctr.y, R);

    // everything that only changes with the deck / touch / sync state is drawn once into an image (cheap to redraw per frame)
    const float px = scale * juce::jmax (1.0f, staticScale);
    const float RR = jogLedR + 14;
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
        // LED ring
        for (int k = 4; k >= 1; --k)
        {
            lg.setColour (col.withAlpha ((touched ? 0.12f : 0.07f) * (5 - k)));
            lg.drawEllipse (circ (ctr.x, ctr.y, jogLedR + 1), (float) k * 3.0f);
        }
        lg.setColour (col.withAlpha (touched ? 1.0f : 0.8f));
        lg.drawEllipse (circ (ctr.x, ctr.y, jogLedR + 1), 2.2f);
        // platter
        lg.setGradientFill (juce::ColourGradient (juce::Colour (0xff1c1c20), ctr.x - 80, ctr.y - 120, juce::Colour (0xff060607), ctr.x + 80, ctr.y + 120, false));
        lg.fillEllipse (circ (ctr.x, ctr.y, jogLedR - 3));
        lg.setColour (juce::Colours::white.withAlpha (0.03f));
        for (int k = 0; k < 3; ++k) lg.drawEllipse (circ (ctr.x, ctr.y, jogDispR + 20 + k * 9.0f), 0.8f);
        // bezel: DECK, deck numbers, SYNC / BEAT SYNC / MASTER
        lg.setGradientFill (juce::ColourGradient (juce::Colour (0xff3a3a40), ctr.x, ctr.y - R - 14, juce::Colour (0xff121214), ctr.x, ctr.y + R + 14, false));
        lg.fillEllipse (disp.expanded (14));
        lg.setColour (juce::Colours::black);
        lg.fillEllipse (disp);
        const int other = di < 2 ? di + 2 : di - 2;
        txtC (lg, ctr.x, ctr.y - R - 7, "DECK", 6.5f, cPrint);
        const auto pl = ctr.getPointOnCircumference (R + 7, -0.5f), pr = ctr.getPointOnCircumference (R + 7, 0.5f);
        txtC (lg, pl.x, pl.y, juce::String (other + 1), 8.5f, cPrintDim);
        txtC (lg, pr.x, pr.y, juce::String (di + 1), 9.5f, col);
        auto arcText = [&] (const juce::String& s, float angle, juce::Colour tc)
        {
            const auto p = ctr.getPointOnCircumference (R + 7, angle);
            lg.saveState();
            lg.addTransform (juce::AffineTransform::rotation (angle - juce::MathConstants<float>::pi, p.x, p.y));
            txtC (lg, p.x, p.y, s, 6.0f, tc);
            lg.restoreState();
        };
        arcText ("SYNC", juce::MathConstants<float>::pi * 1.22f, d.sync.load() ? cBlue.brighter (0.3f) : cPrintDim);
        arcText ("BEAT SYNC", juce::MathConstants<float>::pi, cPrint);
        arcText ("MASTER", juce::MathConstants<float>::pi * 0.78f, d.syncMaster.load() ? cOrange : cPrintDim);
    }
    g.drawImage (layer, layerArea);

    // platter marker (turns with the music, 33 1/3 rpm)
    {
        const auto m = ctr.getPointOnCircumference (jogLedR - 14, rot);
        g.setColour (col.withAlpha (0.9f));
        g.fillEllipse (circ (m.x, m.y, 3.0f));
    }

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
        const float ps = scale * juce::jmax (1.0f, staticScale);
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
        const auto tip = ctr.getPointOnCircumference (R - 6, rot);
        g.setColour (juce::Colours::white.withAlpha (0.55f));
        g.drawLine (juce::Line<float> (ctr, tip), 2.5f);
        g.fillEllipse (circ (ctr.x, ctr.y, 3.0f));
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
        column (mixX + stripX[s] - 38, 130, 5, 168, engine.channels[(size_t) stripChannel[s]].peak.load());
    column (mixX + 449, 138, 10, 136, engine.masterPeakL.load());
    column (mixX + 471, 138, 10, 136, engine.masterPeakR.load());
    if (engine.micMode.load() != 0) column (mixX + 74, 80, 4, 160, engine.micPeak.load());
}

void ControllerSkin::drawBeatFxDisplay (juce::Graphics& g)
{
    const juce::Rectangle<float> r (mixX + 430, 425, 70, 42);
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
