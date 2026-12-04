#include "MidiLearn.h"

namespace
{
    bool isDdj (const juce::String& n) { return n.containsIgnoreCase ("DDJ-1000") || n.containsIgnoreCase ("DDJ1000"); }
}

MidiLearn::MidiLearn (Engine& e) : engine (e)
{
    load();
    startTimer (3000);
    timerCallback();
}

MidiLearn::~MidiLearn()
{
    stopTimer();
    for (auto& in : inputs) in->stop();
}

const std::vector<MidiLearn::Action>& MidiLearn::actions()
{
    static const std::vector<Action> list = []
    {
        std::vector<Action> a;
        for (int d = 1; d <= 4; ++d)
        {
            const auto p = "deck" + juce::String (d) + ".", n = "Deck " + juce::String (d) + "  ";
            a.push_back ({ p + "play", n + "Play / pause" });
            a.push_back ({ p + "cue", n + "Cue" });
            a.push_back ({ p + "sync", n + "Beat sync" });
            a.push_back ({ p + "keylock", n + "Key lock (MT)" });
            a.push_back ({ p + "slip", n + "Slip" });
            a.push_back ({ p + "loop4", n + "4-beat loop / exit" });
            a.push_back ({ p + "loopHalf", n + "Loop 1/2X" });
            a.push_back ({ p + "loopDouble", n + "Loop 2X" });
            a.push_back ({ p + "jumpBack", n + "Beat jump -4" });
            a.push_back ({ p + "jumpFwd", n + "Beat jump +4" });
            for (int h = 1; h <= 8; ++h) a.push_back ({ p + "hot" + juce::String (h), n + "Hot cue " + juce::String::charToString ((juce::juce_wchar) ('A' + h - 1)) });
            a.push_back ({ p + "stemVocal", n + "Stem VOCAL on / off" });
            a.push_back ({ p + "stemInst", n + "Stem INST on / off" });
            a.push_back ({ p + "stemDrums", n + "Stem DRUMS on / off" });
            a.push_back ({ p + "setGrid", n + "SET 1.1 (grid)" });
            a.push_back ({ p + "load", n + "Load selected track" });
            a.push_back ({ p + "tempo", n + "Tempo", true });
        }
        for (int c = 1; c <= 4; ++c)
        {
            const auto p = "ch" + juce::String (c) + ".", n = "Mixer CH" + juce::String (c) + "  ";
            a.push_back ({ p + "fader", n + "Channel fader", true });
            a.push_back ({ p + "trim", n + "Trim", true });
            a.push_back ({ p + "hi", n + "EQ high", true });
            a.push_back ({ p + "mid", n + "EQ mid", true });
            a.push_back ({ p + "low", n + "EQ low", true });
            a.push_back ({ p + "color", n + "Color FX", true });
            a.push_back ({ p + "cue", n + "Headphone cue" });
        }
        a.push_back ({ "mix.crossfader", "Crossfader", true });
        a.push_back ({ "mix.headMix", "Headphones mix", true });
        a.push_back ({ "mix.samplerVol", "Sampler volume", true });
        a.push_back ({ "fx.on", "Beat FX on / off" });
        a.push_back ({ "app.fxStem", "Beat FX target stem (whole / vocal / inst / drums)" });
        a.push_back ({ "app.fusion", "Crossfader Fusion on / off" });
        a.push_back ({ "fx.next", "Beat FX next effect" });
        a.push_back ({ "fx.beatDown", "Beat FX beat <" });
        a.push_back ({ "fx.beatUp", "Beat FX beat >" });
        a.push_back ({ "fx.level", "Beat FX level / depth", true });
        for (int s = 1; s <= 16; ++s) a.push_back ({ "sampler" + juce::String (s), "Sampler pad " + juce::String (s) });
        a.push_back ({ "app.browseUp", "Browser up" });
        a.push_back ({ "app.browseDown", "Browser down" });
        a.push_back ({ "app.browse", "Browser encoder (relative)", true });
        a.push_back ({ "app.automix", "Automix on / off" });
        a.push_back ({ "app.phraseSync", "Phrase sync on / off" });
        a.push_back ({ "app.record", "Record on / off" });
        for (int l = 1; l <= 4; ++l) a.push_back ({ "app.looper" + juce::String (l), "Looper layer " + juce::String (l) + " (record / mute)" });
        a.push_back ({ "app.looperClear", "Looper clear all" });
        a.push_back ({ "app.link", "Ableton Link on / off" });
        a.push_back ({ "app.vst1", "VST FX 1 on / off" });
        a.push_back ({ "app.vst2", "VST FX 2 on / off" });
        return a;
    }();
    return list;
}

juce::File MidiLearn::file()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Vega Productions").getChildFile ("DJ").getChildFile ("midi-learn.json");
}

