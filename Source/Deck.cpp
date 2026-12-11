#include "Deck.h"
#include <rubberband/RubberBandStretcher.h>
#include <cmath>
#include <cstring>
#include <algorithm>

using RubberBand::RubberBandStretcher;

namespace
{
    inline float sampleAt (const float* d, juce::int64 n, juce::int64 i) { return (i >= 0 && i < n) ? d[i] : 0.0f; }

    inline float hermite (const float* d, juce::int64 n, double p)
    {
        const juce::int64 i = (juce::int64) std::floor (p);
        const float f = (float) (p - (double) i);
        const float y0 = sampleAt (d, n, i - 1), y1 = sampleAt (d, n, i), y2 = sampleAt (d, n, i + 1), y3 = sampleAt (d, n, i + 2);
        const float c1 = 0.5f * (y2 - y0);
        const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
        const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * f + c2) * f + c1) * f + y1;
    }

    std::unique_ptr<RubberBandStretcher> makeStretcher (double sr)
    {
        // HIGH: Rubber Band's R3 engine. STANDARD: the older R2 engine.
        // R3 with the short window keeps kicks and snares tight (measured: kick shape match 0.92-0.98 vs 0.53-0.75 for
        // R3's default long window, which smears transients) and still beats R2 on tones, at less CPU.
        const auto engine = Deck::highQualityStretch.load() ? (RubberBandStretcher::OptionEngineFiner | RubberBandStretcher::OptionWindowShort)
                                                            : (RubberBandStretcher::OptionEngineFaster | RubberBandStretcher::OptionTransientsMixed);
        const auto opts = RubberBandStretcher::OptionProcessRealTime | engine
                        | RubberBandStretcher::OptionPitchHighConsistency | RubberBandStretcher::OptionChannelsTogether;
        auto s = std::make_unique<RubberBandStretcher> ((size_t) sr, 2, opts);
        s->setMaxProcessSize (16384);
        return s;
    }
}

Deck::Deck (int i) : index (i)
{
    for (auto& h : hotSec) h.store (-1.0);
    hot.fill (-1.0);
    memory.reserve (256);
    memoryOut.reserve (256);
}

Deck::~Deck() = default;

void Deck::prepare (double sr, int mb)
{
    deviceRate = sr;
    maxBlock = mb;
    feed.setSize (2, 16384);
    discardBuf.setSize (2, 16384);
    padFx.prepare (sr, mb);
    stemFx.prepare (sr, 16384);
    sendL.assign (16384, 0.0f); sendR.assign (16384, 0.0f);
    rbActive = false;
}

// ---------------------------------------------------------------- loading
void Deck::load (std::shared_ptr<Track> t)
{
    if (t != nullptr && ! t->gainKnown) analysis::computeLoudness (*t);
    trackGain.store (t != nullptr ? juce::Decibels::decibelsToGain (t->gainDb) : 1.0f);
    auto stretcher = t != nullptr ? makeStretcher (t->sampleRate) : nullptr;
    for (int attempt = 0; attempt < 200; ++attempt)
    {
        {
            const juce::SpinLock::ScopedLockType sl (trackLock);
            if (! hasPending)
            {
                pending = t;
                hasPending = true;
                uiTrack = t;
                // the stretcher travels with the track: park it in a side slot the audio thread picks up
                pendingStretcher = std::move (stretcher);
                return;
            }
        }
        juce::Thread::sleep (5);
    }
}

void Deck::releaseRetired()
{
    std::shared_ptr<Track> dead;
    std::unique_ptr<RubberBandStretcher> deadRb;
    {
        const juce::SpinLock::ScopedLockType sl (trackLock);
        dead = std::move (retired);
        deadRb = std::move (retiredStretcher);
    }
}

void Deck::post (Cmd c, int i, double d)
{
    const juce::SpinLock::ScopedLockType sl (pushLock);
    const auto scope = fifo.write (1);
    if (scope.blockSize1 > 0) cmds[(size_t) scope.startIndex1] = { c, i, d };
}

void Deck::drainCommands()
{
    const int ready = fifo.getNumReady();
    if (ready <= 0) return;
    const auto scope = fifo.read (ready);
    for (int k = 0; k < scope.blockSize1; ++k) execute (cmds[(size_t) (scope.startIndex1 + k)]);
    for (int k = 0; k < scope.blockSize2; ++k) execute (cmds[(size_t) (scope.startIndex2 + k)]);
}

