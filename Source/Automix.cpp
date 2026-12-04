#include "Automix.h"

AutoMixer::AutoMixer (Engine& e) : engine (e) {}

void AutoMixer::setEnabled (bool on)
{
    if (on == enabled) return;
    enabled = on;
    if (! on)
    {
        stopTimer();
        if (phase == Phase::mixing) { resetChannel (out); resetChannel (in); }
        phase = Phase::idle;
        return;
    }
    played.clear();
    nextLoaded = false;
    // adopt a deck that is already playing, otherwise start from the selected track on deck 1
    phase = Phase::idle;
    for (int d : { 0, 1 })
        if (engine.decks[(size_t) d]->playing.load() && engine.decks[(size_t) d]->track() != nullptr)
        {
            out = d; in = 1 - d;
            current = engine.decks[(size_t) d]->track()->file;
            phase = Phase::playing;
            break;
        }
    if (phase == Phase::idle)
    {
        out = 0; in = 1;
        current = getStart ? getStart() : juce::File();
        if (! current.existsAsFile())
        {
            const auto list = getList ? getList() : juce::Array<juce::File>();
            current = list.isEmpty() ? juce::File() : list[0];
        }
        if (! current.existsAsFile()) { enabled = false; return; }
        if (loadTrack) loadTrack (out, current);
        phase = Phase::loadingFirst;
    }
    played.add (current);
    startTimerHz (20);
}

juce::File AutoMixer::nextAfter (const juce::File& f)
{
    const auto list = getList ? getList() : juce::Array<juce::File>();
    const int idx = list.indexOf (f);
    for (int k = 1; k <= list.size(); ++k)
    {
        const auto cand = list[(idx + k) % list.size()];
        if (idx >= 0 && (idx + k) >= list.size()) break;          // stop at the end of the list
        if (! played.contains (cand) && cand.existsAsFile()) return cand;
    }
    return {};
}

double AutoMixer::transitionStart (const Track& t) const
{
    const double len = t.lengthSeconds();
    if (t.bpm <= 0) return juce::jmax (0.0, len - 12.0);
    const double bar = 240.0 / t.bpm, phrase = bar * 8.0;
    // start of the OUTRO if it is a usable length, otherwise the phrase line ~16 bars before the end
    for (auto it = t.phrases.rbegin(); it != t.phrases.rend(); ++it)
        if (it->kind == Phrase::outro && it->end - it->start >= 8 * bar - 0.1 && it->end - it->start <= 48 * bar)
            return it->start;
    juce::ignoreUnused (phrase);
    const double target = len - 16.0 * bar;
    const double k = std::floor (t.beatAt (target) / 32.0) * 32.0;
    return juce::jmax (0.0, t.timeAtBeat (k));
}

double AutoMixer::transitionLength (const Track& o, const Track& i) const
{
    if (o.bpm <= 0) return 10.0;
    const double bar = 240.0 / o.bpm;
    double bars = 16.0;
    if (! i.phrases.empty() && i.phrases.front().kind == Phrase::intro && i.bpm > 0)
        bars = juce::jlimit (8.0, 32.0, std::round ((i.phrases.front().end - i.phrases.front().start) / (240.0 / i.bpm)));
    const double remain = o.lengthSeconds() - transitionStart (o);
    bars = juce::jmin (bars, std::floor (remain / bar));
    return juce::jmax (4.0, bars) * bar;
}

void AutoMixer::resetChannel (int d)
{
    engine.channels[(size_t) d].fader.store (savedFader[d]);
    engine.channels[(size_t) d].low.store (savedLow[d]);
}

