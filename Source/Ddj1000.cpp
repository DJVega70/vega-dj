#include "Ddj1000.h"
#include "Theme.h"

namespace
{
    // Pad notes: mode base + pad (0-3 top row, 4-7 bottom row) + 8 on PAGE 2. Shifted pads come on the next channel.
    constexpr int modeBase[8] { 0x00, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70 };
    // Pad mode buttons (deck channel), in PadMode order: HOT CUE, PAD FX1, BEAT JUMP, SAMPLER, [SHIFT] KEYBOARD, PAD FX2, BEAT LOOP, KEY SHIFT
    constexpr int modeButton[8] { 0x1B, 0x1E, 0x20, 0x22, 0x69, 0x6B, 0x6D, 0x6F };

    const double loopSizes[2][8] { { 0.25, 0.5, 1, 2, 4, 8, 16, 32 }, { 1.0 / 32, 1.0 / 16, 1.0 / 8, 0.25, 0.5, 1, 2, 4 } };
    const int jumpSizes[8] { -1, -2, -4, -8, 1, 2, 4, 8 };   // top row back, bottom row forward

    struct PadFxDef { fx::BeatType type; int frac; float level; const char* name; };
    // fraction index: 0 1/16, 1 1/8, 2 1/4, 3 1/2, 4 3/4, 5 1, 6 2, 7 4, 8 8, 9 16
    const PadFxDef padFxTable[2][2][8] {
        { // PAD FX1
          { { fx::BeatType::roll, 0, 1, "ROLL 1/16" }, { fx::BeatType::roll, 1, 1, "ROLL 1/8" }, { fx::BeatType::roll, 2, 1, "ROLL 1/4" }, { fx::BeatType::roll, 3, 1, "ROLL 1/2" },
            { fx::BeatType::echo, 3, 0.8f, "ECHO 1/2" }, { fx::BeatType::echo, 4, 0.8f, "ECHO 3/4" }, { fx::BeatType::trans, 2, 1, "TRANS 1/4" }, { fx::BeatType::trans, 1, 1, "TRANS 1/8" } },
          { { fx::BeatType::reverb, 5, 0.8f, "REVERB" }, { fx::BeatType::flanger, 6, 0.8f, "FLANGER" }, { fx::BeatType::phaser, 7, 0.8f, "PHASER" }, { fx::BeatType::lowCutEcho, 3, 0.7f, "LC ECHO" },
            { fx::BeatType::spiral, 3, 0.8f, "SPIRAL" }, { fx::BeatType::pitch, 5, 0.75f, "PITCH UP" }, { fx::BeatType::enigmaJet, 7, 0.8f, "ENIGMA" }, { fx::BeatType::mobiusTri, 5, 0.8f, "MOBIUS" } } },
        { // PAD FX2
          { { fx::BeatType::roll, 5, 1, "ROLL 1" }, { fx::BeatType::roll, 6, 1, "ROLL 2" }, { fx::BeatType::slipRoll, 3, 1, "S.ROLL 1/2" }, { fx::BeatType::slipRoll, 2, 1, "S.ROLL 1/4" },
            { fx::BeatType::echo, 5, 0.9f, "ECHO 1" }, { fx::BeatType::mtDelay, 3, 0.8f, "MT DELAY" }, { fx::BeatType::pitch, 5, 0.25f, "PITCH DN" }, { fx::BeatType::mobiusSaw, 6, 0.8f, "MOBIUS SAW" } },
          { { fx::BeatType::reverb, 5, 1.0f, "BIG VERB" }, { fx::BeatType::flanger, 8, 1.0f, "FLANGE 8" }, { fx::BeatType::phaser, 9, 1.0f, "PHASE 16" }, { fx::BeatType::trans, 3, 1, "TRANS 1/2" },
            { fx::BeatType::echo, 2, 0.9f, "ECHO 1/4" }, { fx::BeatType::spiral, 2, 0.9f, "SPIRAL 1/4" }, { fx::BeatType::enigmaJet, 9, 1.0f, "JET 16" }, { fx::BeatType::lowCutEcho, 5, 0.9f, "LC ECHO 1" } } }
    };