// ---------------------------------------------------------------- beat helpers
double Deck::beatLen() const { return cur != nullptr ? cur->beatFramesAt (playPos()) : 0.0; }
double Deck::beatOf (double frame) const { return cur->beatAt (frame / cur->sampleRate); }
double Deck::frameOf (double beat) const { return cur->timeAtBeat (beat) * cur->sampleRate; }

double Deck::nearestBeat (double f) const
{
    if (cur == nullptr || cur->bpm <= 0) return f;
    return frameOf (std::round (beatOf (f)));
}

double Deck::floorBeat (double f, double beats) const
{
    if (cur == nullptr || cur->bpm <= 0) return f;
    const double b = juce::jmin (1.0, beats);
    return frameOf (std::floor (beatOf (f) / b + 1.0e-6) * b);
}

double Deck::myPhase() const
{
    if (cur == nullptr || cur->bpm <= 0) return 0.0;
    const double x = beatOf (playPos());
    return x - std::floor (x);
}

double Deck::playPos() const { return rbActive ? outPos : pos; }

void Deck::setPos (double f)
{
    if (cur == nullptr) return;
    pos = outPos = juce::jlimit (0.0, (double) cur->numFrames - 1.0, f);
    rbActive = false;   // re-prime the stretcher at the new spot
}

void Deck::startAutoLoop (double beats)
{
    if (cur == nullptr || cur->bpm <= 0) return;
    const double here = playPos();
    const double start = quantize.load() ? floorBeat (here, beats) : here;
    loopIn = start;
    loopOut = frameOf (beatOf (start) + beats);
    isLooping = true;
}

