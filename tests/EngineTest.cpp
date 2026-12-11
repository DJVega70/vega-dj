// Headless self-test for the Vega DJ engine: analysis (BPM / grid / key), deck playback (vinyl + key lock),
// tempo, loops, sync, and every effect. Exit code 0 = pass.
#include "../Source/Deck.h"
#include "../Source/Stems.h"
#include "../Source/Engine.h"
#include "../Source/Looper.h"
#include "../Source/VstRack.h"
#include "../Source/LinkSync.h"
#include "../Source/Library.h"
#include "../Source/UsbExport.h"
#include "../Source/LibraryTools.h"
#include "../Source/Quality.h"
#include "../Source/MixMarkers.h"
#include "../Source/CueOut.h"
#include "../Source/MetaLookup.h"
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

/** Live-drummer style track: tempo drifts from bpm0 to bpm1 with a slow wobble. Returns the true beat times. */
static juce::File makeDriftTrack (double bpm0, double bpm1, double seconds, std::vector<double>& beatTimes)
{
    const double sr = 44100.0;
    const int n = (int) (sr * seconds);
    beatTimes.clear();
    for (double tt = 0.41; tt < seconds - 0.2;)
    {
        beatTimes.push_back (tt);
        const double frac = tt / seconds;
        const double bpm = bpm0 + (bpm1 - bpm0) * frac + 1.5 * std::sin (tt * 0.21);
        tt += 60.0 / bpm;
    }
    juce::AudioBuffer<float> b (2, n);
    b.clear();
    juce::Random rng (7);
    for (size_t k = 0; k < beatTimes.size(); ++k)
    {
        const auto i0 = (int) (beatTimes[k] * sr);
        for (int i = 0; i < (int) (0.15 * sr) && i0 + i < n; ++i)
        {
            const double tb = i / sr;
            const float x = (float) (std::sin (2.0 * juce::MathConstants<double>::pi * (55.0 + 120.0 * std::exp (-tb * 40.0)) * tb) * std::exp (-tb * 18.0)) * 0.8f;
            b.addSample (0, i0 + i, x); b.addSample (1, i0 + i, x);
        }
        if (k + 1 < beatTimes.size())
        {
            const auto h0 = (int) (0.5 * (beatTimes[k] + beatTimes[k + 1]) * sr);
            for (int i = 0; i < (int) (0.03 * sr) && h0 + i < n; ++i)
            {
                const float x = (rng.nextFloat() * 2.0f - 1.0f) * 0.25f * (float) std::exp (-(i / sr) * 120.0);
                b.addSample (0, h0 + i, x); b.addSample (1, h0 + i, x);
            }
        }
    }
    for (int i = 0; i < n; ++i)
    {
        const float pad = (float) std::sin (2.0 * juce::MathConstants<double>::pi * 220.0 * i / sr) * 0.05f;
        b.addSample (0, i, pad); b.addSample (1, i, pad);
    }
    auto f = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("vegadj_drift.wav");
    f.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> os (f.createOutputStream().release());
    std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (os.get(), sr, 2, 16, {}, 0));
    os.release();
    w->writeFromAudioSampleBuffer (b, 0, n);
    return f;
}