    int keyShiftFor (int pad, int page)
    {
        const int base = page == 0 ? 1 : 5;
        return pad < 4 ? base + pad : -(base + (pad - 4));
    }
    int keyboardFor (int pad, int page) { return page == 0 ? pad : pad - 8; }
}

Ddj1000::Ddj1000 (Engine& e) : juce::Thread ("DDJ-1000 feedback"), engine (e)
{
    for (auto& m : padMode) m.store (hotCue);
    for (auto& p : padPage) p.store (0);
    activeDeck[0].store (0);
    activeDeck[1].store (1);
    startTimerHz (2);            // connection check only; LEDs + jog screens run on their own thread
    startThread (juce::Thread::Priority::high);
}

Ddj1000::~Ddj1000()
{
    stopTimer();
    stopThread (2000);
    disconnect();
}

void Ddj1000::run()
{
    while (! threadShouldExit())
    {
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        if (connected.load())
        {
            std::lock_guard<std::recursive_mutex> lock (io);
            ++tick;
            updateLeds();
        }
        const int spent = (int) (juce::Time::getMillisecondCounterHiRes() - t0);
        wait (juce::jmax (2, 25 - spent));    // ~40 updates a second: smooth jog screens without flooding the DDJ's USB
    }
}

// ---------------------------------------------------------------- connection
void Ddj1000::tryConnect()
{
    std::lock_guard<std::recursive_mutex> lock (io);
    auto matches = [] (const juce::String& n) { return n.containsIgnoreCase ("DDJ-1000") || n.containsIgnoreCase ("DDJ1000"); };
    const auto ins = juce::MidiInput::getAvailableDevices();
    const auto outs = juce::MidiOutput::getAvailableDevices();

    if (input != nullptr)
    {
        bool still = false;
        for (auto& d : ins) if (d.identifier == input->getIdentifier()) still = true;
        if (! still) disconnect();
        return;
    }
    for (auto& d : ins)
    {
        if (! matches (d.name)) continue;
        input = juce::MidiInput::openDevice (d.identifier, this);
        if (input == nullptr) continue;
        for (auto& o : outs)
            if (matches (o.name)) { output = juce::MidiOutput::openDevice (o.identifier); break; }
        deviceName = d.name;
        input->start();
        ledCache.clear();
        connected.store (true);
        engine.hardwareMasterFx.store (true);
        // "PC APP connect": asks the unit to send the current position of every fader and knob
        send (0x9F, 0x09, 0x7F, true);
        for (int n = 0; n < 4; ++n) send (0x90 + n, 0x5D, 0x00, true);   // show jog display info
        return;
    }
}

void Ddj1000::disconnect()
{
    std::lock_guard<std::recursive_mutex> lock (io);
    if (input != nullptr) input->stop();
    input.reset();
    output.reset();
    connected.store (false);
    engine.hardwareMasterFx.store (false);
}

void Ddj1000::send (int status, int d1, int d2, bool force)
{
    if (output == nullptr) return;
    const int key = (status << 8) | d1;
    if (! force)
    {
        auto it = ledCache.find (key);
        if (it != ledCache.end() && it->second == d2) return;
    }
    ledCache[key] = d2;
    output->sendMessageNow (juce::MidiMessage ((juce::uint8) status, (juce::uint8) d1, (juce::uint8) juce::jlimit (0, 127, d2)));
}

void Ddj1000::timerCallback()
{
    // looking for the DDJ: every 2 s; once connected only every 6 s (listing MIDI devices is slow on Windows)
    static int n = 0;
    if (! connected.load() || ++n % 12 == 0) tryConnect();
}