// ---------------------------------------------------------------- commands
void Deck::execute (const Command& c)
{
    if (cur == nullptr) return;
    const double sr = cur->sampleRate;
    const bool q = quantize.load();
    const double here = playPos();     // audible position (the stretcher runs ahead of it)
    switch (c.c)
    {
        case Cmd::playToggle:
            if (cueHeld || hotHeld >= 0) { cueHeld = false; hotHeld = -1; isPlaying = true; }
            else isPlaying = ! isPlaying;
            if (isPlaying && pos >= cur->numFrames - 1) setPos (0);
            break;
        case Cmd::play:  isPlaying = true; cueHeld = false; hotHeld = -1; break;
        case Cmd::pause: isPlaying = false; break;

        case Cmd::cueDown:
            if (isPlaying)
            {
                setPos (cue);
                isPlaying = false;
            }
            else
            {
                if (std::abs (here - cue) > 2.0)
                    cue = q ? nearestBeat (here) : here;
                setPos (cue);
                cueHeld = true;
                isPlaying = true;
            }
            break;
        case Cmd::cueUp:
            if (cueHeld) { cueHeld = false; isPlaying = false; setPos (cue); }
            break;
        case Cmd::jumpStart: setPos (0); break;

        case Cmd::hotDown:
        {
            const int i = juce::jlimit (0, numHotCues - 1, c.i);
            if (hot[(size_t) i] < 0)
            {
                hot[(size_t) i] = q ? nearestBeat (here) : here;
                if (isLooping) { /* loop hot cue: store the start */ hot[(size_t) i] = loopIn; }
            }
            else
            {
                double target = hot[(size_t) i];
                const int pt = preTrigger.load();
                if (pt > 0 && isPlaying && cur->bpm > 0)
                {
                    // PRE-TRIGGER: wait for the next beat / bar, then jump with the phase kept
                    const double unit = pt == 2 ? 4.0 : 1.0;
                    pendingAt = frameOf ((std::floor (beatOf (here) / unit + 1.0e-6) + 1.0) * unit);
                    pendingTarget = nearestBeat (target);
                    pendingHot = i;
                    break;
                }
                if (q && isPlaying && beatLen() > 0)
                    target += here - nearestBeat (here);          // keep the beat phase
                if (isLooping && (target < loopIn || target >= loopOut)) isLooping = false;
                setPos (target);
                if (! isPlaying) { hotHeld = i; hotHeldWasPaused = true; isPlaying = true; }
            }
            break;
        }
        case Cmd::hotUp:
            if (hotHeld == c.i && hotHeldWasPaused) { isPlaying = false; setPos (hot[(size_t) c.i]); }
            if (hotHeld == c.i) hotHeld = -1;
            break;
        case Cmd::memoryClear: memory.clear(); memoryIndex = -1; memoryDirty = true; break;
        case Cmd::hotSet:
            if (c.i >= 0 && c.i < numHotCues) hot[(size_t) c.i] = c.d >= 0 ? juce::jlimit (0.0, (double) cur->numFrames - 1.0, c.d * sr) : -1.0;
            break;
        case Cmd::gridScale:
            if (cur->bpm > 0 && ! cur->usesMap() && c.d > 0) { cur->bpm = juce::jlimit (40.0, 250.0, cur->bpm * c.d); gridCounter.fetch_add (1); }
            break;
        case Cmd::hotDelete: hot[(size_t) juce::jlimit (0, numHotCues - 1, c.i)] = -1.0; break;

        case Cmd::loopIn:
            if (isLooping)
            {
                const double len = (loopOut - loopIn) * 0.5;
                if (len > 16) { loopOut = loopIn + len; if (here >= loopOut) setPos (loopIn + std::fmod (here - loopIn, len)); }
            }
            else
            {
                loopIn = q ? nearestBeat (here) : here;
                loopOut = -1;
            }
            break;
        case Cmd::loopOut:
            if (isLooping)
            {
                const double len = (loopOut - loopIn) * 2.0;
                if (loopIn + len < cur->numFrames) loopOut = loopIn + len;
            }
            else if (loopIn >= 0 && here > loopIn + 16)
            {
                loopOut = q && beatLen() > 0 ? frameOf (beatOf (loopIn) + juce::jmax (1.0, std::round (beatOf (here) - beatOf (loopIn)))) : here;
                isLooping = true;
            }
            break;
        case Cmd::fourBeatExit:
            if (isLooping) isLooping = false;
            else startAutoLoop (4.0);
            break;
        case Cmd::reloop:
            if (loopIn >= 0 && loopOut > loopIn) { isLooping = true; setPos (loopIn); }
            break;
        case Cmd::autoLoop:
            if (isLooping && cur->bpm > 0 && std::abs ((beatOf (loopOut) - beatOf (loopIn)) - c.d) < 0.01) isLooping = false;   // same size again = exit
            else startAutoLoop (c.d);
            break;
        case Cmd::loopHalve: if (isLooping) execute ({ Cmd::loopIn, 0, 0 }); break;
        case Cmd::loopDouble: if (isLooping) execute ({ Cmd::loopOut, 0, 0 }); break;
        case Cmd::exitLoop: isLooping = false; break;

        case Cmd::beatJump:
        {
            const double jump = cur->bpm > 0 ? frameOf (beatOf (here) + c.d) - here : c.d * sr * 0.5;
            if (isLooping) { loopIn += jump; loopOut += jump; }
            setPos (here + jump);
            break;
        }
        case Cmd::seekSeconds: setPos (c.d * sr); break;
        case Cmd::seekRelSeconds: setPos (here + c.d * sr); break;

        case Cmd::reverseDown: reverseHeld = true; reverseStart = here; break;
        case Cmd::reverseUp: reverseHeld = false; break;
        case Cmd::reverseLatch: reverseLatched = ! reverseLatched; break;
        case Cmd::searchHold: searchDir = c.i; break;

        case Cmd::memoryStore:
        {
            const double p = isLooping ? loopIn : (q ? nearestBeat (here) : here);
            for (auto m : memory) if (std::abs (m - p) < sr * 0.01) return;
            if (memory.size() < 250) memory.push_back (p);
            std::sort (memory.begin(), memory.end());
            memoryDirty = true;
            break;
        }
        case Cmd::memoryDelete:
            if (memoryIndex >= 0 && memoryIndex < (int) memory.size()) memory.erase (memory.begin() + memoryIndex);
            memoryIndex = -1;
            memoryDirty = true;
            break;
        case Cmd::memoryPrev:
        case Cmd::memoryNext:
        {
            if (memory.empty()) break;
            int found = -1;
            if (c.c == Cmd::memoryNext) { for (int k = 0; k < (int) memory.size(); ++k) if (memory[(size_t) k] > here + sr * 0.05) { found = k; break; } }
            else { for (int k = (int) memory.size() - 1; k >= 0; --k) if (memory[(size_t) k] < here - sr * 0.05) { found = k; break; } }
            if (found >= 0) { memoryIndex = found; cue = memory[(size_t) found]; setPos (cue); if (isPlaying) isPlaying = true; }
            break;
        }
        case Cmd::syncSnap: break;   // handled through the sync flag in render
        case Cmd::gridBpm:
            if (cur->usesMap()) { cur->firstBeat = cur->timeAtBeat (0.0); cur->fluid.store (false); }   // editing the tempo makes the grid constant
            else if (cur->bpm > 0) cur->bpm = juce::jlimit (40.0, 250.0, cur->bpm + c.d * 0.01);
            gridCounter.fetch_add (1);
            break;
        case Cmd::gridSlide: cur->firstBeat += c.d * 0.001; gridCounter.fetch_add (1); break;
        case Cmd::gridDownbeat:
        {
            // make the playhead (e.g. the cue on the first kick) bar 1, beat 1: the grid keeps its tempo and moves so a downbeat lands here
            if (cur->usesMap())
            {
                // fluid grid: the nearest map beat moves onto the playhead and becomes a downbeat
                const int shift = cur->mapShift.load();
                const auto k = (int) std::lround (beatOf (here)) + shift;
                cur->firstBeat += here / sr - cur->timeAtBeat ((double) (k - shift));
                cur->mapShift.store (((k % 4) + 4) % 4);
                gridCounter.fetch_add (1);
                break;
            }
            const double bl = beatLen();
            if (bl <= 0) break;
            const double bar = bl * 4.0;
            const double origin = here - std::floor (here / bar) * bar;
            cur->firstBeat = origin / sr;
            gridCounter.fetch_add (1);
            break;
        }
        case Cmd::loopAdjust:
            if (c.i == 1 && loopIn >= 0) loopIn = juce::jlimit (0.0, loopOut > 0 ? loopOut - 64 : (double) cur->numFrames, loopIn + c.d * sr * 0.001);
            if (c.i == 2 && loopOut >= 0) loopOut = juce::jlimit (loopIn + 64, (double) cur->numFrames - 1, loopOut + c.d * sr * 0.001);
            break;
        case Cmd::keyboardDown:
        {
            keyShift.store (c.i);
            const double start = hot[0] >= 0 ? hot[0] : cue;
            setPos (start);
            keyboardHeld = true;
            isPlaying = true;
            break;
        }
        case Cmd::keyboardUp: keyboardHeld = false; break;
    }
}

