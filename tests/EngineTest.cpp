// Headless self-test for the Vega DJ engine: analysis (BPM / grid / key), deck playback (vinyl + key lock),
// tempo, loops, sync, and every effect. Exit code 0 = pass.
#include "../Source/Deck.h"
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