// ---------------------------------------------------------------- input
void Ddj1000::handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& m)
{
    const auto* raw = m.getRawData();
    if (m.getRawDataSize() < 3) return;
    const int status = raw[0] & 0xF0, ch = raw[0] & 0x0F, d1 = raw[1], d2 = raw[2];
    lastMidi.store ((raw[0] << 16) | (d1 << 8) | d2);
    if (learn != nullptr && learn->handle (deviceName, m)) return;

    if (status == 0x90 || status == 0x80)
    {
        const bool on = status == 0x90 && d2 > 0;
        if (ch <= 3) handleDeckNote (ch, d1, on);
        else if (ch == 4) handleFxNote (d1, on);
        else if (ch == 6) handleBrowserNote (d1, on);
        else if (ch >= 7 && ch <= 14)
        {
            const int deck = (ch - 7) / 2;
            const bool shift = ((ch - 7) % 2) == 1;
            const int mode = d1 >> 4, page = (d1 >> 3) & 1, pad = d1 & 7;
            if (on) { padMode[(size_t) deck].store (mode); padPage[(size_t) deck].store (page); }
            padAction (engine, deck, mode, pad, page, shift, on);
        }
    }
    else if (status == 0xB0)
    {
        if (ch <= 3) handleDeckCC (ch, d1, d2);
        else if (ch == 4)
        {
            if (d1 == 0x02) msb[4][0x02] = d2;
            if (d1 == 0x22) engine.beatLevel.store (((msb[4][0x02] << 7) | d2) / 16383.0f);
        }
        else if (ch == 6) handleBrowserCC (d1, d2);
    }
}

void Ddj1000::handleDeckNote (int n, int note, bool on)
{
    auto& d = *engine.decks[(size_t) n];
    auto& chn = engine.channels[(size_t) n];
    using C = Deck::Cmd;
    switch (note)
    {
        case 0x0B: case 0x47: if (on) d.post (C::playToggle); break;
        case 0x0C: d.post (on ? C::cueDown : C::cueUp); break;
        case 0x48: if (on) d.post (C::jumpStart); break;
        case 0x58: if (on) engine.toggleSync (n); break;
        case 0x5C: if (on) engine.setSyncMaster (d.syncMaster.load() ? -1 : n); break;
        case 0x1A: if (on) d.keylock.store (! d.keylock.load()); break;
        case 0x60: if (on) d.tempoRange.store ((d.tempoRange.load() + 1) % 4); break;
        case 0x65: if (on) juce::MessageManager::callAsync ([this, n] { engine.keySync (n); }); break;
        case 0x64: case 0x1F: if (on) d.keyShift.store (0); break;
        case 0x10: if (on) { if (d.loopAdjustMode.load() == 1) d.loopAdjustMode.store (0); else d.post (C::loopIn); } break;
        case 0x4C: if (on) d.loopAdjustMode.store (d.loopAdjustMode.load() == 1 ? 0 : 1); break;
        case 0x11: if (on) { if (d.loopAdjustMode.load() == 2) d.loopAdjustMode.store (0); else d.post (C::loopOut); } break;
        case 0x4D: if (on) d.loopAdjustMode.store (d.loopAdjustMode.load() == 2 ? 0 : 2); break;
        case 0x14: if (on) { d.loopAdjustMode.store (0); d.post (C::fourBeatExit); } break;
        case 0x50: if (on) d.post (C::reloop); break;
        case 0x39: if (on) d.post (C::gridDownbeat); break;      // SHIFT + QUANTIZE: set 1.1 at the playhead
        case 0x35: if (on) { const bool q = ! d.quantize.load(); for (auto& x : engine.decks) x->quantize.store (q); } break;
        case 0x40: if (on) d.slip.store (! d.slip.load()); break;
        case 0x17: if (on) d.vinyl.store (! d.vinyl.load()); break;
        case 0x15: d.post (on ? C::reverseDown : C::reverseUp); break;
        case 0x38: if (on) d.post (C::reverseLatch); break;
        case 0x5E: if (on) d.post (C::jumpStart); break;
        case 0x5F: if (on) juce::MessageManager::callAsync ([this, n] { if (onLoadNext) onLoadNext (n); }); break;
        case 0x70: d.post (C::searchHold, on ? -1 : 0); break;
        case 0x71: d.post (C::searchHold, on ? 1 : 0); break;
        case 0x51: if (on) d.post (C::memoryPrev); break;
        case 0x53: if (on) d.post (C::memoryNext); break;
        case 0x3D: if (on) d.post (C::memoryStore); break;
        case 0x3E: if (on) d.post (C::memoryDelete); break;
        case 0x36: case 0x67: d.jogTouch.store (on); break;
        case 0x72:
        {
            // DECK SELECT press: always sent on MIDI ch 3 (left) / ch 4 (right) and means "flip this side".
            // The DDJ also sends 9n 3C on the deck it switched to (handled below), so a flip right after that is skipped.
            if (! on) break;
            const auto side = (size_t) (n % 2);
            const auto now = juce::Time::getMillisecondCounter();
            if (now - lastDeckDirect[side] > 250)
            {
                const int cur = activeDeck[side].load();
                activeDeck[side].store (cur < 2 ? cur + 2 : cur - 2);
                lastDeckSelectOn[side] = now;
            }
            break;
        }
        case 0x3C:   // the deck the DDJ is now on (what rekordbox reads): sets the side directly
            if (on)
            {
                activeDeck[(size_t) (n % 2)].store (n);
                lastDeckDirect[(size_t) (n % 2)] = juce::Time::getMillisecondCounter();
            }
            break;
        case 0x54: if (on) chn.cue.store (! chn.cue.load()); break;
        case 0x16: if (on) chn.xf.store (0); break;
        case 0x1D: if (on) chn.xf.store (1); break;
        case 0x18: if (on) chn.xf.store (2); break;
        case 0x55: if (on) chn.usbSource.store (true); break;      // USB A
        case 0x56: case 0x57: if (on) chn.usbSource.store (false); break;   // LINE/PHONO, USB B: hardware / other app
        default:
            for (int m = 0; m < 8; ++m)
                if (note == modeButton[m] && on) { padMode[(size_t) n].store (m); break; }
            break;
    }
}