// ---------------------------------------------------------------- render
void Deck::render (float* L, float* R, int n, const SyncRef& ref)
{
    // track hand-over
    {
        const juce::SpinLock::ScopedTryLockType sl (trackLock);
        if (sl.isLocked() && hasPending && retired == nullptr && retiredStretcher == nullptr)
        {
            retired = std::move (cur);
            retiredStretcher = std::move (rb);
            cur = std::move (pending);
            rb = std::move (pendingStretcher);
            hasPending = false;
            isPlaying = cueHeld = isLooping = reverseHeld = reverseLatched = false;
            hotHeld = -1; searchDir = 0; loopIn = loopOut = -1; memoryIndex = -1;
            rbActive = false; scratchRate = 0; bend = 0;
            hot.fill (-1.0);
            memory.clear();
            if (cur != nullptr)
            {
                cue = juce::jmax (0.0, cur->timeAtBeat (0.0) * cur->sampleRate);
                pos = cue;
                for (int i = 0; i < numHotCues && i < (int) cur->hotCues.size(); ++i)
                    hot[(size_t) i] = cur->hotCues[(size_t) i] >= 0 ? cur->hotCues[(size_t) i] * cur->sampleRate : -1.0;
                for (auto m : cur->memoryCues) if (memory.size() < 250) memory.push_back (m * cur->sampleRate);
            }
            else pos = cue = 0;
            memoryDirty = true;
            loadCounter.fetch_add (1);
        }
    }

    drainCommands();
    if (pendingHot >= 0)
    {
        if (! isPlaying || cur == nullptr) pendingHot = -1;
        else if (playPos() >= pendingAt)
        {
            const double over = playPos() - pendingAt;
            if (over > 0.5 * beatLen()) { pendingHot = -1; goto pendingDone; }   // moved away (seek / jump): drop it
            if (isLooping && (pendingTarget < loopIn || pendingTarget >= loopOut)) isLooping = false;
            setPos (pendingTarget + over);
            pendingHot = -1;
        }
    }
pendingDone:

    if (cur == nullptr || cur->numFrames < 2)
    {
        juce::FloatVectorOperations::clear (L, n);
        juce::FloatVectorOperations::clear (R, n);
        jogScratchTicks.store (0); jogBendTicks.store (0); jogSearchTicks.store (0);
        publish();
        return;
    }

    const double sr = cur->sampleRate;
    const double blockSec = n / deviceRate;

    // ---- jog input
    const int scratchTicks = jogScratchTicks.exchange (0);
    const int bendTicks = jogBendTicks.exchange (0);
    const int searchTicks = jogSearchTicks.exchange (0);
    const int adj = loopAdjustMode.load();
    if (adj != 0 && (scratchTicks != 0 || bendTicks != 0))
        execute ({ Cmd::loopAdjust, adj, (double) (scratchTicks + bendTicks) });
    if (searchTicks != 0 && beatLen() > 0)
        setPos (pos + searchTicks * beatLen() * 0.25);

    // ---- tempo
    double tempoRatio = 1.0 + tempo.load() * rangeFor (tempoRange.load());
    double correction = 0.0;
    const bool following = sync.load() && ref.valid && cur->bpm > 0 && ! syncMaster.load();
    if (following)
    {
        double r = ref.bpm / cur->bpmSmooth (playPos() / sr);
        if (! std::isfinite (r) || r <= 0.01 || r > 100.0) r = 1.0;
        while (r > 1.5) r *= 0.5;
        while (r < 0.67) r *= 2.0;
        tempoRatio = r;
        if (isPlaying)
        {
            double diff = ref.phase - myPhase();
            if (diff > 0.5) diff -= 1.0;
            if (diff < -0.5) diff += 1.0;
            if (std::abs (diff) > 0.02 && ! wasSyncing)        // just engaged: snap the phase
            {
                setPos (pos + diff * beatLen());
                corrSmooth = 0.0;
            }
            else
            {
                // pull the beats together gently (max 1.2 % speed, eased in) - fast swings are heard as wow / warble
                const double target = std::abs (diff) > 0.003 ? juce::jlimit (-0.012, 0.012, diff * 0.15) : 0.0;
                corrSmooth += (target - corrSmooth) * 0.12;
            }
            correction = corrSmooth;
        }
    }
    else corrSmooth = 0.0;
    // PHRASE SYNC: when a synced deck starts, land it at the same place in its 8-bar phrase as the master
    if (isPlaying && ! wasPlaying && following && ref.phraseSync && beatLen() > 0 && ! cueHeld && hotHeld < 0)
    {
        const double myBeats = beatOf (playPos());
        const double phraseStart = std::floor (myBeats / 32.0) * 32.0;
        double best = -1, bestDist = 1e9;
        for (double k : { -32.0, 0.0, 32.0 })
        {
            const double cand = phraseStart + k + ref.phraseBeat;
            if (cand < 0 || frameOf (cand) >= cur->numFrames - sr) continue;
            if (std::abs (cand - myBeats) < bestDist) { bestDist = std::abs (cand - myBeats); best = cand; }
        }
        if (best >= 0) setPos (frameOf (best));
    }
    wasPlaying = isPlaying;
    wasSyncing = following;
    baseRate = tempoRatio;
    tempoRatio *= 1.0 + correction;

    // ---- pitch bend (outer ring / jog with vinyl off)
    {
        const double revs = (bendTicks + (vinyl.load() ? 0 : scratchTicks)) / (double) jogTicksPerRev.load();
        const double target = juce::jlimit (-0.5, 0.5, revs / blockSec * 0.08);
        bend += (target - bend) * (target == 0.0 ? 0.25 : 0.6);
        if (std::abs (bend) < 1.0e-4) bend = 0;
    }

    // ---- reverse / search / scratch
    if (reverseHeld && beatLen() > 0 && reverseStart - pos > beatLen() * 8) reverseHeld = false;   // auto-cancel after 8 beats
    const bool rev = (reverseHeld || reverseLatched) && isPlaying;
    const bool touching = vinyl.load() && jogTouch.load() && adj == 0;
    double r = isPlaying ? tempoRatio * (1.0 + bend) : 0.0;
    if (rev) r = -tempoRatio;
    if (searchDir != 0) r = searchDir * 6.0;
    if (touching)
    {
        // Real vinyl: the music is wherever the platter is. Follow the platter's *position* (jog ticks arrive in bursts),
        // with an alpha-beta tracker that gives a smooth speed - including slowing to a stop while the hand holds still.
        if (! scratching) { scratching = true; platterPos = 0; scratchX = 0; scratchV = lastRate; lastStep = lastRate * sr / deviceRate; }
        const double secPerRev = 60.0 / (100.0 / 3.0);                       // 33 1/3 rpm: 1.8 s of music per turn
        platterPos += scratchTicks / (double) jogTicksPerRev.load() * secPerRev;
        scratchX += scratchV * blockSec;
        const double resid = platterPos - scratchX;
        constexpr double a = 0.42, b = a * a / (2.0 - a);                    // critically damped alpha-beta filter
        scratchX += a * resid;
        scratchV += b * resid / blockSec;
        scratchV = juce::jlimit (-10.0, 10.0, scratchV);
        if (std::abs (scratchV) < 0.003 && std::abs (resid) < 0.0005) scratchV = 0.0;
        r = scratchV;
        scratchRate = r;
    }
    else
    {
        if (scratching)
        {
            // let go: the motor brings the record back up to speed over ~40 ms instead of jumping
            scratching = false;
            releaseFrom = lastRate;
            releaseLeft = 4;
        }
        if (releaseLeft > 0 && ! rev && searchDir == 0)
        {
            --releaseLeft;
            r = r + (releaseFrom - r) * (releaseLeft / 5.0);
        }
        scratchRate = r;
    }

    // ---- slip
    const bool excursion = slip.load() && (isLooping || touching || rev);
    if (excursion && ! wasExcursion) slipPos = pos;
    if (! excursion && wasExcursion && slip.load()) setPos (slipPos);
    if (excursion) slipPos += tempoRatio * n * sr / deviceRate;
    wasExcursion = excursion;

    // ---- stems
    for (int k = 0; k < 3; ++k) stemTarget[k] = (stemOn[(size_t) k].load() ? 1.0f : 0.0f) * juce::jlimit (0.0f, 1.0f, stemMul[(size_t) k].load()) * juce::jlimit (0.0f, 1.0f, stemLevel[(size_t) k].load());
    {
        const int want = cur->stems.load (std::memory_order_acquire) != nullptr ? fxStem.load() : -1;
        if (want != curFxStem) { stemFx.reset(); curFxStem = want; }
    }

    // ---- render
    const int shift = keyShift.load();
    const bool stretch = (keylock.load() || shift != 0) && ! touching && searchDir == 0 && ! rev && r > 0.05 && rb != nullptr;
    if (stretch)
    {
        const double pitch = std::pow (2.0, shift / 12.0) * (keylock.load() ? 1.0 : r);
        renderStretch (L, R, n, r, pitch);
    }
    else
    {
        if (rbActive) { pos = outPos; rbActive = false; }   // continue from what was actually heard
        if (curFxStem >= 0) { std::fill (sendL.begin(), sendL.begin() + n, 0.0f); std::fill (sendR.begin(), sendR.begin() + n, 0.0f); }
        // glide the speed across the block (no steps between blocks = no tearing when the speed changes fast)
        const double stepTo = r * sr / deviceRate;
        const double stepFrom = (touching || scratchGlide) ? lastStep : stepTo;
        renderResample (L, R, n, stepFrom, stepTo);
        lastStep = stepTo;
        scratchGlide = touching || releaseLeft > 0;
        if (curFxStem >= 0) applyStemFx (L, R, n, cur->bpmAt (pos / sr) * r);
    }
    lastRate = r;

    // ---- pad FX
    padFx.process (L, R, n, (fx::BeatType) padFxType.load(), fx::beatFraction (padFxBeats.load()), padFxLevel.load(), padFxOn.load(),
                   cur->bpmAt (playPos() / cur->sampleRate) * tempoRatio);

    publish();
}

