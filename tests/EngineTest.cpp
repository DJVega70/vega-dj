// Headless self-test for the Vega DJ engine: analysis (BPM / grid / key), deck playback (vinyl + key lock),
// tempo, loops, sync, and every effect. Exit code 0 = pass.
#include "../Source/Deck.h"
#include "../Source/Stems.h"
#include "../Source/Engine.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <iostream>

static int failures = 0;
static void check (bool ok, const juce::String& what)
{
    std::cout << (ok ? "  ok    " : "  FAIL  ") << what << std::endl;
    if (! ok) ++failures;
}

static juce::File makeTestTrack (double bpm, double offset, double seconds)
{
    const double sr = 44100.0;
    const int n = (int) (sr * seconds);
    juce::AudioBuffer<float> b (2, n);
    b.clear();
    const double beat = 60.0 / bpm;
    juce::Random rng (1);
    // A minor pad: A3 C4 E4 + A2 bass
    const double freqs[] { 110.0, 220.0, 261.63, 329.63, 440.0 };
    for (int i = 0; i < n; ++i)
    {
        const double t = i / sr;
        float pad = 0;
        for (auto f : freqs) pad += (float) std::sin (2.0 * juce::MathConstants<double>::pi * f * t) * 0.06f;
        float x = pad;
        if (t >= offset)
        {
            const double tb = std::fmod (t - offset, beat);
            // kick on every beat
            if (tb < 0.15) x += (float) (std::sin (2.0 * juce::MathConstants<double>::pi * (55.0 + 120.0 * std::exp (-tb * 40.0)) * tb) * std::exp (-tb * 18.0)) * 0.8f;
            // offbeat hat
            const double th = std::fmod (t - offset + beat * 0.5, beat);
            if (th < 0.03) x += (rng.nextFloat() * 2.0f - 1.0f) * 0.25f * (float) std::exp (-th * 120.0);
        }
        b.setSample (0, i, x);
        b.setSample (1, i, x);
    }
    auto f = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("vegadj_test.wav");
    f.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> os (f.createOutputStream().release());
    std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (os.get(), sr, 2, 16, {}, 0));
    os.release();
    w->writeFromAudioSampleBuffer (b, 0, n);
    return f;
}

static double renderSeconds (Deck& d, double seconds, const SyncRef& ref, float* rmsOut = nullptr)
{
    std::vector<float> L (512), R (512);
    const int blocks = (int) (seconds * 48000.0 / 512.0);
    double acc = 0; long cnt = 0;
    for (int b = 0; b < blocks; ++b)
    {
        d.render (L.data(), R.data(), 512, ref);
        for (int i = 0; i < 512; ++i)
        {
            if (! std::isfinite (L[(size_t) i])) { std::cout << "  non-finite sample!\n"; ++failures; return 0; }
            acc += L[(size_t) i] * L[(size_t) i]; ++cnt;
        }
    }
    if (rmsOut) *rmsOut = (float) std::sqrt (acc / juce::jmax (1L, cnt));
    return blocks * 512 / 48000.0;
}