void Ddj1000::handleDeckCC (int n, int cc, int v)
{
    auto& d = *engine.decks[(size_t) n];
    auto& c = engine.channels[(size_t) n];
    using C = Deck::Cmd;
    const int delta = v - 64;
    switch (cc)
    {
        case 0x22: d.jogScratchTicks.fetch_add (delta); return;   // top, vinyl on
        case 0x23: d.jogBendTicks.fetch_add (delta); return;      // top, vinyl off
        case 0x21: d.jogBendTicks.fetch_add (delta); return;      // outer ring
        case 0x29: d.jogSearchTicks.fetch_add (delta); return;    // SEARCH + top
        case 0x1F: d.post (C::gridBpm, 0, delta * 0.5); return;   // SHIFT + top: grid interval
        case 0x26: d.post (C::gridSlide, 0, (double) delta); return;   // SHIFT + outer: slide grid
        default: break;
    }
    if (cc < 0x20) { msb[n][cc] = v; return; }
    const int hi = msb[n][cc - 0x20];
    const float val = ((hi << 7) | v) / 16383.0f;
    switch (cc - 0x20)
    {
        case 0x00: case 0x05:
        {
            float t = (val - 0.5f) * 2.0f;
            if (std::abs (t) < 0.004f) t = 0.0f;
            d.tempo.store (t);
            break;
        }
        case 0x13: c.fader.store (val); break;
        case 0x04: c.trim.store (val); break;
        case 0x07: c.hi.store (val); break;
        case 0x0B: c.mid.store (val); break;
        case 0x0F: c.low.store (val); break;
        default: break;
    }
}

void Ddj1000::handleBrowserNote (int note, bool on)
{
    if (! on)
    {
        if (note == 0x63 || note == 0x69) return;
        return;
    }
    auto async = [] (std::function<void()> f) { juce::MessageManager::callAsync (std::move (f)); };
    switch (note)
    {
        case 0x46: case 0x5D: async ([this] { if (onLoad) onLoad (0); }); break;
        case 0x47: case 0x6D: async ([this] { if (onLoad) onLoad (1); }); break;
        case 0x48: case 0x5E: async ([this] { if (onLoad) onLoad (2); }); break;
        case 0x49: case 0x6F: async ([this] { if (onLoad) onLoad (3); }); break;
        case 0x65: case 0x66: async ([this] { if (onBack) onBack(); }); break;
        case 0x7A: case 0x67: case 0x68: async ([this] { if (onView) onView(); }); break;
        case 0x63: hardwareMasterCue.store (! hardwareMasterCue.load()); if (! engine.hardwareHeadphones.load()) engine.masterCue.store (hardwareMasterCue.load()); break;
        case 0x69: engine.samplerCue.store (! engine.samplerCue.load()); break;
        case 0x00: engine.colorType.store ((int) fx::ColorType::dubEcho); break;
        case 0x01: engine.colorType.store ((int) fx::ColorType::pitch); break;
        case 0x02: engine.colorType.store ((int) fx::ColorType::noise); break;
        case 0x03: engine.colorType.store ((int) fx::ColorType::filter); break;
        default: break;
    }
}