void Deck::mixStems (double p, float& l, float& r, int si)
{
    for (int k = 0; k < 3; ++k) stemGain[k] += (stemTarget[k] - stemGain[k]) * 0.003f;
    const float gV = stemGain[vocal], gI = stemGain[inst], gD = stemGain[drums];
    if (curFxStem < 0 && std::abs (gV - 1.0f) + std::abs (gI - 1.0f) + std::abs (gD - 1.0f) < 1.0e-4f) return;
    auto* st = cur->stems.load (std::memory_order_acquire);
    if (st == nullptr) return;
    const auto i = (juce::int64) p;
    if (i < 0 || i + 1 >= st->frames) { l *= gI; r *= gI; return; }
    const float f = (float) (p - (double) i);
    constexpr float k16 = 1.0f / 32768.0f;
    auto rd = [&] (const std::vector<int16_t>& v, int ch) { return (v[(size_t) (2 * i + ch)] + f * (v[(size_t) (2 * i + 2 + ch)] - v[(size_t) (2 * i + ch)])) * k16; };
    const float vl = rd (st->vocals, 0), vr = rd (st->vocals, 1), dl = rd (st->drums, 0), dr = rd (st->drums, 1);
    if (curFxStem >= 0 && si >= 0 && si < (int) sendL.size())
    {
        // the part of the output that belongs to the FX stem
        if (curFxStem == vocal)      { sendL[(size_t) si] = gV * vl; sendR[(size_t) si] = gV * vr; }
        else if (curFxStem == drums) { sendL[(size_t) si] = gD * dl; sendR[(size_t) si] = gD * dr; }
        else                         { sendL[(size_t) si] = gI * (l - vl - dl); sendR[(size_t) si] = gI * (r - vr - dr); }
    }
    l = gI * l + (gV - gI) * vl + (gD - gI) * dl;
    r = gI * r + (gV - gI) * vr + (gD - gI) * dr;
}