void MidiLearn::load()
{
    auto v = juce::JSON::parse (file());
    if (auto* arr = v.getArray())
        for (auto& b : *arr)
            if (auto* o = b.getDynamicObject())
                bindings.push_back ({ o->getProperty ("device").toString(), (int) o->getProperty ("status"), (int) o->getProperty ("data1"), o->getProperty ("action").toString() });
}

void MidiLearn::save() const
{
    juce::Array<juce::var> arr;
    for (auto& b : getBindings())
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("device", b.device); o->setProperty ("status", b.status); o->setProperty ("data1", b.data1); o->setProperty ("action", b.action);
        arr.add (juce::var (o));
    }
    file().getParentDirectory().createDirectory();
    file().replaceWithText (juce::JSON::toString (arr, true));
}

std::vector<MidiLearn::Binding> MidiLearn::getBindings() const { const juce::SpinLock::ScopedLockType sl (lock); return bindings; }

juce::String MidiLearn::describe (const juce::String& id) const
{
    for (auto& b : getBindings())
        if (b.action == id)
        {
            const int type = b.status & 0xF0;
            return b.device + "  " + (type == 0xB0 ? "CC " : "Note ") + juce::String (b.data1) + "  ch " + juce::String ((b.status & 0x0F) + 1);
        }
    return {};
}

void MidiLearn::clear (const juce::String& id)
{
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        bindings.erase (std::remove_if (bindings.begin(), bindings.end(), [&id] (const Binding& b) { return b.action == id; }), bindings.end());
    }
    save();
}

void MidiLearn::clearAll()
{
    { const juce::SpinLock::ScopedLockType sl (lock); bindings.clear(); learning = {}; }
    save();
}

juce::StringArray MidiLearn::openDevices() const
{
    juce::StringArray s;
    for (auto& in : inputs) s.add (in->getName());
    return s;
}

void MidiLearn::timerCallback()
{
    // open every MIDI input except the DDJ-1000, and drop ones that were unplugged
    const auto devs = juce::MidiInput::getAvailableDevices();
    inputs.erase (std::remove_if (inputs.begin(), inputs.end(), [&devs] (const std::unique_ptr<juce::MidiInput>& in)
    {
        for (auto& d : devs) if (d.identifier == in->getIdentifier()) return false;
        in->stop();
        return true;
    }), inputs.end());
    for (auto& d : devs)
    {
        if (isDdj (d.name)) continue;
        bool open = false;
        for (auto& in : inputs) if (in->getIdentifier() == d.identifier) open = true;
        if (open) continue;
        if (auto in = juce::MidiInput::openDevice (d.identifier, this)) { in->start(); inputs.push_back (std::move (in)); }
    }
}

void MidiLearn::handleIncomingMidiMessage (juce::MidiInput* src, const juce::MidiMessage& m)
{
    handle (src != nullptr ? src->getName() : juce::String(), m);
}

bool MidiLearn::handle (const juce::String& device, const juce::MidiMessage& m)
{
    if (m.getRawDataSize() < 3) return false;
    const auto* raw = m.getRawData();
    const int status = raw[0], type = status & 0xF0, d1 = raw[1], d2 = raw[2];
    if (type != 0x90 && type != 0x80 && type != 0xB0) return false;
    const int key = (type == 0x80 ? (0x90 | (status & 0x0F)) : status);
    const auto dev = isDdj (device) ? juce::String ("DDJ-1000") : device;

    juce::String action;
    bool swallow = false;
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        if (learning.isNotEmpty())
        {
            if (type == 0x80 || (type == 0x90 && d2 == 0)) return true;        // wait for a press
            if (type == 0xB0 && isDdj (device) && d1 >= 0x20 && d1 < 0x40) return true;   // 14-bit LSB: learn the MSB
            bindings.erase (std::remove_if (bindings.begin(), bindings.end(), [&] (const Binding& b)
                            { return b.action == learning || (b.device == dev && b.status == key && b.data1 == d1); }), bindings.end());
            bindings.push_back ({ dev, key, d1, learning });
            learning = {};
            juce::MessageManager::callAsync ([this] { save(); if (onLearned) onLearned(); });
            return true;
        }
        for (auto& b : bindings)
        {
            if (b.device != dev || b.status != key) continue;
            if (b.data1 == d1) { action = b.action; break; }
            if (type == 0xB0 && isDdj (device) && d1 == b.data1 + 0x20) swallow = true;   // LSB of a learned 14-bit control
        }
    }
    if (action.isEmpty()) return swallow;
    execute (action, m);
    return true;
}