int main (int argc, char** argv)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    if (argc > 2 && juce::String (argv[1]) == "analyse")
    {
        for (int i = 2; i < argc; ++i)
            if (auto t = analysis::decode (juce::File (juce::String (argv[i])), fm))
            {
                analysis::detectBeats (*t); analysis::detectKey (*t);
                std::cout << argv[i] << "  bpm " << t->bpm << "  grid " << t->firstBeat << "  key " << analysis::keyName (t->key) << " " << analysis::camelot (t->key) << std::endl;
            }
        return 0;
    }

    std::cout << "Analysis" << std::endl;
    const double trueBpm = 124.0, offset = 0.37;
    auto file = makeTestTrack (trueBpm, offset, 60.0);
    auto t = analysis::decode (file, fm);
    check (t != nullptr && t->numFrames > 44100 * 59, "decode WAV");
    if (t == nullptr) return 1;
    analysis::detectBeats (*t);
    std::cout << "        bpm " << t->bpm << "  firstBeat " << t->firstBeat << std::endl;
    check (std::abs (t->bpm - trueBpm) < 0.05, "BPM detected (124)");
    const double beat = 60.0 / trueBpm;
    double phaseErr = std::fmod (std::abs (t->firstBeat - offset), beat);
    phaseErr = juce::jmin (phaseErr, beat - phaseErr);
    check (phaseErr < 0.02, "beat grid phase within 20 ms (" + juce::String (phaseErr * 1000.0, 1) + " ms)");
    analysis::detectKey (*t);
    std::cout << "        key " << analysis::keyName (t->key) << " / " << analysis::camelot (t->key) << std::endl;
    check (analysis::camelot (t->key) == "8A" || analysis::camelot (t->key) == "8B", "key = A minor (8A) or relative major");
    analysis::computeWaveform (*t);
    check (! t->wLow.empty() && t->wLow.size() == t->wHigh.size(), "waveform columns");
    check (analysis::camelot (0) == "8B" && analysis::camelot (7) == "9B" && analysis::camelot (9 + 12) == "8A" && analysis::camelot (4 + 12) == "9A", "Camelot wheel");

    std::cout << "Deck playback" << std::endl;
    Deck d (0);
    d.prepare (48000.0, 512);
    d.load (t);
    SyncRef none;
    float rms = 0;
    renderSeconds (d, 0.05, none, &rms);
    check (std::abs (d.posSec.load() - t->firstBeat) < 0.01, "loads paused at the first beat (auto cue)");
    check (rms < 1e-6, "paused = silence");

    d.post (Deck::Cmd::playToggle);
    double p0 = d.posSec.load();
    double secs = renderSeconds (d, 2.0, none, &rms);
    check (std::abs ((d.posSec.load() - p0) - secs) < 0.08, "key lock @ 0%: plays in real time (" + juce::String (d.posSec.load() - p0, 3) + " s)");
    check (rms > 0.01, "audio out");

    d.tempoRange.store (1);   // 10 %
    d.tempo.store (0.5f);     // +5 %
    p0 = d.posSec.load();
    secs = renderSeconds (d, 2.0, none, &rms);
    check (std::abs ((d.posSec.load() - p0) - secs * 1.05) < 0.08, "key lock @ +5%: tempo follows (" + juce::String (d.posSec.load() - p0, 3) + " s)");
    check (std::abs (d.effBpm.load() - 124.0 * 1.05) < 0.1, "effective BPM 130.2");

    d.keylock.store (false);
    p0 = d.posSec.load();
    secs = renderSeconds (d, 2.0, none, &rms);
    check (std::abs ((d.posSec.load() - p0) - secs * 1.05) < 0.02, "vinyl mode @ +5% (" + juce::String (d.posSec.load() - p0, 3) + " s)");

    d.keyShift.store (2);
    renderSeconds (d, 0.5, none, &rms);
    check (rms > 0.01, "key shift +2 renders");
    check (analysis::camelot (d.effectiveKey()) != "-", "effective key reported");
    d.keyShift.store (0);

    std::cout << "Loops / cues" << std::endl;
    d.post (Deck::Cmd::autoLoop, 0, 4.0);
    renderSeconds (d, 0.02, none);
    const double li = d.loopInSec.load(), lo = d.loopOutSec.load();
    check (d.looping.load() && std::abs ((lo - li) - 4 * beat) < 0.002, "4-beat auto loop length");
    renderSeconds (d, 6.0, none);
    check (d.posSec.load() >= li - 0.01 && d.posSec.load() <= lo + 0.01, "position stays inside the loop");
    d.post (Deck::Cmd::loopIn);   // halve
    renderSeconds (d, 0.02, none);
    check (std::abs ((d.loopOutSec.load() - d.loopInSec.load()) - 2 * beat) < 0.002, "IN 1/2X halves the loop");
    d.post (Deck::Cmd::fourBeatExit);
    renderSeconds (d, 0.02, none);
    check (! d.looping.load(), "4 BEAT/EXIT leaves the loop");

    d.post (Deck::Cmd::hotDown, 0); d.post (Deck::Cmd::hotUp, 0);
    renderSeconds (d, 0.02, none);
    const double hotA = d.hotSec[0].load();
    check (hotA >= 0, "hot cue A set");
    const double rel = std::fmod (hotA - t->firstBeat, beat);
    check (juce::jmin (rel, beat - rel) < 0.002, "hot cue quantized to the grid");
    renderSeconds (d, 3.0, none);
    d.post (Deck::Cmd::hotDown, 0);
    renderSeconds (d, 0.02, none);
    check (std::abs (d.posSec.load() - hotA) < 0.05 + beat, "hot cue A jump");
    d.post (Deck::Cmd::hotUp, 0);
    d.post (Deck::Cmd::beatJump, 0, 8.0);
    const double beforeJump = d.posSec.load();
    renderSeconds (d, 0.02, none);
    check (std::abs ((d.posSec.load() - beforeJump) - 8 * beat) < 0.05, "beat jump +8");

    // CDJ cue
    d.post (Deck::Cmd::cueDown);   // playing -> back to cue + pause
    renderSeconds (d, 0.05, none);
    check (! d.playing.load() && std::abs (d.posSec.load() - d.cueSec.load()) < 0.01, "CUE while playing returns + pauses");

    // SET 1.1: put the playhead off the grid, then make it the downbeat
    d.post (Deck::Cmd::pause);
    d.post (Deck::Cmd::seekSeconds, 0, 20.1234);
    d.post (Deck::Cmd::gridDownbeat);
    renderSeconds (d, 0.02, none);
    {
        const double barSec = 4 * 60.0 / t->bpm;
        const double rel = std::fmod (20.1234 - t->firstBeat, barSec);
        check (juce::jmin (rel, barSec - rel) < 0.001, "SET 1.1 moves the grid so the playhead is a downbeat");
    }

    std::cout << "Sync" << std::endl;
    Deck master (1), follower (2);
    master.prepare (48000.0, 512); follower.prepare (48000.0, 512);
    auto t2 = analysis::decode (file, fm);
    t2->bpm = t->bpm; t2->firstBeat = t->firstBeat;
    master.load (t); follower.load (t2);
    renderSeconds (master, 0.01, none); renderSeconds (follower, 0.01, none);
    master.tempo.store (0.6f);      // +6 % at 10 %
    master.post (Deck::Cmd::playToggle);
    renderSeconds (master, 1.0, none);
    follower.post (Deck::Cmd::seekSeconds, 0, 10.37);   // off-phase
    follower.sync.store (true);
    follower.post (Deck::Cmd::playToggle);
    std::vector<float> L (512), R (512);
    for (int b = 0; b < 400; ++b)
    {
        SyncRef ref { true, master.effBpm.load(), master.phase.load() };
        master.render (L.data(), R.data(), 512, none);
        follower.render (L.data(), R.data(), 512, ref);
    }
    double dp = std::abs (master.phase.load() - follower.phase.load());
    dp = juce::jmin (dp, 1.0 - dp);
    std::cout << "        master " << master.effBpm.load() << "  follower " << follower.effBpm.load() << "  phase diff " << dp << std::endl;
    check (std::abs (master.effBpm.load() - follower.effBpm.load()) < 0.3, "tempo matched");
    check (dp < 0.03, "beats phase-locked");

    std::cout << "Phrases" << std::endl;
    {
        // 8 bars intro (hats), 16 bars full, 8 bars breakdown (pads, no kick), 16 bars full, 8 bars outro (hats)
        const double sr = 44100.0, bpm = 124.0, beat = 60.0 / bpm;
        const int bars = 56;
        auto t3 = std::make_shared<Track>();
        t3->sampleRate = sr; t3->numFrames = (juce::int64) (bars * 4 * beat * sr) + 1000;
        t3->audio.setSize (2, (int) t3->numFrames); t3->audio.clear();
        juce::Random rng (9);
        for (juce::int64 i = 0; i < t3->numFrames; ++i)
        {
            const double tt = i / sr;
            const int bar = (int) (tt / (4 * beat));
            const double tb = std::fmod (tt, beat);
            const bool kick = (bar >= 8 && bar < 24) || (bar >= 32 && bar < 48);
            float x = 0;
            if (kick && tb < 0.15) x += (float) (std::sin (2 * juce::MathConstants<double>::pi * (55 + 120 * std::exp (-tb * 40)) * tb) * std::exp (-tb * 18)) * 0.8f;
            if (std::fmod (tt + beat * 0.5, beat) < 0.03) x += (rng.nextFloat() - 0.5f) * 0.3f;
            if (bar >= 24 && bar < 32) x += 0.08f * (float) std::sin (2 * juce::MathConstants<double>::pi * 220.0 * tt);
            if (bar >= 32 && bar < 48) x *= 1.25f;
            t3->audio.setSample (0, (int) i, x); t3->audio.setSample (1, (int) i, x);
        }
        t3->bpm = bpm; t3->firstBeat = 0.0;
        auto ph = analysis::detectPhrases (*t3);
        juce::String seq;
        for (auto& p : ph) seq << Phrase::name (p.kind) << "(" << juce::String (p.start / (4 * beat), 0) << ") ";
        std::cout << "        " << seq << std::endl;
        check (! ph.empty() && ph.front().kind == Phrase::intro && std::abs (ph.front().end - 8 * 4 * beat) < 0.1, "INTRO = first 8 bars");
        bool down = false;
        for (auto& p : ph) if (p.kind == Phrase::down && std::abs (p.start - 24 * 4 * beat) < 0.1 && std::abs (p.end - 32 * 4 * beat) < 0.1) down = true;
        check (down, "DOWN = the 8-bar breakdown");
        check (ph.back().kind == Phrase::outro, "OUTRO at the end");

        // PHRASE SYNC: follower starts at the same place in its 8-bar phrase as the master
        Deck m (0), f (1);
        m.prepare (48000.0, 512); f.prepare (48000.0, 512);
        auto t4 = std::make_shared<Track> (); t4->sampleRate = sr; t4->numFrames = t3->numFrames; t4->audio.makeCopyOf (t3->audio); t4->bpm = bpm; t4->firstBeat = 0;
        m.load (t3); f.load (t4);
        std::vector<float> L (512), R (512);
        SyncRef none;
        m.render (L.data(), R.data(), 512, none); f.render (L.data(), R.data(), 512, none);
        m.keylock.store (false); f.keylock.store (false);
        m.post (Deck::Cmd::seekSeconds, 0, 37.0 * beat);
        m.post (Deck::Cmd::play);
        for (int b = 0; b < 4; ++b) m.render (L.data(), R.data(), 512, none);
        f.post (Deck::Cmd::seekSeconds, 0, 64.0 * beat);          // cued on a phrase start
        f.sync.store (true);
        f.post (Deck::Cmd::play);
        SyncRef ref { true, m.effBpm.load(), m.phase.load(), 0.0, true };
        { const double bb = m.beatPos.load(); ref.phraseBeat = bb - std::floor (bb / 32.0) * 32.0; }
        m.render (L.data(), R.data(), 512, none);
        f.render (L.data(), R.data(), 512, ref);
        const double mp = std::fmod (m.beatPos.load(), 32.0), fp = std::fmod (f.beatPos.load(), 32.0);
        std::cout << "        master phrase beat " << mp << "  follower " << fp << std::endl;
        check (std::abs (mp - fp) < 0.25, "PHRASE SYNC lands on the master's phrase position");
    }

    std::cout << "Stems" << std::endl;
    {
        const double sr = 44100.0;
        const juce::int64 n = (juce::int64) (sr * 16);
        auto ts = std::make_shared<Track>();
        ts->sampleRate = sr; ts->numFrames = n; ts->bpm = 120; ts->firstBeat = 0;
        ts->audio.setSize (2, (int) n);
        auto st = std::make_unique<StemAudio>();
        st->frames = n; st->vocals.resize ((size_t) n * 2); st->drums.resize ((size_t) n * 2);
        auto V = [sr] (juce::int64 i) { return 0.25f * (float) std::sin (2 * juce::MathConstants<double>::pi * 440.0 * i / sr); };
        auto D = [sr] (juce::int64 i) { return 0.25f * (float) std::sin (2 * juce::MathConstants<double>::pi * 60.0 * i / sr); };
        auto I = [sr] (juce::int64 i) { return 0.25f * (float) std::sin (2 * juce::MathConstants<double>::pi * 1000.0 * i / sr); };
        for (juce::int64 i = 0; i < n; ++i)
        {
            const auto v = (int16_t) std::lround (V (i) * 32767.0f), d = (int16_t) std::lround (D (i) * 32767.0f);
            st->vocals[(size_t) (2 * i)] = st->vocals[(size_t) (2 * i + 1)] = v;
            st->drums[(size_t) (2 * i)] = st->drums[(size_t) (2 * i + 1)] = d;
            const float x = v / 32768.0f + d / 32768.0f + I (i);
            ts->audio.setSample (0, (int) i, x); ts->audio.setSample (1, (int) i, x);
        }
        ts->stemsOwner = std::move (st);
        ts->stems.store (ts->stemsOwner.get());
        Deck sd (3);
        sd.prepare (sr, 512);
        sd.keylock.store (false);
        sd.load (ts);
        std::vector<float> L (512), R (512);
        SyncRef none;
        sd.render (L.data(), R.data(), 512, none);
        sd.post (Deck::Cmd::play);
        auto measure = [&] (std::function<float (juce::int64)> expect)
        {
            for (int b = 0; b < 20; ++b) sd.render (L.data(), R.data(), 512, none);     // let the gains settle
            const auto start = (juce::int64) std::llround (sd.posSec.load() * sr);
            sd.render (L.data(), R.data(), 512, none);
            double err = 0;
            for (int i = 0; i < 512; ++i) err = juce::jmax (err, (double) std::abs (L[(size_t) i] - expect (start + i)));
            return err;
        };
        double e = measure ([&] (juce::int64 i) { return V (i) + D (i) + I (i); });
        check (e < 0.002, "all stems on = original track (" + juce::String (e, 5) + ")");
        sd.stemOn[Deck::vocal].store (false);
        e = measure ([&] (juce::int64 i) { return D (i) + I (i); });
        check (e < 0.002, "VOCAL off removes the vocal (" + juce::String (e, 5) + ")");
        sd.stemOn[Deck::vocal].store (true); sd.stemOn[Deck::inst].store (false); sd.stemOn[Deck::drums].store (false);
        e = measure ([&] (juce::int64 i) { return V (i); });
        check (e < 0.002, "vocal solo (" + juce::String (e, 5) + ")");
        sd.stemOn[Deck::vocal].store (false); sd.stemOn[Deck::inst].store (true);
        sd.keylock.store (true);
        sd.render (L.data(), R.data(), 512, none);
        for (int b = 0; b < 40; ++b) sd.render (L.data(), R.data(), 512, none);
        float pk = 0; for (auto x : L) pk = juce::jmax (pk, std::abs (x));
        check (pk > 0.1f && pk < 0.4f, "instrumental only through key lock");

        // ---- Crossfader Fusion
        sd.keylock.store (false);
        for (auto& o : sd.stemOn) o.store (true);
        for (float away : { 0.3f, 0.5f, 0.7f })
        {
            const float gV = Engine::fusionGain (0, away), gI = Engine::fusionGain (1, away), gD = Engine::fusionGain (2, away);
            for (int k = 0; k < 3; ++k) sd.stemMul[(size_t) k].store (Engine::fusionGain (k, away));
            for (int b = 0; b < 60; ++b) sd.render (L.data(), R.data(), 512, none);
            e = measure ([&] (juce::int64 i) { return gV * V (i) + gI * I (i) + gD * D (i); });
            check (e < 0.003, "FUSION at " + juce::String (away, 1) + ": vocal " + juce::String (gV, 2) + " inst " + juce::String (gI, 2)
                              + " drums " + juce::String (gD, 2) + " (" + juce::String (e, 5) + ")");
        }
        check (Engine::fusionGain (0, 0.5f) < 0.01f && Engine::fusionGain (0, 0.0f) > 0.99f, "FUSION: vocals hand over at the centre, never clash");
        check (Engine::fusionGain (0, 1.0f) + Engine::fusionGain (1, 1.0f) + Engine::fusionGain (2, 1.0f) < 0.001f, "FUSION: full throw silences the deck");
        for (auto& m : sd.stemMul) m.store (1.0f);
        for (int b = 0; b < 60; ++b) sd.render (L.data(), R.data(), 512, none);

        // ---- Neural Mix FX: echo on the vocal only.
        // Superposition check: deck(full) must equal deck(drums + inst only) + deck(vocal only) with the same FX.
        {
            auto make = [&] (bool withV, bool withDI)
            {
                auto t = std::make_shared<Track>();
                t->sampleRate = sr; t->numFrames = n; t->bpm = 120; t->firstBeat = 0;
                t->audio.setSize (2, (int) n);
                auto s2 = std::make_unique<StemAudio>();
                s2->frames = n; s2->vocals.assign ((size_t) n * 2, 0); s2->drums.assign ((size_t) n * 2, 0);
                for (juce::int64 i = 0; i < n; ++i)
                {
                    const auto v = withV ? (int16_t) std::lround (V (i) * 32767.0f) : (int16_t) 0;
                    const auto d = withDI ? (int16_t) std::lround (D (i) * 32767.0f) : (int16_t) 0;
                    s2->vocals[(size_t) (2 * i)] = s2->vocals[(size_t) (2 * i + 1)] = v;
                    s2->drums[(size_t) (2 * i)] = s2->drums[(size_t) (2 * i + 1)] = d;
                    const float x = v / 32768.0f + d / 32768.0f + (withDI ? I (i) : 0.0f);
                    t->audio.setSample (0, (int) i, x); t->audio.setSample (1, (int) i, x);
                }
                t->stemsOwner = std::move (s2);
                t->stems.store (t->stemsOwner.get());
                return t;
            };
            std::array<std::unique_ptr<Deck>, 3> dk;
            std::array<std::shared_ptr<Track>, 3> tr { make (true, true), make (false, true), make (true, false) };
            for (int k = 0; k < 3; ++k)
            {
                dk[(size_t) k] = std::make_unique<Deck> (k);
                auto& d = *dk[(size_t) k];
                d.prepare (sr, 512); d.keylock.store (false); d.load (tr[(size_t) k]);
                d.fxStem.store (Deck::vocal); d.fxStemType.store ((int) fx::BeatType::echo);
                d.fxStemBeats.store (0.25); d.fxStemLevel.store (1.0f); d.fxStemOn.store (true);
                d.render (L.data(), R.data(), 512, none);
                d.post (Deck::Cmd::play);
            }
            std::array<std::vector<float>, 3> out;
            for (auto& o : out) o.assign (512, 0.0f);
            double worst = 0, fxDiff = 0;
            for (int b = 0; b < 80; ++b)
            {
                const auto t0 = (juce::int64) std::llround (dk[0]->posSec.load() * sr);
                for (int k = 0; k < 3; ++k) { dk[(size_t) k]->render (out[(size_t) k].data(), R.data(), 512, none); }
                if (b < 20) continue;
                for (int i = 0; i < 512; ++i)
                {
                    worst = juce::jmax (worst, (double) std::abs (out[0][(size_t) i] - out[1][(size_t) i] - out[2][(size_t) i]));
                    fxDiff = juce::jmax (fxDiff, (double) std::abs (out[2][(size_t) i] - V (t0 + i)));
                }
            }
            check (fxDiff > 0.02, "stem FX changes the vocal (" + juce::String (fxDiff, 3) + ")");
            check (worst < 0.002, "stem FX leaves drums + inst untouched (" + juce::String (worst, 5) + ")");
        }
    }

    std::cout << "Stem cache" << std::endl;
    {
        // write a fake cached result (Ogg, 44.1 kHz) and load it back for a 48 kHz track
        StemManager sm (fm);
        auto src = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("vegadj_stem_src.wav");
        src.replaceWithText ("x");
        auto dir = sm.folderFor (src);
        dir.createDirectory();
        juce::OggVorbisAudioFormat ogg;
        for (auto name : { "vocals.ogg", "drums.ogg" })
        {
            juce::AudioBuffer<float> b (2, 44100 * 2);
            for (int i = 0; i < b.getNumSamples(); ++i) { const float x = 0.3f * (float) std::sin (i * 0.05); b.setSample (0, i, x); b.setSample (1, i, x); }
            auto f = dir.getChildFile (name);
            f.deleteFile();
            std::unique_ptr<juce::OutputStream> os (f.createOutputStream().release());
            std::unique_ptr<juce::AudioFormatWriter> w (ogg.createWriterFor (os.get(), 44100.0, 2, 16, {}, 8));
            check (w != nullptr, juce::String ("ogg writer for ") + name);
            if (w == nullptr) break;
            os.release();
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        }
        dir.getChildFile ("ok").replaceWithText ("x");
        check (sm.isReady (src), "cached stems detected");
        auto st = sm.load (src, 48000.0, 96000);
        check (st != nullptr && st->frames == 96000 && st->vocals.size() == 192000, "cached stems load + resample to the track rate");
        if (st != nullptr)
        {
            int peak = 0; for (auto v : st->drums) peak = juce::jmax (peak, std::abs ((int) v));
            check (peak > 8000 && peak < 12000, "stem level preserved (" + juce::String (peak) + ")");
        }
        dir.deleteRecursively();
        src.deleteFile();
    }

    std::cout << "Effects" << std::endl;
    {
        juce::Random rng (3);
        std::vector<float> l (512), r (512);
        bool finite = true;
        fx::ColorFx c; c.prepare (48000.0);
        for (int type = 0; type < 4; ++type)
            for (float p : { 0.0f, 0.2f, 0.5f, 0.8f, 1.0f })
                for (int b = 0; b < 20; ++b)
                {
                    for (int i = 0; i < 512; ++i) { l[(size_t) i] = rng.nextFloat() - 0.5f; r[(size_t) i] = rng.nextFloat() - 0.5f; }
                    c.process (l.data(), r.data(), 512, (fx::ColorType) type, p, 124.0);
                    for (int i = 0; i < 512; ++i) finite &= std::isfinite (l[(size_t) i]) && std::abs (l[(size_t) i]) < 20.0f;
                }
        check (finite, "SOUND COLOR FX x4 stable");
        fx::BeatFx bf; bf.prepare (48000.0, 512);
        finite = true;
        for (int type = 0; type < (int) fx::BeatType::count; ++type)
            for (int b = 0; b < 120; ++b)
            {
                for (int i = 0; i < 512; ++i) { l[(size_t) i] = rng.nextFloat() - 0.5f; r[(size_t) i] = rng.nextFloat() - 0.5f; }
                bf.process (l.data(), r.data(), 512, (fx::BeatType) type, fx::beatFraction (5), 0.8f, b < 80, 124.0);
                for (int i = 0; i < 512; ++i) finite &= std::isfinite (l[(size_t) i]) && std::abs (l[(size_t) i]) < 20.0f;
            }
        check (finite, "BEAT FX x14 stable");
        fx::DjEq eq; eq.prepare (48000.0);
        for (int i = 0; i < 512; ++i) l[(size_t) i] = r[(size_t) i] = (float) std::sin (i * 0.01);
        eq.process (l.data(), r.data(), 512, 0.0f, 0.0f, 0.0f);
        float pk = 0; for (int b = 0; b < 40; ++b) { for (int i = 0; i < 512; ++i) l[(size_t) i] = r[(size_t) i] = (float) std::sin ((b * 512 + i) * 0.05); eq.process (l.data(), r.data(), 512, 0, 0, 0); }
        for (auto x : l) pk = juce::jmax (pk, std::abs (x));
        check (pk < 0.01f, "EQ full kill");
    }

    file.deleteFile();
    std::cout << (failures == 0 ? "ALL PASSED" : juce::String (failures) + " FAILED") << std::endl;
    return failures == 0 ? 0 : 1;
}