void Deck::applyStemFx (float* l, float* r, int n, double bpm)
{
    // out = (out - stem) + fx(stem)
    float* sl = sendL.data(); float* sr = sendR.data();
    juce::FloatVectorOperations::subtract (l, sl, n);
    juce::FloatVectorOperations::subtract (r, sr, n);
    stemFx.process (sl, sr, n, (fx::BeatType) fxStemType.load(), fxStemBeats.load(), fxStemLevel.load(), fxStemOn.load(), bpm);
    juce::FloatVectorOperations::add (l, sl, n);
    juce::FloatVectorOperations::add (r, sr, n);
}

void Deck::renderResample (float* L, float* R, int n, double step, double stepEnd)
{
    if (stepEnd == std::numeric_limits<double>::infinity()) stepEnd = step;
    const double dStep = (stepEnd - step) / juce::jmax (1, n);
    const auto* dl = cur->audio.getReadPointer (0);
    const auto* dr = cur->audio.getReadPointer (1);
    const auto len = cur->numFrames;
    if (std::abs (step) < 1.0e-5 && std::abs (stepEnd) < 1.0e-5)      // stopped: silence (no DC from a held sample)
    {
        juce::FloatVectorOperations::clear (L, n);
        juce::FloatVectorOperations::clear (R, n);
        return;
    }
    for (int i = 0; i < n; ++i)
    {
        if (pos >= 0 && pos < len)
        {
            L[i] = hermite (dl, len, pos);
            R[i] = hermite (dr, len, pos);
            mixStems (pos, L[i], R[i], i);
        }
        else L[i] = R[i] = 0.0f;
        pos += step;
        step += dStep;
        if (isLooping && loopOut > loopIn)
        {
            const double ll = loopOut - loopIn;
            if (step > 0 && pos >= loopOut) pos -= ll;
            else if (step < 0 && pos < loopIn) pos += ll;
        }
        if (pos >= len - 1 && step > 0) { pos = (double) len - 1; isPlaying = false; cueHeld = false; }
        if (pos < 0) pos = 0;
    }
}