void Ddj1000::handleBrowserCC (int cc, int v)
{
    if (cc == 0x40 || cc == 0x64)
    {
        int delta = v < 64 ? v : v - 128;
        if (cc == 0x64) delta *= 10;
        juce::MessageManager::callAsync ([this, delta] { if (onBrowse) onBrowse (delta); });
        return;
    }
    if (cc < 0x20) { msb[6][cc] = v; return; }
    const float val = ((msb[6][cc - 0x20] << 7) | v) / 16383.0f;
    switch (cc - 0x20)
    {
        case 0x1F: engine.crossfader.store (val); break;
        case 0x0C: if (! engine.hardwareHeadphones.load()) engine.headMix.store (val); break;   // analogue on the DDJ's own sound card
        case 0x03: engine.samplerVol.store (val); break;
        case 0x17: case 0x18: case 0x19: case 0x1A: engine.channels[(size_t) (cc - 0x20 - 0x17)].color.store (val); break;
        default: break;   // MASTER / BOOTH / HEADPHONES LEVEL and MIC EQ are analog on the unit
    }
}

void Ddj1000::handleFxNote (int note, bool on)
{
    if (! on) return;
    if (note >= 0x20 && note <= 0x2D) { engine.beatType.store (note - 0x20); return; }
    if (note >= 0x10 && note <= 0x16) { engine.beatChannel.store (note - 0x10); return; }
    switch (note)
    {
        case 0x4A: engine.beatFrac.store (juce::jmax (0, engine.beatFrac.load() - 1)); break;
        case 0x4B: engine.beatFrac.store (juce::jmin (fx::numBeatFractions - 1, engine.beatFrac.load() + 1)); break;
        case 0x47: engine.beatOn.store (! engine.beatOn.load()); break;
        default: break;
    }
}

// ---------------------------------------------------------------- pads (shared with the screen)
void Ddj1000::padAction (Engine& e, int deck, int mode, int pad, int page, bool shift, bool pressed)
{
    auto& d = *e.decks[(size_t) deck];
    using C = Deck::Cmd;
    page &= 1; pad &= 7;
    switch (mode)
    {
        case hotCue:
        {
            const int i = pad + page * 8;
            if (pressed) d.post (shift ? C::hotDelete : C::hotDown, i);
            else d.post (C::hotUp, i);
            break;
        }
        case beatLoop:
            if (shift)
            {
                // SHIFT + pad: momentary loop roll
                d.padFxType.store ((int) fx::BeatType::roll);
                d.padFxBeats.store (juce::jlimit (0, 9, pad + 1));
                d.padFxLevel.store (1.0f);
                d.padFxOn.store (pressed);
            }
            else if (pressed) d.post (C::autoLoop, 0, loopSizes[page][pad]);
            break;
        case beatJump:
            if (pressed) d.post (C::beatJump, 0, jumpSizes[pad] * (page == 0 ? 1 : 16));
            break;
        case samplerMode:
        {
            auto& s = e.sampler[(size_t) (pad + page * 8)];
            if (pressed) { if (shift) s.stop.store (1); else s.trigger.store (1); }
            break;
        }
        case keyboard:
            if (shift) { if (pressed) d.keyShift.store (0); }
            else if (pressed) d.post (C::keyboardDown, keyboardFor (pad, page));
            else d.post (C::keyboardUp);
            break;
        case keyShiftMode:
            if (pressed) d.keyShift.store (shift ? 0 : keyShiftFor (pad, page));
            break;
        case padFx1:
        case padFx2:
        {
            const auto& def = padFxTable[mode == padFx1 ? 0 : 1][page][pad];
            if (pressed)
            {
                d.padFxType.store ((int) def.type);
                d.padFxBeats.store (def.frac);
                d.padFxLevel.store (def.level);
                d.padFxOn.store (true);
            }
            else d.padFxOn.store (false);
            break;
        }
        default: break;
    }
}