/** Pretend audio device (e.g. a 384 kHz DAC) for driving Engine's callback directly. */
struct FakeDevice : juce::AudioIODevice
{
    FakeDevice (double r, int b) : juce::AudioIODevice ("Fake", "Fake"), rate (r), block (b) {}
    juce::StringArray getOutputChannelNames() override { return { "1", "2", "3", "4" }; }
    juce::StringArray getInputChannelNames() override { return {}; }
    juce::Array<double> getAvailableSampleRates() override { return { rate }; }
    juce::Array<int> getAvailableBufferSizes() override { return { block }; }
    int getDefaultBufferSize() override { return block; }
    juce::String open (const juce::BigInteger&, const juce::BigInteger&, double, int) override { return {}; }
    void close() override {}
    bool isOpen() override { return true; }
    void start (juce::AudioIODeviceCallback*) override {}
    void stop() override {}
    bool isPlaying() override { return true; }
    juce::String getLastError() override { return {}; }
    int getCurrentBufferSizeSamples() override { return block; }
    double getCurrentSampleRate() override { return rate; }
    int getCurrentBitDepth() override { return 32; }
    juce::BigInteger getActiveOutputChannels() const override { juce::BigInteger b; b.setRange (0, 4, true); return b; }
    juce::BigInteger getActiveInputChannels() const override { return {}; }
    int getOutputLatencyInSamples() override { return 0; }
    int getInputLatencyInSamples() override { return 0; }
    double rate; int block;
};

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

    std::cout << "Fluid Beatgrid" << std::endl;
    {
        check (! t->usesMap(), "programmed track keeps a constant grid");
        std::vector<double> truth;
        auto df = makeDriftTrack (114.0, 126.0, 90.0, truth);
        auto ft = analysis::decode (df, fm);
        analysis::detectBeats (*ft);
        std::cout << "        avg bpm " << ft->bpm << "  map beats " << ft->beatMap.size() << std::endl;
        check (ft->usesMap(), "drifting live track gets a fluid grid");
        int good = 0, total = 0; double worst = 0;
        for (size_t k = 2; k + 4 < truth.size(); ++k)
        {
            const double g = ft->timeAtBeat (std::round (ft->beatAt (truth[k])));
            const double err = std::abs (g - truth[k]);
            worst = juce::jmax (worst, err); ++total; if (err < 0.015) ++good;
        }
        check (good >= total * 95 / 100, "fluid grid lines on the beats (" + juce::String (good) + "/" + juce::String (total) + " within 15 ms, worst "
                                         + juce::String (worst * 1000.0, 1) + " ms)");
        // the same track with a constant grid drifts off
        ft->fluid.store (false);
        int goodConst = 0;
        for (size_t k = 2; k + 4 < truth.size(); ++k)
            if (std::abs (ft->timeAtBeat (std::round (ft->beatAt (truth[k]))) - truth[k]) < 0.015) ++goodConst;
        std::cout << "        a constant grid would fit " << goodConst << "/" << total << std::endl;
        ft->fluid.store (true);
        check (std::abs (ft->bpmAt (truth[10]) - 115.0) < 3.0 && std::abs (ft->bpmAt (truth[truth.size() - 10]) - 125.5) < 3.0, "local tempo follows the drift");

        // SYNC to a fluid track: the follower stays on the beat all the way through
        Deck m (0), fl (1);
        m.prepare (48000.0, 512); fl.prepare (48000.0, 512);
        m.load (ft); fl.load (t);
        renderSeconds (m, 0.01, none); renderSeconds (fl, 0.01, none);
        m.post (Deck::Cmd::playToggle);
        fl.sync.store (true);
        fl.post (Deck::Cmd::playToggle);
        std::vector<float> L (512), R (512);
        double worstPh = 0;
        for (int b = 0; b < (int) (50.0 * 48000 / 512); ++b)
        {
            SyncRef ref { true, m.effBpm.load(), m.phase.load() };
            m.render (L.data(), R.data(), 512, none);
            fl.render (L.data(), R.data(), 512, ref);
            if (b > 200)
            {
                double dph = std::abs (m.phase.load() - fl.phase.load());
                worstPh = juce::jmax (worstPh, juce::jmin (dph, 1.0 - dph));
            }
        }
        std::cout << "        master now " << m.effBpm.load() << " BPM, follower " << fl.effBpm.load() << std::endl;
        check (worstPh < 0.05, "SYNC follows a fluid master (worst phase error " + juce::String (worstPh, 3) + " beat)");
        // SET 1.1 on a fluid grid
        fl.sync.store (false);
        m.post (Deck::Cmd::pause);
        m.post (Deck::Cmd::seekSeconds, 0, truth[41] + 0.004);
        m.post (Deck::Cmd::gridDownbeat);
        renderSeconds (m, 0.02, none);
        const double bAt = ft->beatAt (truth[41]);
        check (std::abs (bAt - std::round (bAt / 4.0) * 4.0) < 0.05, "SET 1.1 on a fluid grid makes that beat a downbeat");
    }

    std::cout << "Vinyl scratch" << std::endl;
    {
        // a 300 Hz tone, the record held and pushed at normal speed - but the jog ticks arrive in bursts (0, 2x, 0, 2x ...),
        // like USB MIDI does. The pitch must stay steady (no tearing), then follow a back-and-forth scratch smoothly.
        const double sr = 48000.0;
        auto ts = std::make_shared<Track>();
        ts->sampleRate = sr; ts->numFrames = (juce::int64) (sr * 60); ts->bpm = 120; ts->firstBeat = 0;
        ts->audio.setSize (2, (int) ts->numFrames);
        for (int i = 0; i < (int) ts->numFrames; ++i) { const float x = 0.5f * (float) std::sin (2 * juce::MathConstants<double>::pi * 300.0 * i / sr); ts->audio.setSample (0, i, x); ts->audio.setSample (1, i, x); }
        Deck v (3);
        v.prepare (sr, 512);
        v.load (ts);
        std::vector<float> L (512), R (512), out;
        v.render (L.data(), R.data(), 512, none);
        v.vinyl.store (true);
        v.keylock.store (true);   // scratching must bypass key lock
        v.post (Deck::Cmd::seekSeconds, 0, 20.0);
        v.post (Deck::Cmd::play);
        for (int b = 0; b < 50; ++b) v.render (L.data(), R.data(), 512, none);
        v.jogTouch.store (true);
        const double ticksPerBlockAtNormal = 512.0 / sr / 1.8 * v.jogTicksPerRev.load();
        double acc = 0;
        for (int b = 0; b < 400; ++b)
        {
            acc += ticksPerBlockAtNormal;
            if (b % 2 == 1) { const int t = (int) acc; v.jogScratchTicks.fetch_add (t); acc -= t; }   // bursts every other block
            v.render (L.data(), R.data(), 512, none);
            if (b > 60) out.insert (out.end(), L.begin(), L.end());
        }
        // pitch steadiness from zero-crossing periods
        std::vector<double> zc;
        for (size_t i = 1; i < out.size(); ++i)
            if (out[i - 1] < 0 && out[i] >= 0) zc.push_back ((double) i - 1 + out[i - 1] / (out[i - 1] - out[i]));
        double mean = 0, var = 0; int np = 0;
        for (size_t i = 1; i < zc.size(); ++i) { mean += zc[i] - zc[i - 1]; ++np; }
        mean /= juce::jmax (1, np);
        for (size_t i = 1; i < zc.size(); ++i) var += std::pow (zc[i] - zc[i - 1] - mean, 2);
        const double wobble = std::sqrt (var / juce::jmax (1, np)) / mean * 100.0;
        const double hz = sr / mean;
        check (wobble < 3.0 && std::abs (hz - 300.0) < 12.0, "scratch: bursty jog at normal speed keeps a steady pitch (" + juce::String (hz, 1) + " Hz, wobble " + juce::String (wobble, 2) + " %)");

        // back-and-forth: 3 Hz hand motion; the output must never jump (continuous waveform)
        float worst = 0, prev = out.back();
        for (int b = 0; b < 300; ++b)
        {
            const double t0 = b * 512.0 / sr, t1 = (b + 1) * 512.0 / sr;
            const double turns = 0.15 * (std::sin (2 * juce::MathConstants<double>::pi * 3.0 * t1) - std::sin (2 * juce::MathConstants<double>::pi * 3.0 * t0));
            acc += turns * v.jogTicksPerRev.load();
            const int t = (int) acc; v.jogScratchTicks.fetch_add (t); acc -= t;
            v.render (L.data(), R.data(), 512, none);
            for (int i = 0; i < 512; ++i) { worst = std::max (worst, std::abs (L[(size_t) i] - prev)); prev = L[(size_t) i]; }
        }
        // peak hand speed: 0.15 turns * 2pi*3 Hz = 2.83 turns/s = 5.1x normal -> up to ~1.5 kHz tone
        const float maxStep = (float) (0.5 * 2 * juce::MathConstants<double>::pi * 300.0 * 6.0 / sr) * 1.2f;
        check (worst < maxStep, "scratch: back-and-forth stays continuous, no tearing (worst step " + juce::String (worst, 3) + " < " + juce::String (maxStep, 3) + ")");
        v.jogTouch.store (false);
        for (int b = 0; b < 20; ++b) v.render (L.data(), R.data(), 512, none);
    }

    std::cout << "Key lock quality" << std::endl;
    {
        // 1 kHz sine at -3 % with key lock, key +2: how clean is the output (energy outside the expected tone)?
        const double sr = 48000.0;
        auto ts = std::make_shared<Track>();
        ts->sampleRate = sr; ts->numFrames = (juce::int64) (sr * 30); ts->bpm = 120; ts->firstBeat = 0;
        ts->audio.setSize (2, (int) ts->numFrames);
        for (int i = 0; i < (int) ts->numFrames; ++i) { const float x = 0.5f * (float) std::sin (2 * juce::MathConstants<double>::pi * 1000.0 * i / sr); ts->audio.setSample (0, i, x); ts->audio.setSample (1, i, x); }
        for (bool hq : { false, true })
        {
            Deck::highQualityStretch.store (hq);
            Deck q (3);
            q.prepare (sr, 512);
            q.load (ts);
            std::vector<float> L (512), R (512);
            q.render (L.data(), R.data(), 512, none);
            q.tempoRange.store (1); q.tempo.store (-0.3f); q.keyShift.store (2);
            q.post (Deck::Cmd::play);
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            std::vector<float> outBuf;
            for (int b = 0; b < (int) (10 * sr / 512); ++b) { q.render (L.data(), R.data(), 512, none); if (b > 200) outBuf.insert (outBuf.end(), L.begin(), L.end()); }
            const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
            // fit the expected tone (1000 Hz * 2^(2/12)) and measure what's left
            const double f = 1000.0 * std::pow (2.0, 2.0 / 12.0);
            double ss = 0, cc = 0, sc = 0, ys = 0, yc = 0, yy = 0;
            for (size_t i = 0; i < outBuf.size(); ++i)
            {
                const double w = 2 * juce::MathConstants<double>::pi * f * (double) i / sr, sn = std::sin (w), cs = std::cos (w), y = outBuf[i];
                ss += sn * sn; cc += cs * cs; sc += sn * cs; ys += y * sn; yc += y * cs; yy += y * y;
            }
            const double det = ss * cc - sc * sc, a = (ys * cc - yc * sc) / det, b2 = (yc * ss - ys * sc) / det;
            const double resid = juce::jmax (1.0e-12, yy - a * ys - b2 * yc);
            std::cout << "        " << (hq ? "HIGH    " : "STANDARD") << "  clean tone vs artifacts " << juce::String (10.0 * std::log10 ((yy - resid) / resid), 1)
                      << " dB   CPU " << juce::String (ms / 100.0, 1) << " % of one core per deck" << std::endl;
        }
        // kicks through the real deck path (44.1 kHz track on a 48 kHz device, synced 2.9 % slower, key lock on)
        auto kick = [] (double t) { return t < 0 || t > 0.25 ? 0.0f : (float) (std::sin (2 * juce::MathConstants<double>::pi * (50 + 160 * std::exp (-t * 35)) * t) * std::exp (-t * 14) * 0.8); };
        auto tk = std::make_shared<Track>();
        const double tsr = 44100.0, beat = 60.0 / 124.0;
        tk->sampleRate = tsr; tk->numFrames = (juce::int64) (tsr * 30); tk->bpm = 124; tk->firstBeat = 0;
        tk->audio.setSize (2, (int) tk->numFrames);
        for (int i = 0; i < (int) tk->numFrames; ++i) { const float x = kick (std::fmod (i / tsr, beat)) + 0.08f * (float) std::sin (2 * juce::MathConstants<double>::pi * 220.0 * i / tsr); tk->audio.setSample (0, i, x); tk->audio.setSample (1, i, x); }
        for (bool hq : { false, true })
        {
            Deck::highQualityStretch.store (hq);
            Deck q (2);
            q.prepare (sr, 512);
            q.load (tk);
            std::vector<float> L (512), R (512), out;
            q.render (L.data(), R.data(), 512, none);
            q.tempoRange.store (1); q.tempo.store (-0.29f);
            q.post (Deck::Cmd::play);
            for (int b = 0; b < (int) (12 * sr / 512); ++b) { q.render (L.data(), R.data(), 512, none); out.insert (out.end(), L.begin(), L.end()); }
            std::vector<float> ref ((size_t) (sr * 0.12));
            for (size_t i = 0; i < ref.size(); ++i) ref[i] = kick (i / sr);
            const double period = beat / 0.971 * sr;
            double score = 0; int cnt = 0;
            for (int k = 4; k < 20; ++k)
            {
                double best = 0;
                for (long off = -1200; off <= 1200; off += 1)
                {
                    const long s0 = (long) (k * period) + off;
                    if (s0 < 0 || s0 + (long) ref.size() >= (long) out.size()) continue;
                    double xy = 0, xx = 0, yy = 0;
                    for (size_t i = 0; i < ref.size(); i += 3) { xy += ref[i] * out[(size_t) s0 + i]; xx += ref[i] * ref[i]; yy += out[(size_t) s0 + i] * out[(size_t) s0 + i]; }
                    best = juce::jmax (best, xy / std::sqrt (xx * yy + 1e-12));
                }
                score += best; ++cnt;
            }
            score /= juce::jmax (1, cnt);
            std::cout << "        " << (hq ? "HIGH    " : "STANDARD") << "  kick shape kept " << juce::String (score, 3) << std::endl;
            if (hq) check (score > 0.9, "HIGH key lock keeps kicks tight (" + juce::String (score, 3) + ", 1.0 = untouched)");
        }
        Deck::highQualityStretch.store (true);
    }

    std::cout << "High sample-rate devices" << std::endl;
    {
        auto ts = std::make_shared<Track>();
        ts->sampleRate = 44100.0; ts->numFrames = (juce::int64) (44100 * 20); ts->bpm = 120; ts->firstBeat = 0;
        ts->audio.setSize (2, (int) ts->numFrames);
        for (int i = 0; i < (int) ts->numFrames; ++i) { const float x = 0.4f * (float) std::sin (2 * juce::MathConstants<double>::pi * 1000.0 * i / 44100.0); ts->audio.setSample (0, i, x); ts->audio.setSample (1, i, x); }
        for (auto [rate, block] : { std::pair<double, int> { 384000.0, 4096 }, { 192000.0, 1000 }, { 48000.0, 256 } })
        {
            Engine eng;
            FakeDevice fd (rate, block);
            eng.audioDeviceAboutToStart (&fd);
            eng.decks[0]->load (ts);
            std::vector<float> c0 (block), c1 (block), c2 (block), c3 (block);
            float* outs[4] { c0.data(), c1.data(), c2.data(), c3.data() };
            juce::AudioIODeviceCallbackContext ctx;
            eng.audioDeviceIOCallbackWithContext (nullptr, 0, outs, 4, block, ctx);
            eng.decks[0]->post (Deck::Cmd::play);
            std::vector<float> rec;
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            const int calls = (int) (3.0 * rate / block);
            for (int c = 0; c < calls; ++c) { eng.audioDeviceIOCallbackWithContext (nullptr, 0, outs, 4, block, ctx); if (c > calls / 2) rec.insert (rec.end(), c0.begin(), c0.end()); }
            const double cpu = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0 / 3.0;
            // a clean 1 kHz tone at the device rate: fit it, measure what's left; and no clicks
            double ss = 0, cc = 0, sc = 0, ys = 0, yc = 0, yy = 0, jump = 0;
            for (size_t i = 0; i < rec.size(); ++i)
            {
                const double w = 2 * juce::MathConstants<double>::pi * 1000.0 * (double) i / rate, sn = std::sin (w), cs = std::cos (w), y = rec[i];
                ss += sn * sn; cc += cs * cs; sc += sn * cs; ys += y * sn; yc += y * cs; yy += y * y;
                if (i > 1) jump = juce::jmax (jump, (double) std::abs (rec[i] - 2 * rec[i - 1] + rec[i - 2]));
            }
            const double det = ss * cc - sc * sc, a = (ys * cc - yc * sc) / det, b2 = (yc * ss - ys * sc) / det;
            const double resid = juce::jmax (1.0e-12, yy - a * ys - b2 * yc), snr = 10.0 * std::log10 ((yy - resid) / resid);
            const double maxStep = 0.4 * std::pow (2 * juce::MathConstants<double>::pi * 1000.0 / rate, 2.0) * 4.0;   // a clean sine's 2nd difference, with margin
            std::cout << "        " << rate / 1000.0 << " kHz, block " << block << ": engine at " << eng.getSampleRate() / 1000.0 << " kHz, tone "
                      << juce::String (snr, 1) << " dB clean, CPU " << juce::String (cpu * 100.0, 1) << " %" << std::endl;
            check (snr > 40.0 && jump < juce::jmax (maxStep, 0.02), juce::String (rate / 1000.0) + " kHz device: clean, glitch-free output");
            if (rate > 50000.0) check (eng.getSampleRate() <= 50000.0, "mixing at 48 kHz inside, oversampled at the output");
            eng.audioDeviceStopped();
        }
    }

    std::cout << "File type / bitrate" << std::endl;
    {
        auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("vegadj_mp3");
        dir.deleteRecursively(); dir.createDirectory();
        // hand-built MPEG-1 Layer III files: ID3 tag, then frames (320 kbps, 44.1 kHz, joint stereo: FF FB E0 64)
        auto build = [&] (const juce::String& name, int brIndex, const char* tag, juce::uint32 frames, juce::uint32 bytes)
        {
            juce::MemoryOutputStream o;
            const uint8_t id3[10] { 'I', 'D', '3', 3, 0, 0, 0, 0, 0x0f, 0x74 };   // 2036-byte tag (syncsafe)
            o.write (id3, 10);
            for (int i = 0; i < 2036; ++i) o.writeByte (0);
            static const int br[16] { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 };
            const int len = 144 * br[brIndex] * 1000 / 44100;
            for (int fr = 0; fr < 4; ++fr)
            {
                juce::MemoryBlock m ((size_t) len, true);
                auto* b = static_cast<uint8_t*> (m.getData());
                b[0] = 0xFF; b[1] = 0xFB; b[2] = (uint8_t) (brIndex << 4); b[3] = 0x64;
                if (fr == 0 && tag != nullptr)
                {
                    std::memcpy (b + 36, tag, 4);
                    b[43] = 3;   // flags: frames + bytes
                    for (int k = 0; k < 4; ++k) { b[44 + k] = (uint8_t) (frames >> (24 - 8 * k)); b[48 + k] = (uint8_t) (bytes >> (24 - 8 * k)); }
                }
                o.write (m.getData(), m.getSize());
            }
            auto f = dir.getChildFile (name);
            f.replaceWithData (o.getData(), o.getDataSize());
            return f;
        };
        int kb = 0; bool vb = false;
        check (probeMp3Bitrate (build ("cbr.mp3", 14, nullptr, 0, 0), kb, vb) && kb == 320 && ! vb, "MP3 CBR 320 read from the frame header");
        check (probeMp3Bitrate (build ("info.mp3", 9, "Info", 0, 0), kb, vb) && kb == 128 && ! vb, "MP3 with LAME Info header = CBR 128");
        // VBR: 10000 frames (261.2 s), 8 MB of audio -> 245 kbps average
        check (probeMp3Bitrate (build ("vbr.mp3", 9, "Xing", 10000, 8000000), kb, vb) && vb && std::abs (kb - 245) <= 1, "MP3 VBR average from the Xing header (" + juce::String (kb) + ")");
        TrackInfo ti; ti.file = dir.getChildFile ("x.flac");
        check (ti.format() == "FLAC" && ti.lossless() && ti.qualityRank() > 320, "FLAC shown as lossless, sorts above any MP3");
        ti.file = dir.getChildFile ("x.mp3"); ti.kbps = 245; ti.vbr = true;
        check (ti.format() == "MP3 ~245", "label " + ti.format());
        // real encoder output, when a folder of test MP3s is given
        const auto real = juce::SystemStats::getEnvironmentVariable ("VEGA_MP3_DIR", {});
        if (real.isNotEmpty())
            for (const auto& e : juce::RangedDirectoryIterator (juce::File (real), true, "*", juce::File::findFiles))
            {
                const auto q = quality::probe (e.getFile());
                std::cout << "        " << e.getFile().getFileName() << "  ->  " << (q.ok ? q.label() : "unreadable " + q.codec) << "  " << juce::String (q.seconds, 1) << " s" << std::endl;
            }
    }

    std::cout << "Key sync" << std::endl;
    {
        int worst = 0; bool allOk = true;
        for (int a = 0; a < 24; ++a)
            for (int b = 0; b < 24; ++b)
            {
                const int s = Engine::keySyncShift (a, b);
                worst = juce::jmax (worst, std::abs (s));
                const auto ca = analysis::camelot (analysis::shiftKey (a, s)), cb = analysis::camelot (b);
                const int na = ca.getIntValue(), nb = cb.getIntValue(), d = ((na - nb) % 12 + 12) % 12;
                const bool ok = na == nb || (ca.getLastCharacter() == cb.getLastCharacter() && (d == 1 || d == 11));
                if (! ok && s != 0) allOk = false;
            }
        check (worst <= 3 && allOk, "key sync: always a compatible key, never more than 3 semitones (worst " + juce::String (worst) + ")");
        check (Engine::keySyncShift (21, 21) == 0 && Engine::keySyncShift (0, 21) == 0, "already compatible (same / relative) = no shift");
    }

    std::cout << "Pre-Trigger" << std::endl;
    {
        Deck pd (2);
        pd.prepare (48000.0, 512);
        auto tp = analysis::decode (file, fm);
        tp->bpm = t->bpm; tp->firstBeat = t->firstBeat;
        pd.load (tp);
        std::vector<float> L (512), R (512);
        auto blocks = [&] (int k) { for (int b = 0; b < k; ++b) pd.render (L.data(), R.data(), 512, none); };
        blocks (2);
        pd.post (Deck::Cmd::seekSeconds, 0, tp->timeAtBeat (8.0));
        pd.post (Deck::Cmd::hotDown, 1); pd.post (Deck::Cmd::hotUp, 1);
        blocks (2);
        pd.post (Deck::Cmd::pause);
        pd.post (Deck::Cmd::seekSeconds, 0, tp->timeAtBeat (20.3));
        blocks (2);
        pd.preTrigger.store (1);
        pd.post (Deck::Cmd::play);
        blocks (4);
        const double bp0 = pd.beatPos.load();
        pd.post (Deck::Cmd::hotDown, 1); pd.post (Deck::Cmd::hotUp, 1);
        blocks (1);
        check (pd.beatPos.load() > 20.0 && pd.pendingCue.load() == 1, "pre-triggered hot cue waits (beat " + juce::String (pd.beatPos.load(), 2) + ")");
        const int nb = 40;
        blocks (nb - 1);
        const double unjumped = bp0 + nb * 512.0 / 48000.0 * tp->bpm / 60.0;
        const double expect = unjumped - (std::floor (bp0) + 1.0 - 8.0);
        check (pd.pendingCue.load() < 0 && std::abs (pd.beatPos.load() - expect) < 0.03,
               "fires on the next beat with the phase kept (beat " + juce::String (pd.beatPos.load(), 3) + ", expected " + juce::String (expect, 3) + ")");
    }

    std::cout << "Looper" << std::endl;
    {
        Looper lp;
        const double sr = 48000.0;
        lp.prepare (sr);
        lp.lengthBars.store (2);
        lp.volume.store (1.0f);
        const int n = 480;                       // 0.01 s blocks
        std::vector<float> sl (n), sr2 (n), ol (n), orr (n);
        juce::int64 g = 0;                       // global sample = master time at 120 BPM, beat 0 at sample 0
        auto run = [&] (int blocks)
        {
            for (int b = 0; b < blocks; ++b)
            {
                for (int i = 0; i < n; ++i) { sl[(size_t) i] = sr2[(size_t) i] = (float) ((g + i) % 1000000) / 1.0e6f; ol[(size_t) i] = orr[(size_t) i] = 0.0f; }
                const double beat = g / sr * 2.0;
                lp.process (sl.data(), sr2.data(), ol.data(), orr.data(), n, 120.0, std::fmod (beat, 32.0));
                g += n;
            }
        };
        run (75);                                 // master at beat 1.5
        lp.press (0);
        run (1);
        check (lp.state (0) == Looper::armed, "layer arms and waits for the next bar");
        run (126);                                // beat 4.0 (2 s) -> recording
        check (lp.state (0) == Looper::recording, "recording starts on the bar");
        run (400);                                // 8 beats = 4 s later
        check (lp.state (0) == Looper::playing && lp.bars (0) == 2, "2 bars recorded, now looping");
        run (300);
        // playback at master time t plays what was recorded at the same place in the loop: t - 4 s * k
        double worst = 0;
        const juce::int64 g0 = g;
        run (1);
        for (int i = 0; i < n; ++i)
        {
            const juce::int64 t = g0 + i;
            juce::int64 rec = 96000 + ((t - 96000) % 192000);     // recording window: beat 4-12 = samples 96000 .. 288000
            worst = juce::jmax (worst, (double) std::abs (ol[(size_t) i] - (float) (rec % 1000000) / 1.0e6f));
        }
        check (worst < 2.0e-3, "loop plays back in time with the master bars (err " + juce::String (worst, 5) + ")");
        lp.press (0);                             // mute
        run (100);
        float pk = 0; for (auto x : ol) pk = juce::jmax (pk, std::abs (x));
        check (lp.muted (0) && pk < 1.0e-3f, "press again mutes the layer");
        lp.clear (0); run (1);
        check (lp.state (0) == Looper::empty, "clear");
    }

    std::cout << "VST3 hosting" << std::endl;
    {
        juce::ScopedJuceInitialiser_GUI gui;
        VstRack rack;
        rack.prepare (48000.0, 512);
        juce::OwnedArray<juce::PluginDescription> found;
        juce::VST3PluginFormat vst3;
        vst3.findAllTypesForFile (found, VEGA_TEST_VST3);
        check (found.size() == 1, "test VST3 found (" + juce::String (VEGA_TEST_VST3) + ")");
        if (found.size() == 1)
        {
            juce::String err;
            auto inst = rack.formats.createPluginInstance (*found[0], 48000.0, 512, err);
            check (inst != nullptr, "VST3 instance created " + err);
            rack.install (0, std::move (inst));
            rack.units[0].target.store (2);              // channel 3
            rack.units[0].on.store (true);
            rack.setTransport (127.0, 16.0, true);
            std::vector<float> L (512, 0.8f), R (512, -0.4f);
            for (int t = 0; t < 5; ++t) rack.process (t, L.data(), R.data(), 512);   // hand-over happens here
            std::fill (L.begin(), L.end(), 0.8f); std::fill (R.begin(), R.end(), -0.4f);
            rack.process (0, L.data(), R.data(), 512);
            check (std::abs (L[100] - 0.8f) < 1.0e-6f, "other channels untouched");
            rack.process (2, L.data(), R.data(), 512);
            check (std::abs (L[100] - 0.4f) < 1.0e-5f && std::abs (R[100] + 0.2f) < 1.0e-5f, "plug-in processes its channel (gain 0.5)");
            auto* p = rack.instance (0);
            const auto params = p != nullptr ? p->getParameters() : juce::Array<juce::AudioProcessorParameter*>();
            const float hostBpm = params.size() > 0 ? params[0]->getValue() * 300.0f : 0.0f;
            check (std::abs (hostBpm - 127.0f) < 0.5f, "plug-in sees the DJ tempo (" + juce::String (hostBpm, 1) + " BPM)");
            rack.units[0].on.store (false);
            std::fill (L.begin(), L.end(), 0.8f);
            rack.process (2, L.data(), R.data(), 512);
            rack.process (2, L.data(), R.data(), 512);
            check (std::abs (L[100] - 0.8f) < 1.0e-5f, "unit off = dry");
            auto state = rack.saveState();
            check (state != nullptr && state->getChildElement (0)->getChildByName ("PLUGIN") != nullptr, "rack state saves the plug-in");
            rack.unload (0);
            rack.process (0, L.data(), R.data(), 512);
            rack.releaseRetired();
            check (rack.instance (0) == nullptr, "unload");
        }
    }

    std::cout << "Ableton Link" << std::endl;
    {
        LinkSync a, b;
        a.enable (true); b.enable (true);
        int waited = 0;
        while ((a.peers() == 0 || b.peers() == 0) && waited < 4000) { juce::Thread::sleep (50); waited += 50; }
        if (a.peers() == 0)
            std::cout << "  skip  no network for Link discovery here (" << waited << " ms)" << std::endl;
        else
        {
            check (true, "two Link sessions see each other");
            a.lead (128.0, 9.0, 0.0);
            waited = 0;
            while (std::abs (b.sessionAt (0.0).bpm - 128.0) > 0.01 && waited < 3000) { juce::Thread::sleep (50); waited += 50; }
            const auto sb = b.sessionAt (0.0), sa = a.sessionAt (0.0);
            check (std::abs (sb.bpm - 128.0) < 0.01, "our tempo reaches the other app (" + juce::String (sb.bpm, 2) + ")");
            double d = std::fmod (sa.beat - sb.beat, 4.0); if (d > 2) d -= 4; if (d < -2) d += 4;
            check (std::abs (d) < 0.05, "bars line up (" + juce::String (d, 3) + " beat)");
        }
        a.enable (false); b.enable (false);
    }

    std::cout << "rekordbox import" << std::endl;
    {
        // run against a scratch home folder so the real library isn't touched
        auto home = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("vegadj_home");
        home.deleteRecursively(); home.createDirectory();
        const auto oldHome = juce::SystemStats::getEnvironmentVariable ("HOME", {});
        setenv ("HOME", home.getFullPathName().toRawUTF8(), 1);
        auto music = home.getChildFile ("Music/House");
        music.createDirectory();
        auto a = music.getChildFile ("Artist A - Deep One.wav"), b = music.getChildFile ("Live Band - Groove.wav");
        file.copyFileTo (a);
        juce::File (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("vegadj_drift.wav")).copyFileTo (b);
        auto loc = [] (const juce::File& f) { return "file://localhost" + juce::URL::addEscapeChars (f.getFullPathName(), false).replace ("%2F", "/"); };
        juce::String x;
        x << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<DJ_PLAYLISTS Version=\"1.0.0\"><PRODUCT Name=\"rekordbox\" Version=\"6.8.5\"/>"
          << "<COLLECTION Entries=\"3\">"
          << "<TRACK TrackID=\"11\" Name=\"Deep One\" Artist=\"Artist A\" TotalTime=\"60\" AverageBpm=\"124.00\" Tonality=\"8A\" Rating=\"204\" Colour=\"0xFF0000\" Location=\"" << loc (a) << "\">"
          << "<TEMPO Inizio=\"0.854\" Bpm=\"124.00\" Metro=\"4/4\" Battito=\"2\"/>"
          << "<POSITION_MARK Name=\"\" Type=\"0\" Start=\"8.1\" Num=\"0\"/><POSITION_MARK Name=\"\" Type=\"0\" Start=\"20.0\" Num=\"3\"/><POSITION_MARK Name=\"\" Type=\"0\" Start=\"30.5\" Num=\"-1\"/></TRACK>"
          << "<TRACK TrackID=\"12\" Name=\"Groove\" Artist=\"Live Band\" TotalTime=\"90\" AverageBpm=\"120.00\" Tonality=\"F#m\" Location=\"" << loc (b) << "\">"
          << "<TEMPO Inizio=\"0.41\" Bpm=\"115.00\" Metro=\"4/4\" Battito=\"1\"/><TEMPO Inizio=\"29.6274\" Bpm=\"120.00\" Metro=\"4/4\" Battito=\"1\"/><TEMPO Inizio=\"59.6274\" Bpm=\"125.00\" Metro=\"4/4\" Battito=\"1\"/></TRACK>"
          << "<TRACK TrackID=\"13\" Name=\"Gone\" Artist=\"Nobody\" Location=\"file://localhost/nowhere/gone.mp3\"/>"
          << "</COLLECTION><PLAYLISTS><NODE Type=\"0\" Name=\"ROOT\" Count=\"1\"><NODE Type=\"0\" Name=\"Gigs\" Count=\"1\">"
          << "<NODE Name=\"Friday\" Type=\"1\" KeyType=\"0\" Entries=\"3\"><TRACK Key=\"12\"/><TRACK Key=\"11\"/><TRACK Key=\"13\"/></NODE></NODE></NODE></PLAYLISTS></DJ_PLAYLISTS>";
        auto xf = home.getChildFile ("rekordbox.xml");
        xf.replaceWithText (x);
        {
            Library lib;
            const auto r = lib.importRekordbox (xf);
            std::cout << "        " << r.tracks << " tracks, " << r.grids << " grids (" << r.fluid << " fluid), " << r.cues << " cues, "
                      << r.playlists << " playlists, " << r.missing << " missing" << std::endl;
            check (r.error.isEmpty() && r.tracks == 3 && r.missing == 1 && r.grids == 2 && r.fluid == 1 && r.cues == 3, "collection read");
            check (lib.playlists.size() == 1 && lib.playlists[0].name == "Gigs / Friday" && lib.playlists[0].files.size() == 3
                   && lib.playlists[0].files[0] == b, "playlist with folder path and order");
            bool covered = false;
            for (auto& fo : lib.folders) covered |= music == fo || music.isAChildOf (fo);
            check (covered, "tracks are inside a music folder");
            auto ta = analysis::decode (a, fm);
            check (lib.applyCache (*ta), "imported analysis used instead of re-analysing");
            check (std::abs (ta->bpm - 124.0) < 1e-6 && analysis::camelot (ta->key) == "8A", "BPM + key");
            const double beat = 60.0 / 124.0;
            check (std::abs (ta->firstBeat - (0.854 - beat + 4 * beat)) < 1e-6 || std::abs (ta->firstBeat - (0.854 - beat)) < 1e-6, "downbeat from Battito");
            check (std::abs (ta->hotCues[0] - 8.1) < 1e-6 && std::abs (ta->hotCues[3] - 20.0) < 1e-6 && ta->memoryCues.size() == 1, "hot cues A + D, memory cue");
            const auto info = lib.infoFor (a);
            check (info.rating == 4 && info.colour > 0, "rating 4 stars + colour");
            auto tb = analysis::decode (b, fm);
            lib.applyCache (*tb);
            check (tb->usesMap() && std::abs (tb->bpmAt (10.0) - 115.0) < 0.1 && std::abs (tb->bpmAt (45.0) - 120.0) < 0.1 && std::abs (tb->bpmAt (70.0) - 125.0) < 0.1,
                   "variable-tempo grid becomes a fluid grid");
            const double b30 = tb->beatAt (29.6274), b60 = tb->beatAt (59.6274);
            check (std::abs (b30 - 56.0) < 0.01 && std::abs (b60 - 116.0) < 0.01, "bars stay in place across tempo changes (" + juce::String (b30, 2) + ", " + juce::String (b60, 2) + ")");
            check (lib.missingFiles().size() == 1, "missing file listed");
            // relocate: the missing file turns up somewhere else
            auto moved = home.getChildFile ("Elsewhere");
            moved.createDirectory();
            file.copyFileTo (moved.getChildFile ("gone.mp3"));
            check (lib.relocate (moved) == 1 && lib.playlists[0].files[2] == moved.getChildFile ("gone.mp3"), "relocate finds the moved file");
            // duplicates
            auto dup = music.getChildFile ("copy/Artist A - Deep One.wav");
            dup.getParentDirectory().createDirectory();
            a.copyFileTo (dup);
            lib.tracks = { lib.infoFor (a), lib.infoFor (dup), lib.infoFor (b) };
            const auto d = lib.findDuplicates();
            check (d.size() == 1 && d[0].size() == 2, "duplicate finder");

            // ---- USB export for CDJs, read back through rekordcrate (the helper's verify)
           #ifdef VEGA_USB_HELPER_EXE
            std::cout << "USB export (CDJ)" << std::endl;
            check (usb::anlzFolder ("/Contents/Loopmasters/UnknownAlbum/Demo Track 1.mp3") == "P016/0000875E", "analysis folder hash matches rekordbox");
            auto stick = home.getChildFile ("USB");
            stick.createDirectory();
            const juce::File helper (VEGA_USB_HELPER_EXE);
            auto run = [&] (std::vector<usb::Playlist> pls) { return usb::exportPlaylists (stick, pls, lib, fm, helper, {}); };
            auto r1 = run ({ { "Friday Set", { a, b } } });
            std::cout << "        " << r1.tracks << " tracks, " << r1.playlists << " playlists, " << r1.copied << " copied  " << r1.error << std::endl;
            for (auto& w : r1.warnings) std::cout << "        warning: " << w << std::endl;
            check (r1.ok && r1.tracks == 2 && r1.playlists == 1, "export written and read back by rekordcrate");
            auto v = juce::JSON::parse (r1.verifyJson);
            juce::var ta2, tb2;
            if (auto* arr = v["tracks"].getArray()) for (auto& t : *arr) (t["title"].toString() == "Deep One" ? ta2 : tb2) = t;
            check (ta2.isObject() && (bool) ta2["audio"] && stick.getChildFile ("Contents/Artist A/Artist A - Deep One.wav").existsAsFile(), "audio copied to /Contents/<artist>/");
            check ((int) ta2["DAT_beats"] > 100 && (int) ta2["first_beat_number"] >= 1, "beat grid in the DAT (" + ta2["DAT_beats"].toString() + " beats)");
            check ((int) ta2["DAT_cues_HotCues"] == 2 && (int) ta2["DAT_cues_MemoryCues"] == 1, "hot cues A + D and the memory cue");
            const auto xc = juce::JSON::toString (ta2["EXT_xcues_HotCues"], true);
            check (xc.contains ("8100") && xc.contains ("20000"), "extended hot cues (nxs2) " + xc);
            check ((int) ta2["preview_columns"] == 400 && std::abs ((int) ta2["detail_columns"] - 60 * 150) < 160 && (int) ta2["color_detail_columns"] == (int) ta2["detail_columns"],
                   "waveforms: preview, detail, colour");
            check (std::abs ((double) ta2["tempo"] - 124.0) < 0.01 && ta2["key"].toString() == analysis::keyName (analysis::shiftKey (21, 0)), "BPM + key in the database");
            check (tb2.isObject() && (int) tb2["DAT_beats"] > 150, "fluid-grid track exported beat by beat");
            check (juce::JSON::toString (v["playlists"], true).contains ("VEGA DJ / Friday Set"), "playlist under the VEGA DJ folder");
            // second export adds a playlist and keeps the first
            auto r2 = run ({ { "Warm Up", { b } } });
            auto v2 = juce::JSON::parse (r2.verifyJson);
            check (r2.ok && r2.tracks == 2 && r2.playlists == 2 && v2["playlist_tracks"]["Friday Set"].getArray() != nullptr
                   && v2["playlist_tracks"]["Friday Set"].getArray()->size() == 2, "re-export keeps earlier playlists, no duplicate tracks");
            // a stick that rekordbox made: add to it, keep what's there
            stick.getChildFile ("PIONEER/VegaDJ/manifest.json").deleteFile();
            auto r3 = run ({ { "Friday Set", { a } } });
            auto v3 = juce::JSON::parse (r3.verifyJson);
            std::cout << "        " << juce::JSON::toString (v3["playlists"], true) << "  " << r3.error << std::endl;
            check (r3.ok && r3.playlists == 3 && juce::JSON::toString (v3["playlists"], true).contains ("Friday Set (Vega)") && r3.tracks == 2,
                   "rekordbox stick: added to, nothing removed");
           #else
            std::cout << "  skip  USB export (helper not built)" << std::endl;
           #endif
        }

        // ---- TOOLS: import (high quality only) + remove duplicates
        {
            std::cout << "Import + duplicate tools" << std::endl;
            auto mp3 = [] (const juce::File& f, int brIndex, double secs, int seed)
            {
                static const int br[16] { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 };
                const int len = 144 * br[brIndex] * 1000 / 44100, frames = (int) (secs * 44100 / 1152);
                juce::MemoryOutputStream o;
                juce::Random rng (seed);
                for (int fr = 0; fr < frames; ++fr)
                {
                    juce::MemoryBlock m ((size_t) len, true);
                    auto* b = static_cast<uint8_t*> (m.getData());
                    b[0] = 0xFF; b[1] = 0xFB; b[2] = (uint8_t) (brIndex << 4); b[3] = 0x64;
                    for (int i = 40; i < len; ++i) b[i] = (uint8_t) rng.nextInt (256);
                    o.write (m.getData(), m.getSize());
                }
                f.getParentDirectory().createDirectory();
                f.replaceWithData (o.getData(), o.getDataSize());
            };
            auto pcmFile = [] (const juce::File& f, juce::AudioFormat& fmt, double sr, int bits, double secs, int seed)
            {
                f.getParentDirectory().createDirectory(); f.deleteFile();
                juce::AudioBuffer<float> b (2, (int) (sr * secs));
                juce::Random rng (seed);
                for (int c = 0; c < 2; ++c) for (int i = 0; i < b.getNumSamples(); ++i) b.setSample (c, i, rng.nextFloat() * 0.5f - 0.25f);
                std::unique_ptr<juce::OutputStream> os (f.createOutputStream().release());
                std::unique_ptr<juce::AudioFormatWriter> w (fmt.createWriterFor (os.get(), sr, 2, bits, {}, 0));
                os.release();
                w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
            };
            juce::WavAudioFormat wav; juce::FlacAudioFormat flac; juce::AiffAudioFormat aiff;
            auto L = home.getChildFile ("Lib"), In = home.getChildFile ("Incoming");
            for (auto d : { L.getChildFile ("House"), L.getChildFile ("Downloads"), L.getChildFile ("Mp3"), In.getChildFile ("Pack"), In.getChildFile ("Other") }) d.createDirectory();
            mp3 (L.getChildFile ("House/DJ A - Good.mp3"), 14, 3.0, 1);
            mp3 (L.getChildFile ("House/DJ L - Upgrade Me.mp3"), 14, 4.0, 2);
            pcmFile (L.getChildFile ("House/DJ M - Have Flac.flac"), flac, 44100, 16, 5.0, 3);
            L.getChildFile ("House/DJ A - Good.mp3").copyFileTo (In.getChildFile ("Pack/DJ A - Good.mp3"));        // identical
            mp3 (In.getChildFile ("Pack/DJ B - Low.mp3"), 9, 3.0, 4);                                             // 128 kbps
            pcmFile (In.getChildFile ("Pack/DJ E - Hires.flac"), flac, 96000, 24, 2.0, 5);                       // hi-res
            In.getChildFile ("Pack/DJ E - Hires.flac").copyFileTo (In.getChildFile ("Other/DJ E - Hires.flac"));  // twice in the import
            pcmFile (In.getChildFile ("Pack/DJ F - Studio.wav"), wav, 48000, 24, 2.0, 6);
            pcmFile (In.getChildFile ("Pack/DJ K - Cd.aiff"), aiff, 44100, 16, 2.0, 7);
            pcmFile (In.getChildFile ("Pack/DJ L - Upgrade Me.flac"), flac, 44100, 16, 4.0, 8);                  // better than my MP3
            mp3 (In.getChildFile ("Pack/DJ M - Have Flac.mp3"), 14, 5.0, 9);                                     // worse than my FLAC
            In.getChildFile ("Pack/DJ J - Ogg.ogg").replaceWithText ("not really");
            const auto q = quality::probe (In.getChildFile ("Pack/DJ E - Hires.flac"));
            check (q.ok && q.lossless && q.bits == 24 && q.sampleRate == 96000 && q.hiRes() && q.label() == "FLAC 24/96 hi-res", "quality: " + q.label());
            const auto q2 = quality::probe (In.getChildFile ("Pack/DJ B - Low.mp3"));
            check (q2.ok && q2.kbps == 128 && std::abs (q2.seconds - 3.0) < 0.1, "quality: " + q2.label() + " " + juce::String (q2.seconds, 2) + " s");

            Library tl;
            tl.folders = { L };
            std::vector<TrackInfo> have;
            for (const auto& e : juce::RangedDirectoryIterator (L, true, "*", juce::File::findFiles)) if (Library::isAudioFile (e.getFile())) have.push_back (tl.infoFor (e.getFile()));
            auto dest = L.getChildFile ("New");
            auto plan = tools::planImport (tl, have, In, dest, false, false, 320, 256, {});
            auto res = [&] (const juce::String& name) { for (auto& it : plan.items) if (it.source.getFullPathName().endsWith (name)) return (int) it.result; return -1; };
            using IR = tools::ImportItem;
            for (auto& it : plan.items) std::cout << "        " << (int) it.result << "  " << it.q.label() << "  " << it.source.getFileName() << "  " << it.why << std::endl;
            check (res ("Pack/DJ A - Good.mp3") == IR::duplicate, "import: identical file refused");
            check (res ("DJ B - Low.mp3") == IR::rejected && res ("DJ J - Ogg.ogg") == IR::rejected, "import: 128 kbps MP3 and OGG refused");
            check (res ("DJ F - Studio.wav") == IR::import && res ("DJ K - Cd.aiff") == IR::import, "import: WAV 24/48 + AIFF in");
            check (plan.count (IR::import) == 3 && (res ("Pack/DJ E - Hires.flac") == IR::duplicate) != (res ("Other/DJ E - Hires.flac") == IR::duplicate),
                   "import: hi-res FLAC in once, its second copy refused");
            check (res ("DJ L - Upgrade Me.flac") == IR::better, "import: better version of my MP3 flagged, not imported");
            check (res ("DJ M - Have Flac.mp3") == IR::duplicate, "import: MP3 of a song I have in FLAC refused");
            // with upgrade: swap it in, playlists follow
            tl.playlists.push_back ({ "Sat", false, { L.getChildFile ("House/DJ L - Upgrade Me.mp3") } });
            plan = tools::planImport (tl, have, In, dest, false, true, 320, 256, {});
            auto done = tools::runImport (plan, {});
            for (auto& r : done.relinks) tl.relink (r.from, r.to, r.moveAnalysis);
            check (done.imported == 3 && done.upgraded == 1 && done.errors.isEmpty(), "import ran: " + juce::String (done.imported) + " in, " + juce::String (done.upgraded) + " upgraded");
            check (dest.getChildFile ("Pack/DJ E - Hires.flac").existsAsFile() != dest.getChildFile ("Other/DJ E - Hires.flac").existsAsFile(), "import: hi-res FLAC copied once");
            check (! L.getChildFile ("House/DJ L - Upgrade Me.mp3").existsAsFile(), "import: old MP3 set aside");
            check (tl.playlists.back().files[0] == dest.getChildFile ("Pack/DJ L - Upgrade Me.flac"), "import: playlist points at the FLAC (" + tl.playlists.back().files[0].getFullPathName() + ")");
            check (In.getChildFile ("Pack/DJ E - Hires.flac").existsAsFile(), "source left alone");

            // duplicates: an identical copy (the one in my playlist must stay) + same song MP3/FLAC
            L.getChildFile ("House/DJ A - Good.mp3").copyFileTo (L.getChildFile ("Downloads/DJ A - Good (1).mp3"));
            mp3 (L.getChildFile ("Mp3/DJ M - Have Flac.mp3"), 14, 5.0, 10);
            tl.playlists.push_back ({ "Fri", false, { L.getChildFile ("Downloads/DJ A - Good (1).mp3") } });
            have.clear();
            for (const auto& e : juce::RangedDirectoryIterator (L, true, "*", juce::File::findFiles))
                if (Library::isAudioFile (e.getFile()) && ! e.getFile().getFullPathName().contains ("_Duplicates")) have.push_back (tl.infoFor (e.getFile()));
            auto groups = tools::planDuplicates (tl, have, false, {});
            check (groups.size() == 1 && groups[0].identical && groups[0].keep == L.getChildFile ("Downloads/DJ A - Good (1).mp3"), "duplicates: keeps the copy in my playlist");
            auto groups2 = tools::planDuplicates (tl, have, true, {});
            bool flacKept = false;
            for (auto& g : groups2) if (! g.identical && g.keep.hasFileExtension ("flac") && g.remove.size() == 1 && g.remove[0].hasFileExtension ("mp3")) flacKept = true;
            check (groups2.size() == 2 && flacKept, "same song: FLAC kept over the MP3");
            auto rr = tools::removeDuplicates (groups2, {});
            for (auto& r : rr.relinks) tl.relink (r.from, r.to, r.moveAnalysis);
            check (rr.removed == 2 && ! L.getChildFile ("House/DJ A - Good.mp3").existsAsFile() && L.getChildFile ("Downloads/DJ A - Good (1).mp3").existsAsFile()
                   && ! L.getChildFile ("Mp3/DJ M - Have Flac.mp3").existsAsFile(), "duplicates removed (" + juce::String (rr.removed) + ")");
        }
        setenv ("HOME", oldHome.toRawUTF8(), 1);
    }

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

    std::cout << "Headphones on a second device" << std::endl;
    for (double drift : { 1.0005, 0.9995 })
    {
        // master device 48 kHz / 512 blocks, headphone device 44.1 kHz / 441 blocks whose clock runs 0.05 % off
        CueOut cue;
        cue.setSourceRate (48000.0);
        const double f = 1000.0, inRate = 48000.0, outRate = 44100.0 * drift;
        std::vector<float> a (512), b (512), ol (441), or_ (441);
        double tIn = 0, tOut = 0, ph = 0;
        long long produced = 0;
        float prev = 0, worstJump = 0;
        int pulls = 0;
        while (tOut < 30.0)
        {
            if (tIn <= tOut + 0.002)
            {
                for (int i = 0; i < 512; ++i) { a[(size_t) i] = b[(size_t) i] = 0.5f * (float) std::sin (ph); ph += 2 * juce::MathConstants<double>::pi * f / inRate; }
                cue.push (a.data(), b.data(), 512);
                tIn += 512 / inRate;
            }
            else
            {
                cue.pull (ol.data(), or_.data(), 441, outRate / drift * 1.0);   // the device reports its nominal rate
                tOut += 441 / outRate;
                ++pulls;
                for (int i = 0; i < 441; ++i)
                {
                    if (pulls > 50) worstJump = std::max (worstJump, std::abs (ol[(size_t) i] - prev));
                    prev = ol[(size_t) i];
                }
                produced += 441;
            }
        }
        const float maxStep = (float) (0.5 * 2 * juce::MathConstants<double>::pi * f / 44100.0) * 1.15f;
        check (cue.underruns.load() <= 1 && cue.overruns.load() == 0 && worstJump < maxStep,
               "cue device: 30 s with " + juce::String ((drift - 1) * 100, 2) + "% clock drift, no gaps or clicks (underruns "
               + juce::String (cue.underruns.load()) + ", overruns " + juce::String (cue.overruns.load()) + ", worst step " + juce::String (worstJump, 4) + " / " + juce::String (maxStep, 4) + ")");
    }

    std::cout << "Mix markers" << std::endl;
    {
        // the live log: a new track only counts after it has been the loudest for 4 s
        mixmarkers::Log log;
        log.start();
        for (double t = 0; t < 60; t += 0.1)
        {
            const bool second = t >= 30 && ! (t >= 31 && t < 31.5);          // short blend wobble near the change
            const bool blip = t >= 12 && t < 13;                               // a 1 s cut-over that shouldn't count
            if (blip) log.update (t, "C", "DJ C", "Blip");
            else if (t > 50) log.update (t, {}, {}, {});                        // silence at the end
            else if (second) log.update (t, "B", "DJ B", "Second \"Song\"");
            else log.update (t, "A", "DJ A", "First");
        }
        check (log.markers.size() == 2 && log.markers[0].seconds == 0.0 && std::abs (log.markers[1].seconds - 31.5) < 0.11,
               "mix markers: 2 tracks, change at 31.5 s (" + juce::String ((int) log.markers.size()) + ")");

        // into a WAV and back
        auto wav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("vega_markers_test.wav");
        wav.deleteFile();
        {
            juce::WavAudioFormat fmt;
            std::unique_ptr<juce::OutputStream> os (wav.createOutputStream().release());
            std::unique_ptr<juce::AudioFormatWriter> w (fmt.createWriterFor (os.get(), 48000.0, 2, 24, {}, 0));
            os.release();
            juce::AudioBuffer<float> b (2, 48000 * 40);
            b.clear();
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        }
        auto ms = log.markers;
        bool ok = mixmarkers::embedInWav (wav, ms) && mixmarkers::embedInWav (wav, ms);   // twice: replaces, doesn't stack
        double sr = 0;
        auto back = mixmarkers::readFromWav (wav, sr);
        ok = ok && back.size() == 2 && sr == 48000.0 && back[1].artist == "DJ B" && back[1].title == "Second \"Song\"" && std::abs (back[1].seconds - 31.5) < 0.001;
        check (ok, "mix markers: written into the WAV and read back (cue + labl)");
        {
            juce::WavAudioFormat fmt;
            std::unique_ptr<juce::AudioFormatReader> r (fmt.createReaderFor (new juce::FileInputStream (wav), true));
            check (r != nullptr && r->lengthInSamples == 48000 * 40 && wav.getSize() < 48000 * 40 * 6 + 400, "mix markers: WAV still plays, audio length unchanged");
        }
        const auto cue = mixmarkers::cueSheet (wav, back, "My Mix", "Various Artists");
        check (cue.contains ("TRACK 02 AUDIO") && cue.contains ("INDEX 01 00:31:38") && cue.contains ("TITLE \"Second 'Song'\"")
               && cue.contains ("PERFORMER \"DJ B\"") && cue.contains ("FILE \"vega_markers_test.wav\" WAVE"), "mix markers: CD cue sheet");
        check (mixmarkers::tracklist (back).contains ("02. 00:31  DJ B - Second"), "mix markers: tracklist");
        check (mixmarkers::parseName ("07 - Artist - Title (Mix)", 0).artist == "Artist" && mixmarkers::parseName ("Just A Name", 0).title == "Just A Name",
               "mix markers: names from FL markers");
        if (std::getenv ("VEGA_KEEP_MARKER_WAV") == nullptr) wav.deleteFile();
    }

    std::cout << "Effects" << std::endl;
    {
        juce::Random rng (3);
        std::vector<float> l (512), r (512);
        bool finite = true;
        fx::ColorFx c; c.prepare (48000.0);
        for (int type = 0; type < 6; ++type)
            for (float p : { 0.0f, 0.2f, 0.5f, 0.8f, 1.0f })
                for (int b = 0; b < 20; ++b)
                {
                    for (int i = 0; i < 512; ++i) { l[(size_t) i] = rng.nextFloat() - 0.5f; r[(size_t) i] = rng.nextFloat() - 0.5f; }
                    c.process (l.data(), r.data(), 512, (fx::ColorType) type, p, 124.0);
                    for (int i = 0; i < 512; ++i) finite &= std::isfinite (l[(size_t) i]) && std::abs (l[(size_t) i]) < 20.0f;
                }
        check (finite, "SOUND COLOR FX x6 stable (incl. SPACE, CRUSH)");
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

    std::cout << "Output level (AUTO GAIN + limiter)" << std::endl;
    {
        fx::SoftLimiter lim; lim.prepare (48000.0);
        std::vector<float> l (4800), r (4800);
        float pk = 0, pkIn = 0;
        for (int b = 0; b < 20; ++b)
        {
            for (int i = 0; i < 4800; ++i) { l[(size_t) i] = r[(size_t) i] = 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * (b * 4800 + i) / 48000.0); }
            lim.process (l.data(), r.data(), 4800);
            if (b > 1) for (auto x : l) pk = juce::jmax (pk, std::abs (x));
        }
        check (std::abs (pk - 0.5f) < 0.002f, "limiter leaves a -6 dB signal untouched (" + juce::String (pk, 4) + ")");
        // two loud decks on top of each other: 1.8 peak
        pk = 0; float minG = 0;
        for (int b = 0; b < 20; ++b)
        {
            for (int i = 0; i < 4800; ++i)
            {
                const double t = (b * 4800 + i) / 48000.0;
                l[(size_t) i] = r[(size_t) i] = (float) (0.9 * std::sin (2 * juce::MathConstants<double>::pi * 55.0 * t) + 0.9 * std::sin (2 * juce::MathConstants<double>::pi * 61.0 * t));
                pkIn = juce::jmax (pkIn, std::abs (l[(size_t) i]));
            }
            lim.process (l.data(), r.data(), 4800);
            for (auto x : l) pk = juce::jmax (pk, std::abs (x));
            minG = juce::jmin (minG, lim.reductionDb());
        }
        check (pk <= 0.8914f && pkIn > 1.7f, "limiter: two overlapping hot decks stay under -1 dBFS (in " + juce::String (pkIn, 2) + ", out " + juce::String (pk, 3) + ")");
        // the output must not be squared off: only a few samples may sit right at the ceiling
        int atCeil = 0; for (auto x : l) atCeil += std::abs (x) >= 0.8913f - 1.0e-6f ? 1 : 0;
        check (atCeil < 5, "limiter: no squared-off peaks (" + juce::String (atCeil) + " samples hard-limited)");

        auto tone = [] (float amp)
        {
            auto t = std::make_shared<Track>(); t->sampleRate = 44100.0; t->numFrames = 44100 * 20; t->audio.setSize (2, (int) t->numFrames);
            for (int c = 0; c < 2; ++c) for (int i = 0; i < (int) t->numFrames; ++i) t->audio.setSample (c, i, amp * (float) std::sin (2 * juce::MathConstants<double>::pi * 1000.0 * i / 44100.0));
            analysis::computeLoudness (*t);
            return t;
        };
        auto hot = tone (0.99f), quiet = tone (0.05f);
        check (std::abs (hot->loudness - (-0.0f)) < 1.5f, "loudness of a full-scale 1 kHz stereo tone ~0 LUFS (" + juce::String (hot->loudness, 1) + ")");
        check (hot->gainDb <= -11.5f, "AUTO GAIN turns a hot track down (" + juce::String (hot->gainDb, 1) + " dB)");
        check (quiet->gainDb > 5.5f && quiet->gainDb <= 6.0f, "AUTO GAIN brings a quiet track up, +6 dB at most (" + juce::String (quiet->gainDb, 1) + " dB)");
    }

    std::cout << "MusicBrainz matching" << std::endl;
    {
        check (metalookup::cleanTitle ("01 - Strobe (Original Mix)") == "Strobe", "clean title: track number + (Original Mix) go");
        check (metalookup::cleanTitle ("Losing It [Free Download]") == "Losing It", "clean title: [Free Download] goes");
        check (metalookup::cleanTitle ("Cola (Camelphat Remix)") == "Cola (Camelphat Remix)", "clean title: remix stays");
        check (metalookup::cleanTitle ("Turn Me On feat. Nicki Minaj") == "Turn Me On", "clean title: feat. goes");
        check (metalookup::similarity ("Fisher", "FISHER") == 1.0, "similarity ignores case");
        // a trimmed MusicBrainz /ws/2/recording search response
        const auto json = juce::JSON::parse (R"({"recordings":[
          {"id":"rec-radio","score":100,"title":"Strobe","length":214000,"first-release-date":"2010-02-22",
           "artist-credit":[{"name":"deadmau5"}],
           "releases":[{"id":"rel-comp","title":"Club Hits 2010","status":"Official","date":"2010-06-01","release-group":{"id":"rg-comp","primary-type":"Album","secondary-types":["Compilation"]}}]},
          {"id":"rec-album","score":96,"title":"Strobe","length":637000,"first-release-date":"2009-09-22",
           "artist-credit":[{"name":"deadmau5"}],
           "releases":[{"id":"rel-comp2","title":"Ministry of Sound","status":"Official","date":"2009-11-01","release-group":{"id":"rg-c2","primary-type":"Album","secondary-types":["Compilation"]}},
                       {"id":"rel-album","title":"For Lack of a Better Name","status":"Official","date":"2009-09-22","release-group":{"id":"rg-album","primary-type":"Album"}}]},
          {"id":"rec-other","score":80,"title":"Strobe Light","length":300000,"artist-credit":[{"name":"Someone Else"}],"releases":[]}]})");
        TrackInfo t; t.title = "Strobe (Original Mix)"; t.artist = "Deadmau5"; t.duration = 636.5;
        auto r = metalookup::pickBest (json, t);
        check (r.found && r.recordingId == "rec-album", "picks the recording with the right length (10:37 album version)");
        check (r.album == "For Lack of a Better Name" && r.year == "2009", "album = the artist's own album, not a compilation (" + r.album + ")");
        check (r.artist == "deadmau5" && r.confidence >= 85, "proper artist spelling, sure match (" + juce::String (r.confidence) + "%)");
        TrackInfo u; u.title = "Totally Different Song"; u.artist = "Nobody"; u.duration = 200;
        check (! metalookup::pickBest (json, u).found, "unrelated track: no match");
    }

    file.deleteFile();
    std::cout << (failures == 0 ? "ALL PASSED" : juce::String (failures) + " FAILED") << std::endl;
    return failures == 0 ? 0 : 1;
}