void MidiLearn::execute (const juce::String& action, const juce::MidiMessage& m)
{
    const auto* raw = m.getRawData();
    const int type = raw[0] & 0xF0, d2 = raw[2];
    bool continuous = false;
    for (auto& a : actions()) if (a.id == action) { continuous = a.continuous; break; }
    // buttons can send notes or CCs (127 = down, 0 = up)
    const bool press = (type == 0x90 && d2 > 0) || (type == 0xB0 && ! continuous && d2 >= 64);
    const bool release = type == 0x80 || (type == 0x90 && d2 == 0) || (type == 0xB0 && ! continuous && d2 < 64);
    const float value = type == 0xB0 ? d2 / 127.0f : (press ? 1.0f : 0.0f);
    auto onPress = [press] (auto fn) { if (press) fn(); };
    using C = Deck::Cmd;

    const auto group = action.upToFirstOccurrenceOf (".", false, false);
    const auto what = action.fromFirstOccurrenceOf (".", false, false);

    if (group.startsWith ("deck"))
    {
        const int d = juce::jlimit (0, 3, group.getTrailingIntValue() - 1);
        auto& deck = *engine.decks[(size_t) d];
        if (what == "play") onPress ([&] { deck.post (C::playToggle); });
        else if (what == "cue") { if (press) deck.post (C::cueDown); else if (release) deck.post (C::cueUp); }
        else if (what == "sync") onPress ([&] { engine.toggleSync (d); });
        else if (what == "keylock") onPress ([&] { deck.keylock.store (! deck.keylock.load()); });
        else if (what == "slip") onPress ([&] { deck.slip.store (! deck.slip.load()); });
        else if (what == "loop4") onPress ([&] { deck.post (C::fourBeatExit); });
        else if (what == "loopHalf") onPress ([&] { deck.post (C::loopHalve); });
        else if (what == "loopDouble") onPress ([&] { deck.post (C::loopDouble); });
        else if (what == "jumpBack") onPress ([&] { deck.post (C::beatJump, 0, -4); });
        else if (what == "jumpFwd") onPress ([&] { deck.post (C::beatJump, 0, 4); });
        else if (what.startsWith ("hot")) { const int h = what.getTrailingIntValue() - 1; if (press) deck.post (C::hotDown, h); else if (release) deck.post (C::hotUp, h); }
        else if (what == "stemVocal") onPress ([&] { deck.stemOn[0].store (! deck.stemOn[0].load()); });
        else if (what == "stemInst") onPress ([&] { deck.stemOn[1].store (! deck.stemOn[1].load()); });
        else if (what == "stemDrums") onPress ([&] { deck.stemOn[2].store (! deck.stemOn[2].load()); });
        else if (what == "setGrid") onPress ([&] { deck.post (C::gridDownbeat); });
        else if (what == "tempo") deck.tempo.store ((value - 0.5f) * 2.0f);
        else if (what == "load" && press) juce::MessageManager::callAsync ([this, action] { if (onAppAction) onAppAction (action, 1.0f); });
        return;
    }
    if (group.startsWith ("ch"))
    {
        auto& c = engine.channels[(size_t) juce::jlimit (0, 3, group.getTrailingIntValue() - 1)];
        if (what == "fader") c.fader.store (value);
        else if (what == "trim") c.trim.store (value);
        else if (what == "hi") c.hi.store (value);
        else if (what == "mid") c.mid.store (value);
        else if (what == "low") c.low.store (value);
        else if (what == "color") c.color.store (value);
        else if (what == "cue") onPress ([&] { c.cue.store (! c.cue.load()); });
        return;
    }
    if (group == "mix")
    {
        if (what == "crossfader") engine.crossfader.store (value);
        else if (what == "headMix") engine.headMix.store (value);
        else if (what == "samplerVol") engine.samplerVol.store (value);
        return;
    }
    if (group == "fx")
    {
        if (what == "on") onPress ([&] { engine.beatOn.store (! engine.beatOn.load()); });
        else if (what == "next") onPress ([&] { engine.beatType.store ((engine.beatType.load() + 1) % (int) fx::BeatType::count); });
        else if (what == "beatDown") onPress ([&] { engine.beatFrac.store (juce::jmax (0, engine.beatFrac.load() - 1)); });
        else if (what == "beatUp") onPress ([&] { engine.beatFrac.store (juce::jmin (fx::numBeatFractions - 1, engine.beatFrac.load() + 1)); });
        else if (what == "level") engine.beatLevel.store (value);
        return;
    }
    if (action.startsWith ("sampler"))
    {
        const int s = juce::jlimit (0, 15, action.getTrailingIntValue() - 1);
        if (press) engine.sampler[(size_t) s].trigger.store (1);
        return;
    }
    if (group == "app" && (press || continuous))
    {
        float v = value;
        if (what == "browse") v = (float) (d2 < 64 ? d2 : d2 - 128);       // relative encoder
        juce::MessageManager::callAsync ([this, action, v] { if (onAppAction) onAppAction (action, v); });
    }
}