juce::String Ddj1000::padLabel (int mode, int pad, int page)
{
    page &= 1; pad &= 7;
    switch (mode)
    {
        case hotCue: return juce::String::charToString ((juce::juce_wchar) ('A' + pad + page * 8));
        case beatLoop:
        {
            const double s = loopSizes[page][pad];
            return s >= 1 ? juce::String ((int) s) : "1/" + juce::String ((int) std::lround (1.0 / s));
        }
        case beatJump: return juce::String (jumpSizes[pad] < 0 ? "<" : ">") + juce::String (std::abs (jumpSizes[pad]) * (page == 0 ? 1 : 16));
        case samplerMode: return "S" + juce::String (pad + page * 8 + 1);
        case keyboard: { const int k = keyboardFor (pad, page); return (k > 0 ? "+" : "") + juce::String (k); }
        case keyShiftMode: { const int k = keyShiftFor (pad, page); return (k > 0 ? "+" : "") + juce::String (k); }
        case padFx1: return padFxTable[0][page][pad].name;
        case padFx2: return padFxTable[1][page][pad].name;
        default: return {};
    }
}

juce::Colour Ddj1000::padColour (Engine& e, int deck, int mode, int pad, int page)
{
    auto& d = *e.decks[(size_t) deck];
    page &= 1; pad &= 7;
    switch (mode)
    {
        case hotCue:
        {
            const int i = pad + page * 8;
            if (d.pendingCue.load() == i)   // pre-triggered: blinks until its beat
                return (juce::Time::getMillisecondCounter() / 120) % 2 == 0 ? Theme::hotCue (i) : Theme::hotCue (i).withAlpha (0.35f);
            return d.hotSec[(size_t) i].load() >= 0 ? Theme::hotCue (i) : juce::Colour();
        }
        case beatLoop:
        {
            auto t = d.track();
            const bool active = d.looping.load() && t != nullptr && t->bpm > 0
                             && std::abs (t->beatAt (d.loopOutSec.load()) - t->beatAt (d.loopInSec.load()) - loopSizes[page][pad]) < 0.01;
            return active ? Theme::green : Theme::green.withAlpha (0.35f);
        }
        case beatJump: return Theme::deck (deck).withAlpha (jumpSizes[pad] < 0 ? 0.55f : 0.9f);
        case samplerMode:
        {
            auto& s = e.sampler[(size_t) (pad + page * 8)];
            if (s.ui == nullptr) return {};
            return s.playing.load() ? Theme::yellow : Theme::purple;
        }
        case keyboard: return d.keyShift.load() == keyboardFor (pad, page) ? Theme::yellow : Theme::orange.withAlpha (0.5f);
        case keyShiftMode: return d.keyShift.load() == keyShiftFor (pad, page) ? Theme::yellow : Theme::accent.withAlpha (0.5f);
        case padFx1: case padFx2: return Theme::red.withAlpha (0.6f);
        default: return {};
    }
}

int Ddj1000::pioneerColour (juce::Colour c)
{
    // The DDJ-1000 pads take a colour number (1-127). The table below follows the hue order of rekordbox's
    // pad colours; if a colour looks off on your unit, adjust here.
    if (c.isTransparent() || c.getAlpha() == 0) return 0;
    const float h = c.getHue();
    static const struct { float hue; int code; } table[] {
        { 0.00f, 0x2A }, { 0.05f, 0x2D }, { 0.10f, 0x2F }, { 0.16f, 0x31 }, { 0.30f, 0x01 + 0x1D }, { 0.45f, 0x18 },
        { 0.55f, 0x10 }, { 0.62f, 0x09 }, { 0.70f, 0x01 }, { 0.80f, 0x3A }, { 0.90f, 0x38 }, { 1.00f, 0x2A } };
    int best = 0x2A; float bestD = 2.0f;
    for (auto& t : table)
        if (std::abs (t.hue - h) < bestD) { bestD = std::abs (t.hue - h); best = t.code; }
    return best;
}