bool Deck::readFrames (float* l, float* r, int n)
{
    const auto* dl = cur->audio.getReadPointer (0);
    const auto* dr = cur->audio.getReadPointer (1);
    const auto len = cur->numFrames;
    // Neural Mix FX runs here, in track time, so beat-synced effects stay on the beat through the stretcher
    const double fxBpm = cur->bpmAt (pos / cur->sampleRate) * deviceRate / cur->sampleRate;
    if (curFxStem >= 0) { std::fill (sendL.begin(), sendL.begin() + n, 0.0f); std::fill (sendR.begin(), sendR.begin() + n, 0.0f); }
    for (int i = 0; i < n; ++i)
    {
        if (isLooping && loopOut > loopIn && pos >= loopOut) pos -= loopOut - loopIn;
        const auto idx = (juce::int64) pos;
        if (idx >= len - 1)
        {
            std::fill (l + i, l + n, 0.0f); std::fill (r + i, r + n, 0.0f);
            if (curFxStem >= 0) applyStemFx (l, r, n, fxBpm);
            return false;
        }
        const float f = (float) (pos - (double) idx);
        l[i] = dl[idx] + f * (dl[idx + 1] - dl[idx]);
        r[i] = dr[idx] + f * (dr[idx + 1] - dr[idx]);
        mixStems (pos, l[i], r[i], i);
        pos += 1.0;
    }
    if (curFxStem >= 0) applyStemFx (l, r, n, fxBpm);
    return true;
}