void AutoMixer::timerCallback()
{
    if (! enabled) return;
    auto& O = *engine.decks[(size_t) out];
    auto& I = *engine.decks[(size_t) in];
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;

    switch (phase)
    {
        case Phase::loadingFirst:
            if (auto t = O.track(); t != nullptr && t->file == current)
            {
                O.post (Deck::Cmd::play);
                phase = Phase::playing;
                nextLoaded = false;
            }
            break;

        case Phase::playing:
        {
            auto ot = O.track();
            if (ot == nullptr) break;
            if (! nextLoaded)
            {
                queued = nextAfter (current);
                if (queued.existsAsFile() && loadTrack) loadTrack (in, queued);
                nextLoaded = true;
            }
            auto it = I.track();
            const bool nextReady = queued.existsAsFile() && it != nullptr && it->file == queued;
            if (! queued.existsAsFile())
            {
                if (! O.playing.load() && O.ended.load()) setEnabled (false);       // end of the list
                break;
            }
            if (! nextReady) break;
            const double startAt = transitionStart (*ot);
            const bool due = O.posSec.load() >= startAt - 0.03 || (O.ended.load());
            if (! due || (! O.playing.load() && ! O.ended.load())) break;        // paused by hand: wait

            // go: incoming from its first beat, synced to the outgoing deck, fader down, bass killed
            for (int d : { out, in }) { savedFader[d] = engine.channels[(size_t) d].fader.load(); savedLow[d] = engine.channels[(size_t) d].low.load(); }
            if (savedFader[in] < 0.05f) savedFader[in] = 1.0f;
            engine.channels[(size_t) in].fader.store (0.0f);
            engine.channels[(size_t) in].low.store (0.0f);
            engine.setSyncMaster (out);
            I.post (Deck::Cmd::seekSeconds, 0, juce::jmax (0.0, it->timeAtBeat (0.0)));
            I.sync.store (it->bpm > 0 && ot->bpm > 0);
            I.post (Deck::Cmd::play);
            mixStartWall = now;
            mixLength = transitionLength (*ot, *it) / juce::jmax (0.5, O.rate.load());
            phase = Phase::mixing;
            break;
        }

        case Phase::mixing:
        {
            const double p = juce::jlimit (0.0, 1.0, (now - mixStartWall) / juce::jmax (1.0, mixLength));
            engine.channels[(size_t) in].fader.store (savedFader[in] * (float) juce::jmin (1.0, p * 2.0));
            engine.channels[(size_t) out].fader.store (savedFader[out] * (float) juce::jmin (1.0, (1.0 - p) * 2.0));
            const bool swapped = p >= 0.5;
            engine.channels[(size_t) in].low.store (swapped ? savedLow[in] : 0.0f);
            engine.channels[(size_t) out].low.store (swapped ? 0.0f : savedLow[out]);
            if (p >= 1.0 || ! I.playing.load()) finishTransition();
            break;
        }
        case Phase::idle: break;
    }
}

void AutoMixer::finishTransition()
{
    auto& O = *engine.decks[(size_t) out];
    auto& I = *engine.decks[(size_t) in];
    O.post (Deck::Cmd::pause);
    resetChannel (out);
    resetChannel (in);
    // the incoming deck keeps its current tempo: move its tempo slider there, then let it be the master
    const double r = I.rate.load();
    int range = I.tempoRange.load();
    if (std::abs (r - 1.0) > Deck::rangeFor (range)) range = std::abs (r - 1.0) <= 0.16 ? 2 : 3;
    I.tempoRange.store (range);
    I.tempo.store ((float) juce::jlimit (-1.0, 1.0, (r - 1.0) / Deck::rangeFor (range)));
    I.sync.store (false);
    engine.setSyncMaster (in);
    std::swap (out, in);
    current = queued;
    played.add (current);
    queued = juce::File();
    nextLoaded = false;
    phase = Phase::playing;
}

juce::String AutoMixer::statusText() const
{
    if (! enabled) return {};
    auto& O = *engine.decks[(size_t) out];
    switch (phase)
    {
        case Phase::loadingFirst: return "AUTOMIX  loading...";
        case Phase::mixing: return "AUTOMIX  mixing into " + queued.getFileNameWithoutExtension();
        case Phase::playing:
        {
            if (! queued.existsAsFile()) return "AUTOMIX  last track";
            if (auto t = O.track())
            {
                const int s = (int) juce::jmax (0.0, transitionStart (*t) - O.posSec.load());
                return "AUTOMIX  next in " + juce::String (s / 60) + ":" + juce::String (s % 60).paddedLeft ('0', 2) + "  " + queued.getFileNameWithoutExtension();
            }
            return "AUTOMIX";
        }
        default: return "AUTOMIX";
    }
}