// ---------------------------------------------------------------- LEDs + jog displays
void Ddj1000::updateLeds()
{
    for (int n = 0; n < 4; ++n)
    {
        auto& d = *engine.decks[(size_t) n];
        auto& c = engine.channels[(size_t) n];
        const int st = 0x90 + n;
        const bool loaded = d.track() != nullptr;
        const bool playing = d.playing.load();
        const bool blink = (juce::Time::getMillisecondCounter() / 270) % 2 == 0;
        send (st, 0x0B, playing ? 0x7F : (loaded && blink ? 0x7F : 0));
        const bool atCue = std::abs (d.posSec.load() - d.cueSec.load()) < 0.01;
        send (st, 0x0C, ! playing && loaded ? (atCue ? 0x7F : (blink ? 0x7F : 0)) : (playing ? 0x7F : 0));
        send (st, 0x58, d.sync.load() ? 0x7F : 0);
        send (st, 0x1A, d.keylock.load() ? 0x7F : 0);
        send (st, 0x35, d.quantize.load() ? 0x7F : 0);
        send (st, 0x40, d.slip.load() ? 0x7F : 0);
        send (st, 0x15, d.reversing.load() ? 0x7F : 0);
        const bool looping = d.looping.load();
        send (st, 0x10, looping || d.loopAdjustMode.load() == 1 ? 0x7F : 0);
        send (st, 0x11, looping || d.loopAdjustMode.load() == 2 ? 0x7F : 0);
        send (st, 0x14, looping ? 0x7F : 0);
        send (st, 0x54, c.cue.load() ? 0x7F : 0);
        send (st, 0x65, d.keyShift.load() != 0 ? 0x7F : 0);
        const int mode = padMode[(size_t) n].load();
        for (int m = 0; m < 8; ++m) send (st, modeButton[m], m == mode ? 0x7F : 0);

        // pads, both pages of the current mode
        for (int page = 0; page < 2; ++page)
            for (int p = 0; p < 8; ++p)
                send (0x97 + n * 2, modeBase[mode] + page * 8 + p, pioneerColour (padColour (engine, n, mode, p, page)));

        // channel level meter
        send (0xB0 + n, 0x02, juce::jlimit (0, 127, (int) (127.0f * juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (c.peak.load(), -60.0f) + 48.0f) / 48.0f))));

        // jog display
        if (auto t = d.track())
        {
            const double pos = d.posSec.load();
            const int angle = (int) std::fmod (pos * (100.0 / 3.0 / 60.0) * 360.0, 360.0);
            send (0xB0 + n, 0x14, angle >> 7); send (0xB0 + n, 0x34, angle & 127);
            const int bpm10 = juce::jlimit (0, 9999, (int) std::lround (d.effBpm.load() * 10.0));
            send (0xB0 + n, 0x15, bpm10 >> 7); send (0xB0 + n, 0x35, bpm10 & 127);
            const double remain = juce::jmax (0.0, t->lengthSeconds() - pos);
            send (st, 0x42, juce::jmin (99, (int) remain / 60));
            send (st, 0x43, (int) remain % 60);
            send (st, 0x44, 0x7F);
            const double cue = d.cueSec.load();
            const int cueAngle = (int) std::fmod (cue * (100.0 / 3.0 / 60.0) * 360.0, 360.0);
            send (0xB0 + n, 0x17, cueAngle >> 7); send (0xB0 + n, 0x37, cueAngle & 127);
            send (st, 0x59, engine.syncMasterDeck.load() == n ? 0x7F : 0);
            send (st, 0x5A, d.sync.load() ? 0x7F : 0);
            send (st, 0x5B, playing ? 0x01 : 0x00);
        }
    }
    if (! engine.hardwareHeadphones.load()) send (0x96, 0x63, engine.masterCue.load() ? 0x7F : 0);   // with the DDJ's sound card its own LED is right
    send (0x96, 0x69, engine.samplerCue.load() ? 0x7F : 0);
}