void Deck::renderStretch (float* L, float* R, int n, double tempoRatio, double pitch)
{
    if (! rbActive)
    {
        rb->reset();
        int pad = (int) rb->getPreferredStartPad();
        feed.clear();
        while (pad > 0)
        {
            const int k = juce::jmin (pad, feed.getNumSamples());
            const float* in[2] { feed.getReadPointer (0), feed.getReadPointer (1) };
            rb->process (in, (size_t) k, false);
            pad -= k;
        }
        rbDiscard = (int) rb->getStartDelay();
        rbActive = true;
        outPos = pos;
    }
    rb->setTimeRatio ((1.0 / tempoRatio) * deviceRate / cur->sampleRate);
    rb->setPitchScale (pitch * cur->sampleRate / deviceRate);

    int produced = 0, guard = 0;
    while (produced < n && ++guard < 64)
    {
        const int avail = rb->available();
        if (avail > 0)
        {
            if (rbDiscard > 0)
            {
                const int k = juce::jmin (avail, rbDiscard, discardBuf.getNumSamples());
                float* out[2] { discardBuf.getWritePointer (0), discardBuf.getWritePointer (1) };
                rb->retrieve (out, (size_t) k);
                rbDiscard -= k;
                continue;
            }
            const int k = juce::jmin (avail, n - produced);
            float* out[2] { L + produced, R + produced };
            rb->retrieve (out, (size_t) k);
            produced += k;
            outPos += k * tempoRatio * cur->sampleRate / deviceRate;
            if (isLooping && loopOut > loopIn && outPos >= loopOut) outPos -= loopOut - loopIn;
            continue;
        }
        int req = (int) rb->getSamplesRequired();
        if (req <= 0) req = 256;
        req = juce::jmin (req, feed.getNumSamples());
        const bool ok = readFrames (feed.getWritePointer (0), feed.getWritePointer (1), req);
        const float* in[2] { feed.getReadPointer (0), feed.getReadPointer (1) };
        rb->process (in, (size_t) req, false);
        if (! ok) { isPlaying = false; cueHeld = false; break; }
    }
    if (produced < n)
    {
        juce::FloatVectorOperations::clear (L + produced, n - produced);
        juce::FloatVectorOperations::clear (R + produced, n - produced);
    }
}

void Deck::publish()
{
    const double sr = cur != nullptr ? cur->sampleRate : 44100.0;
    posSec.store (playPos() / sr);
    cueSec.store (cue / sr);
    playing.store (isPlaying);
    looping.store (isLooping);
    loopInSec.store (loopIn >= 0 ? loopIn / sr : -1.0);
    loopOutSec.store (loopOut >= 0 ? loopOut / sr : -1.0);
    reversing.store (reverseHeld || reverseLatched);
    slipExcursion.store (wasExcursion);
    slipSec.store (slipPos / sr);
    for (int i = 0; i < numHotCues; ++i) hotSec[(size_t) i].store (hot[(size_t) i] >= 0 ? hot[(size_t) i] / sr : -1.0);
    memoryCount.store ((int) memory.size());
    pendingCue.store (pendingHot);
    if (memoryDirty)
    {
        const juce::SpinLock::ScopedTryLockType sl (memLock);
        if (sl.isLocked())
        {
            memoryOut.clear();
            for (auto m : memory) memoryOut.push_back (m / sr);
            memoryDirty = false;
        }
    }
    const double tr = cur != nullptr ? (sync.load() && wasSyncing ? baseRate : 1.0 + tempo.load() * rangeFor (tempoRange.load())) : 1.0;
    rate.store (tr);
    effBpm.store (cur != nullptr ? cur->bpmSmooth (playPos() / sr) * tr : 0.0);
    phase.store (cur != nullptr ? myPhase() : 0.0);
    beatPos.store (cur != nullptr && cur->bpm > 0 ? beatOf (playPos()) : 0.0);
    ended.store (cur != nullptr && pos >= cur->numFrames - 2);
    stemsReady.store (cur != nullptr && cur->stems.load (std::memory_order_acquire) != nullptr);
}

int Deck::effectiveKey() const
{
    auto t = uiTrack;
    if (t == nullptr || t->key < 0) return -1;
    int semis = keyShift.load();
    if (! keylock.load()) semis += (int) std::lround (12.0 * std::log2 (juce::jmax (0.01, rate.load())));
    return analysis::shiftKey (t->key, semis);
}

void Deck::captureCues (std::vector<double>& h, std::vector<double>& m) const
{
    h.assign (numHotCues, -1.0);
    for (int i = 0; i < numHotCues; ++i) h[(size_t) i] = hotSec[(size_t) i].load();
    m = getMemoryCues();
}
