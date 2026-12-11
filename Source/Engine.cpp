#include "WinPerf.h"
#include "Engine.h"

Engine::Engine()
{
    formats.registerBasicFormats();
    for (int i = 0; i < 4; ++i) decks[(size_t) i] = std::make_unique<Deck> (i);
    writerThread.startThread();
    nullDriver.startThread();
}

void Engine::NullDriver::run()
{
    bool prepared = false;
    juce::AudioBuffer<float> out (2, 512);
    while (! threadShouldExit())
    {
        {
        // one block at a time under the hand-over lock: a real device starting (e.g. a new buffer size) waits for
        // this block to finish instead of re-preparing the engine underneath it (that froze / crashed the app)
        const std::lock_guard<std::mutex> handover (engine.nullLock);
        if (engine.realDeviceRunning.load()) { prepared = false; }
        else
        {
        if (! prepared)
        {
            engine.sampleRate = 48000.0;
            for (auto& b : engine.deckBuf) b.setSize (2, chunk);
            engine.masterBuf.setSize (2, chunk); engine.cueBuf.setSize (2, chunk); engine.samplerBuf.setSize (2, chunk); engine.loopSrc.setSize (2, chunk);
            engine.looper.prepare (48000.0);
            engine.vst.prepare (48000.0, chunk);
            for (auto& d : engine.decks) d->prepare (48000.0, chunk);
            for (auto& c : engine.channels) { c.eq.prepare (48000.0); c.colorFx.prepare (48000.0); }
            engine.beatFx.prepare (48000.0, chunk);
            engine.limiter.prepare (48000.0); engine.cueLimiter.prepare (48000.0);
            prepared = true;
        }
        engine.processChunk (512);
        }
        }
        wait (engine.realDeviceRunning.load() ? 100 : 10);
    }
}

Engine::~Engine()
{
    cueOut.close();
    nullDriver.stopThread (2000);
    shutdown();
    writerThread.stopThread (2000);
}

void Engine::start (const juce::XmlElement* saved)
{
    // Prefer the DDJ-1000's own ASIO driver, then its WASAPI endpoint, then the default device.
    juce::String err = deviceManager.initialise (0, 4, saved, true);
    if (saved == nullptr)
    {
        auto tryType = [this] (const juce::String& typeName)
        {
            for (auto* type : deviceManager.getAvailableDeviceTypes())
            {
                if (! type->getTypeName().containsIgnoreCase (typeName)) continue;
                type->scanForDevices();
                for (auto& name : type->getDeviceNames (false))
                    if (name.containsIgnoreCase ("DDJ-1000") || name.containsIgnoreCase ("DDJ1000"))
                    {
                        deviceManager.setCurrentAudioDeviceType (type->getTypeName(), true);
                        auto setup = deviceManager.getAudioDeviceSetup();
                        setup.outputDeviceName = name;
                        setup.inputDeviceName = {};
                        setup.useDefaultOutputChannels = false;
                        setup.outputChannels.clear();
                        setup.outputChannels.setRange (0, 4, true);
                        setup.bufferSize = 256;
                        return deviceManager.setAudioDeviceSetup (setup, true).isEmpty();
                    }
            }
            return false;
        };
       #if JUCE_MAC
        tryType ("CoreAudio");   // macOS: the DDJ-1000 is class compliant, no Pioneer driver needed
       #else
        if (! tryType ("ASIO")) tryType ("Windows Audio");
       #endif
    }

    // nothing open (DDJ driver missing or busy): play through the computer's own output so there is always sound
    if (deviceManager.getCurrentAudioDevice() == nullptr)
    {
        const juce::String wanted = saved != nullptr ? saved->getStringAttribute ("audioOutputDeviceName", saved->getStringAttribute ("audioDeviceName")) : juce::String ("DDJ-1000");
        for (const char* typeName : { "Windows Audio", "DirectSound", "ALSA", "CoreAudio" })
        {
            bool found = false;
            for (auto* type : deviceManager.getAvailableDeviceTypes())
                if (type->getTypeName() == typeName) found = true;
            if (! found) continue;
            deviceManager.setCurrentAudioDeviceType (typeName, true);
            auto setup = deviceManager.getAudioDeviceSetup();
            if (auto* type = deviceManager.getCurrentDeviceTypeObject())
            {
                type->scanForDevices();
                const auto names = type->getDeviceNames (false);
                if (names.isEmpty()) continue;
                setup.outputDeviceName = names[juce::jmax (0, type->getDefaultDeviceIndex (false))];
            }
            setup.inputDeviceName = {};
            setup.useDefaultOutputChannels = true;
            if (deviceManager.setAudioDeviceSetup (setup, true).isEmpty() && deviceManager.getCurrentAudioDevice() != nullptr)
            {
                fallbackDevice = deviceManager.getCurrentAudioDevice()->getName();
                if (saved != nullptr) preferredSetup = std::make_unique<juce::XmlElement> (*saved);
                fallbackNote = (wanted.isNotEmpty() ? "\"" + wanted + "\" couldn't be opened" : juce::String ("The audio device couldn't be opened"))
                             + ", so the sound is playing through \"" + deviceManager.getCurrentAudioDevice()->getName() + "\".";
                break;
            }
        }
    }
    juce::ignoreUnused (err);
    deviceManager.addAudioCallback (this);
}

void Engine::shutdown()
{
    stopRecording();
    deviceManager.removeAudioCallback (this);
    deviceManager.closeAudioDevice();
}

void Engine::audioDeviceAboutToStart (juce::AudioIODevice* dev)
{
    realDeviceRunning.store (true);
    const std::lock_guard<std::mutex> handover (nullLock);   // the stand-in driver has finished its block and stays off
    const double devRate = dev->getCurrentSampleRate();
    int f = 0;
    while (devRate / (double) (1 << f) > 50000.0 && f < 4) ++f;
    oversampleLog2.store (f);
    deviceRate.store (devRate);
    sampleRate = devRate / (double) (1 << f);
    for (auto& b : deckBuf) b.setSize (2, chunk);
    masterBuf.setSize (2, chunk);
    cueBuf.setSize (2, chunk);
    samplerBuf.setSize (2, chunk);
    loopSrc.setSize (2, chunk);
    stage.setSize (4, chunk);
    if (f > 0)
    {
        oversampler = std::make_unique<juce::dsp::Oversampling<float>> (4, (size_t) f, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, false);
        oversampler->initProcessing ((size_t) chunk);
        pend.setSize (4, juce::jmax (dev->getCurrentBufferSizeSamples() * 2, 16384) + (chunk << f) * 2);
    }
    else oversampler.reset();
    pendCount = 0;
    looper.prepare (sampleRate);
    vst.prepare (sampleRate, chunk);
    for (auto& d : decks) d->prepare (sampleRate, chunk);
    for (auto& c : channels) { c.eq.prepare (sampleRate); c.colorFx.prepare (sampleRate); }
    beatFx.prepare (sampleRate, chunk);
    limiter.prepare (sampleRate);
    cueLimiter.prepare (sampleRate);
    load.reset (devRate, dev->getCurrentBufferSizeSamples());
    numOutputs.store (dev->getActiveOutputChannels().countNumberOfSetBits());
    hardwareHeadphones.store (dev->getName().containsIgnoreCase ("DDJ-1000") || dev->getName().containsIgnoreCase ("DDJ1000"));
    xrunBase = dev->getXRunCount(); dropouts.store (0);
    numInputs.store (dev->getActiveInputChannels().countNumberOfSetBits());
    cueOut.setSourceRate (dev->getCurrentSampleRate());
    micWrite = micRead = micAvail = 0;
    micLowF.reset(); micHiF.reset(); micLowSet = micHiSet = -1;
    outLatency.store ((dev->getOutputLatencyInSamples() + dev->getCurrentBufferSizeSamples()) / devRate
                      + (oversampler != nullptr ? oversampler->getLatencyInSamples() / devRate : 0.0));
}

void Engine::audioDeviceStopped() { realDeviceRunning.store (false); }

void Engine::renderStage (int k)
{
    processChunk (k);
    const auto* mL = masterBuf.getReadPointer (0); const auto* mR = masterBuf.getReadPointer (1);
    const auto* cL = cueBuf.getReadPointer (0);    const auto* cR = cueBuf.getReadPointer (1);
    if (routing.load() == 1 && stageOuts >= 2)   // split mono: phones left, master right
    {
        auto* o0 = stage.getWritePointer (0); auto* o1 = stage.getWritePointer (1);
        for (int i = 0; i < k; ++i) { o0[i] = 0.5f * (cL[i] + cR[i]); o1[i] = 0.5f * (mL[i] + mR[i]); }
        stage.clear (2, 0, k); stage.clear (3, 0, k);
    }
    else
    {
        stage.copyFrom (0, 0, mL, k); stage.copyFrom (1, 0, mR, k);
        stage.copyFrom (2, 0, cL, k); stage.copyFrom (3, 0, cR, k);
    }
    if (recording.load())
    {
        const juce::ScopedTryLock sl (writerLock);
        if (sl.isLocked() && writer != nullptr)
        {
            const float* chans[2] { mL, mR };
            writer->write (chans, k);
            recordedFrames.fetch_add (k);
        }
    }
}

void Engine::audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut, int n,
                                               const juce::AudioIODeviceCallbackContext&)
{
    winperf::proAudioThread();
    juce::AudioProcessLoadMeasurer::ScopedTimer timer (load, n);
    stageOuts = numOut;
    // mic inputs -> ring (engine rate: every 2^f-th sample of an oversampled device; speech has nothing up there)
    if (micMode.load() != 0 && numIn > 0 && in != nullptr)
    {
        const int step = 1 << oversampleLog2.load();
        const int size = micRing.getNumSamples();
        for (int i = 0; i < n; i += step)
        {
            for (int c = 0; c < 2; ++c)
            {
                const float* src = c < numIn ? in[c] : nullptr;
                micRing.setSample (c, micWrite, src != nullptr ? src[i] : 0.0f);
            }
            micWrite = (micWrite + 1) % size;
            if (micAvail < size) ++micAvail; else micRead = (micRead + 1) % size;
        }
    }
    else micAvail = 0;
    auto emit = [&] (const juce::AudioBuffer<float>& src, int srcStart, int dstStart, int k)
    {
        for (int ch = 0; ch < numOut; ++ch)
        {
            if (out[ch] == nullptr) continue;
            if (ch < 4) juce::FloatVectorOperations::copy (out[ch] + dstStart, src.getReadPointer (ch, srcStart), k);
            else if (ch < 6 && routing.load() == 0)   // BOOTH: outputs 5/6 = master x BOOTH LEVEL
                juce::FloatVectorOperations::copyWithMultiply (out[ch] + dstStart, src.getReadPointer (ch - 4, srcStart), boothVol.load(), k);
            else juce::FloatVectorOperations::clear (out[ch] + dstStart, k);
        }
        if (cueOut.isOpen()) cueOut.push (src.getReadPointer (2, srcStart), src.getReadPointer (3, srcStart), k);   // headphones on a 2nd device
    };

    if (oversampler == nullptr)
    {
        for (int done = 0; done < n;)
        {
            const int k = juce::jmin (chunk, n - done);
            renderStage (k);
            emit (stage, 0, done, k);
            done += k;
        }
    }
    else
    {
        // engine rate -> device rate: render just enough, oversample, hand the device exactly n samples
        const int f = oversampleLog2.load();
        while (pendCount < n && pendCount + (chunk << f) <= pend.getNumSamples())
        {
            const int k = juce::jlimit (1, chunk, ((n - pendCount) + (1 << f) - 1) >> f);
            renderStage (k);
            juce::dsp::AudioBlock<float> block (stage.getArrayOfWritePointers(), 4, (size_t) k);
            auto up = oversampler->processSamplesUp (block);
            for (int ch = 0; ch < 4; ++ch) pend.copyFrom (ch, pendCount, up.getChannelPointer ((size_t) ch), (int) up.getNumSamples());
            pendCount += (int) up.getNumSamples();
        }
        const int k = juce::jmin (n, pendCount);
        emit (pend, 0, 0, k);
        if (k < n) for (int ch = 0; ch < numOut; ++ch) if (out[ch] != nullptr) juce::FloatVectorOperations::clear (out[ch] + k, n - k);
        const int left = pendCount - k;
        for (int ch = 0; ch < 4 && left > 0; ++ch)
            std::memmove (pend.getWritePointer (ch), pend.getReadPointer (ch, k), sizeof (float) * (size_t) left);
        pendCount = left;
    }
    cpu.store ((float) load.getLoadAsProportion());
}

std::pair<float, float> Engine::xfGains() const
{
    const float x = crossfader.load();
    const auto curve = xfCurve.load();
    auto g = [curve] (float d)   // d: 0 = fully on this side, 1 = fully on the other side
    {
        if (curve == 0) return d < 0.97f ? 1.0f : 0.0f;                         // sharp (scratch)
        if (curve == 2) return 1.0f - d;                                        // slow (linear)
        return juce::jmin (1.0f, std::cos (d * juce::MathConstants<float>::halfPi) * 1.4142f);   // smooth
    };
    return { g (x), g (1.0f - x) };
}

float Engine::fusionGain (int stem, float d)
{
    auto smooth = [] (float a, float b, float x) { const float t = juce::jlimit (0.0f, 1.0f, (x - a) / (b - a)); return t * t * (3.0f - 2.0f * t); };
    switch (stem)
    {
        case 0:  return 1.0f - smooth (0.08f, 0.50f, d);   // vocals leave first, gone by the centre (no vocal clash)
        case 2:  return 1.0f - smooth (0.40f, 0.62f, d);   // drums + bass swap around the centre
        default: return 1.0f - smooth (0.25f, 0.92f, d);   // instrumental blends across the whole throw
    }
}

SyncRef Engine::makeSyncRef()
{
    int m = -1;
    for (int i = 0; i < 4; ++i)
        if (decks[(size_t) i]->syncMaster.load() && decks[(size_t) i]->effBpm.load() > 0) { m = i; break; }
    if (m < 0)
    {
        for (int i = 0; i < 4 && m < 0; ++i)
            if (decks[(size_t) i]->playing.load() && ! decks[(size_t) i]->sync.load() && decks[(size_t) i]->effBpm.load() > 0) m = i;
        for (int i = 0; i < 4 && m < 0; ++i)
            if (decks[(size_t) i]->playing.load() && decks[(size_t) i]->effBpm.load() > 0) m = i;
    }
    syncMasterDeck.store (m);
    SyncRef r;
    if (m >= 0)
    {
        r.valid = true;
        r.bpm = decks[(size_t) m]->effBpm.load();
        r.phase = decks[(size_t) m]->phase.load();
        const double b = decks[(size_t) m]->beatPos.load();
        r.phraseBeat = b - std::floor (b / 32.0) * 32.0;
    }
    r.phraseSync = phraseSync.load();

    // Ableton Link: our master deck leads the session, or the session is the reference when nothing here is playing
    linkLeading.store (false);
    if (link.isEnabled())
    {
        const double lat = realDeviceRunning.load() ? outLatency.load() : 0.0;
        const bool sessionLeads = linkRole.load() == 1 || ! r.valid;
        if (sessionLeads && link.peers() > 0)
        {
            const auto s = link.sessionAt (lat);
            if (s.valid && s.bpm > 0)
            {
                r.valid = true;
                r.bpm = s.bpm;
                linkBpm.store (s.bpm);
                r.phase = s.beat - std::floor (s.beat);
                r.phraseBeat = s.beat - std::floor (s.beat / 32.0) * 32.0;
                linkLeading.store (true);
                syncMasterDeck.store (-1);
            }
        }
        else if (r.valid && m >= 0)
            link.lead (r.bpm, decks[(size_t) m]->beatPos.load(), lat);
    }
    {
    }
    return r;
}

void Engine::setSyncMaster (int deck)
{
    for (int i = 0; i < 4; ++i) decks[(size_t) i]->syncMaster.store (i == deck);
}

int Engine::keySyncShift (int mine, int target)
{
    // Camelot-compatible: same key, +/-1 on the wheel (same letter), or the relative major / minor (same number).
    // Take the smallest shift that gets there - exact matches can need 6 semitones, which sounds bad.
    auto cam = [] (int k) { const auto c = analysis::camelot (k); return std::pair<int, juce::juce_wchar> (c.getIntValue(), c.getLastCharacter()); };
    auto compatible = [&] (int a, int b)
    {
        const auto [na, la] = cam (a); const auto [nb, lb] = cam (b);
        if (na == nb) return true;
        const int d = ((na - nb) % 12 + 12) % 12;
        return la == lb && (d == 1 || d == 11);
    };
    for (int step = 0; step <= 3; ++step)
    {
        if (compatible (analysis::shiftKey (mine, step), target) && (step == 0 || ! compatible (analysis::shiftKey (mine, -step), target) || analysis::shiftKey (mine, step) == target)) return step;
        if (step > 0 && compatible (analysis::shiftKey (mine, -step), target)) return -step;
    }
    return 0;   // nothing close: leave the key alone rather than bend it far
}

void Engine::keySync (int d)
{
    int m = syncMasterDeck.load();
    if (m == d || m < 0)
        for (int i = 0; i < 4; ++i) if (i != d && decks[(size_t) i]->track() != nullptr && decks[(size_t) i]->playing.load()) { m = i; break; }
    if (m < 0 || m == d) return;
    const int target = decks[(size_t) m]->effectiveKey();
    auto& me = *decks[(size_t) d];
    me.keyShift.store (0);
    const int mine = me.effectiveKey();
    if (target < 0 || mine < 0) return;
    me.keyShift.store (keySyncShift (mine, target));
}

void Engine::toggleSync (int d)
{
    auto& deck = *decks[(size_t) d];
    const bool on = ! deck.sync.load();
    deck.sync.store (on);
}

void Engine::processChunk (int n)
{
    masterBuf.clear(); cueBuf.clear(); samplerBuf.clear(); loopSrc.clear();
    const int loopSource = looper.source.load();
    auto* mL = masterBuf.getWritePointer (0); auto* mR = masterBuf.getWritePointer (1);
    auto* cL = cueBuf.getWritePointer (0);    auto* cR = cueBuf.getWritePointer (1);

    const auto ref = makeSyncRef();
    {
        const int sm = syncMasterDeck.load();
        const double beatNow = sm >= 0 ? decks[(size_t) sm]->beatPos.load() : ref.phraseBeat;
        vst.setTransport (ref.valid ? ref.bpm : 120.0, beatNow, ref.valid);
    }
    const auto [gA, gB] = xfGains();
    const int bfCh = beatChannel.load();
    const auto bfType = (fx::BeatType) beatType.load();
    const double bfBeats = fx::beatFraction (beatFrac.load());
    const float bfLevel = beatLevel.load();
    const bool bfOn = beatOn.load();
    const double refBpm = ref.valid ? ref.bpm : 120.0;
    const auto colType = (fx::ColorType) colorType.load();

    for (int d = 0; d < 4; ++d)
    {
        auto& deck = *decks[(size_t) d];
        auto& ch = channels[(size_t) d];
        auto* L = deckBuf[d].getWritePointer (0);
        auto* R = deckBuf[d].getWritePointer (1);

        // Crossfader Fusion (decks with stems, assigned to A or B)
        const int xa = ch.xf.load();
        const bool fused = xfFusion.load() && xa != 1 && deck.stemsReady.load();
        {
            const float x = crossfader.load();
            const float away = xa == 0 ? x : 1.0f - x;
            for (int k = 0; k < 3; ++k) deck.stemMul[(size_t) k].store (fused ? fusionGain (k, away) : 1.0f);
        }
        // Neural Mix FX: BEAT FX on one stem of this deck
        const bool stemFx = bfCh == d && beatStem.load() >= 0 && deck.stemsReady.load();
        deck.fxStem.store (stemFx ? beatStem.load() : -1);
        if (stemFx)
        {
            deck.fxStemType.store ((int) bfType); deck.fxStemBeats.store (bfBeats);
            deck.fxStemLevel.store (bfLevel); deck.fxStemOn.store (bfOn);
        }
        deck.render (L, R, n, ref);
        if (autoGain.load())
        {
            const float ag = deck.trackGain.load();
            if (ag != 1.0f) { juce::FloatVectorOperations::multiply (L, ag, n); juce::FloatVectorOperations::multiply (R, ag, n); }
        }
        if (! ch.usbSource.load()) { juce::FloatVectorOperations::clear (L, n); juce::FloatVectorOperations::clear (R, n); }

        // trim: 0..1 -> -24..+12 dB, 0.5 = 0 dB
        const float t = ch.trim.load();
        const float trimDb = t < 0.5f ? (t - 0.5f) * 48.0f : (t - 0.5f) * 24.0f;
        const float trimG = juce::Decibels::decibelsToGain (trimDb);
        juce::FloatVectorOperations::multiply (L, trimG, n);
        juce::FloatVectorOperations::multiply (R, trimG, n);
        ch.eq.process (L, R, n, ch.low.load(), ch.mid.load(), ch.hi.load());
        const double deckBpm = deck.effBpm.load() > 0 ? deck.effBpm.load() : refBpm;
        ch.colorFx.process (L, R, n, colType, ch.color.load(), deckBpm);

        // PFL (pre-fader)
        if (ch.cue.load())
        {
            juce::FloatVectorOperations::add (cL, L, n);
            juce::FloatVectorOperations::add (cR, R, n);
        }

        // fader (slightly log taper) + crossfader
        const float f = ch.fader.load();
        float g = f * f * (3.0f - 2.0f * f);
        if (! fused) { if (xa == 0) g *= gA; else if (xa == 2) g *= gB; }
        juce::FloatVectorOperations::multiply (L, g, n);
        juce::FloatVectorOperations::multiply (R, g, n);

        if (bfCh == d) beatFx.process (L, R, n, bfType, bfBeats, bfLevel, bfOn && ! stemFx, deckBpm);
        vst.process (d, L, R, n);

        float pk = 0;
        for (int i = 0; i < n; ++i) pk = juce::jmax (pk, std::abs (L[i]), std::abs (R[i]));
        ch.peak.store (juce::jmax (pk, ch.peak.load() * 0.92f));
        deck.peak.store (ch.peak.load());

        if (loopSource == d + 1) { loopSrc.copyFrom (0, 0, L, n); loopSrc.copyFrom (1, 0, R, n); }
        juce::FloatVectorOperations::add (mL, L, n);
        juce::FloatVectorOperations::add (mR, R, n);
    }

    // sampler
    {
        auto* sL = samplerBuf.getWritePointer (0); auto* sR = samplerBuf.getWritePointer (1);
        const float vol = samplerVol.load();
        for (auto& s : sampler)
        {
            {
                const juce::SpinLock::ScopedTryLockType sl (s.lock);
                if (sl.isLocked() && s.hasPending && s.retired == nullptr)
                {
                    s.retired = std::move (s.current);
                    s.current = std::move (s.pending);
                    s.hasPending = false;
                    s.pos = 0;
                    s.playing.store (false);
                }
            }
            if (s.stop.exchange (0) != 0) s.playing.store (false);
            if (s.trigger.exchange (0) != 0 && s.current != nullptr) { s.pos = 0; s.playing.store (true); }
            if (! s.playing.load() || s.current == nullptr) continue;
            const auto& a = s.current->audio;
            const double step = s.current->sampleRate / sampleRate;
            const auto* aL = a.getReadPointer (0); const auto* aR = a.getReadPointer (a.getNumChannels() > 1 ? 1 : 0);
            const int len = a.getNumSamples();
            for (int i = 0; i < n; ++i)
            {
                const int idx = (int) s.pos;
                if (idx >= len - 1) { s.playing.store (false); break; }
                const float fr = (float) (s.pos - idx);
                sL[i] += (aL[idx] + fr * (aL[idx + 1] - aL[idx])) * vol;
                sR[i] += (aR[idx] + fr * (aR[idx + 1] - aR[idx])) * vol;
                s.pos += step;
            }
        }
        if (bfCh == 6) beatFx.process (sL, sR, n, bfType, bfBeats, bfLevel, bfOn, refBpm);
        if (samplerCue.load()) { juce::FloatVectorOperations::add (cL, sL, n); juce::FloatVectorOperations::add (cR, sR, n); }
        juce::FloatVectorOperations::add (mL, sL, n);
        juce::FloatVectorOperations::add (mR, sR, n);
    }

    // LOOPER: records the chosen source, plays back into the master bus (so master FX + limiter apply)
    if (loopSource == 0) { loopSrc.copyFrom (0, 0, mL, n); loopSrc.copyFrom (1, 0, mR, n); }
    looper.process (loopSrc.getReadPointer (0), loopSrc.getReadPointer (1), mL, mR, n, ref.valid ? ref.bpm : 0.0, ref.phraseBeat);

    // MIC 1 + 2 -> master (TALKOVER ducks everything else by ~18 dB while the mic is in use)
    const int mm = micMode.load();
    bool micFxDone = false;
    if (mm != 0 && micAvail > 0)
    {
        const int size = micRing.getNumSamples();
        const int k = juce::jmin (n, micAvail);
        auto* a = micBuf.getWritePointer (0); auto* b = micBuf.getWritePointer (1);
        juce::FloatVectorOperations::clear (a, n);
        const float g1 = std::pow (mic1.load(), 2.0f) * 2.8f, g2 = std::pow (mic2.load(), 2.0f) * 2.8f;   // up to +9 dB
        for (int i = 0; i < k; ++i)
        {
            a[i] = micRing.getSample (0, micRead) * g1 + micRing.getSample (1, micRead) * g2;
            micRead = (micRead + 1) % size;
        }
        micAvail -= k;
        const float lo = micLow.load(), hi = micHi.load();
        if (lo != micLowSet) { micLowF.coefficients = juce::dsp::IIR::Coefficients<float>::makeLowShelf (sampleRate, 100.0, 0.7f, juce::Decibels::decibelsToGain ((lo - 0.5f) * 24.0f)); micLowSet = lo; }
        if (hi != micHiSet)  { micHiF.coefficients  = juce::dsp::IIR::Coefficients<float>::makeHighShelf (sampleRate, 10000.0, 0.7f, juce::Decibels::decibelsToGain ((hi - 0.5f) * 24.0f)); micHiSet = hi; }
        float pk = 0;
        for (int i = 0; i < n; ++i) { a[i] = micHiF.processSample (micLowF.processSample (a[i])); pk = juce::jmax (pk, std::abs (a[i])); }
        juce::FloatVectorOperations::copy (b, a, n);
        micPeak.store (juce::jmax (pk, micPeak.load() * 0.92f));
        if (bfCh == 5) { beatFx.process (a, b, n, bfType, bfBeats, bfLevel, bfOn, refBpm); micFxDone = true; }
        for (int i = 0; i < n; ++i)
        {
            const float target = (mm == 2 && micPeak.load() > 0.03f) ? 0.125f : 1.0f;
            micDuck += (target - micDuck) * (target < micDuck ? 0.002f : 0.0002f);
            mL[i] = mL[i] * micDuck + a[i];
            mR[i] = mR[i] * micDuck + b[i];
        }
    }
    else { micPeak.store (micPeak.load() * 0.9f); micDuck = 1.0f; }

    // master: BEAT FX on MASTER is done by the DDJ-1000 hardware when it is connected
    if (bfCh == 4 && ! hardwareMasterFx.load())
        beatFx.process (mL, mR, n, bfType, bfBeats, bfLevel, bfOn, refBpm);
    else if ((bfCh == 5 && ! micFxDone) || (bfCh == 4 && hardwareMasterFx.load()))
        beatFx.process (mL, mR, n, bfType, bfBeats, bfLevel, false, refBpm);   // keep tails ringing out

    vst.process (VstRack::master, mL, mR, n);

    const float mv = masterVol.load();
    juce::FloatVectorOperations::multiply (mL, mv, n);
    juce::FloatVectorOperations::multiply (mR, mv, n);
    {
        limiter.process (mL, mR, n);
    }
    float pl = 0, pr = 0;
    for (int i = 0; i < n; ++i) { pl = juce::jmax (pl, std::abs (mL[i])); pr = juce::jmax (pr, std::abs (mR[i])); }
    masterPeakL.store (juce::jmax (pl, masterPeakL.load() * 0.92f));
    masterPeakR.store (juce::jmax (pr, masterPeakR.load() * 0.92f));

    // headphones: CUE <-> MASTER
    if (masterCue.load() && ! (hardwareHeadphones.load() && routing.load() == 0)) { juce::FloatVectorOperations::add (cL, mL, n); juce::FloatVectorOperations::add (cR, mR, n); }
    const bool hwPhones = hardwareHeadphones.load() && routing.load() == 0;
    const float hm = hwPhones ? 0.0f : headMix.load(), hv = hwPhones ? 1.0f : headVol.load();
    const float gc = std::cos (hm * juce::MathConstants<float>::halfPi) * hv, gm = std::sin (hm * juce::MathConstants<float>::halfPi) * hv;
    for (int i = 0; i < n; ++i)
    {
        cL[i] = cL[i] * gc + mL[i] * gm;
        cR[i] = cR[i] * gc + mR[i] * gm;
    }
    cueLimiter.process (cL, cR, n);
}

bool Engine::loadSample (int slot, const juce::File& f)
{
    if (slot < 0 || slot >= 16) return false;
    std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (f));
    if (r == nullptr || r->lengthInSamples <= 0 || r->lengthInSamples > (juce::int64) r->sampleRate * 120) return false;
    auto s = std::make_shared<SamplerSlot::Sample>();
    s->audio.setSize (2, (int) r->lengthInSamples);
    r->read (&s->audio, 0, (int) r->lengthInSamples, 0, true, true);
    if (r->numChannels == 1) s->audio.copyFrom (1, 0, s->audio, 0, 0, s->audio.getNumSamples());
    s->sampleRate = r->sampleRate;
    s->name = f.getFileNameWithoutExtension();
    auto& slotRef = sampler[(size_t) slot];
    for (int k = 0; k < 100; ++k)
    {
        {
            const juce::SpinLock::ScopedLockType sl (slotRef.lock);
            if (! slotRef.hasPending) { slotRef.pending = s; slotRef.hasPending = true; slotRef.ui = s; return true; }
        }
        juce::Thread::sleep (5);
    }
    return false;
}

void Engine::releaseRetired()
{
    for (auto& d : decks) d->releaseRetired();
    for (auto& s : sampler)
    {
        std::shared_ptr<SamplerSlot::Sample> dead;
        const juce::SpinLock::ScopedLockType sl (s.lock);
        dead = std::move (s.retired);
    }
}

bool Engine::startRecording (const juce::File& f)
{
    stopRecording();
    f.getParentDirectory().createDirectory();
    auto stream = f.createOutputStream();
    if (stream == nullptr) return false;
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> os (stream.release());
    auto* w = wav.createWriterFor (os.get(), sampleRate, 2, 24, {}, 0);
    if (w == nullptr) return false;
    os.release();
    {
        const juce::ScopedLock sl (writerLock);
        writer = std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (w, writerThread, 1 << 17);
    }
    recordingFile = f;
    recordedFrames.store (0);
    recording.store (true);
    return true;
}

void Engine::stopRecording()
{
    recording.store (false);
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> old;
    {
        const juce::ScopedLock sl (writerLock);
        old = std::move (writer);
    }
}

juce::String Engine::enableMicInput()
{
    auto setup = deviceManager.getAudioDeviceSetup();
    auto* dev = deviceManager.getCurrentAudioDevice();
    if (dev != nullptr && dev->getActiveInputChannels().countNumberOfSetBits() > 0) return {};
    const auto before = setup;
    if (setup.inputDeviceName.isEmpty())
        if (auto* type = deviceManager.getCurrentDeviceTypeObject())
        {
            type->scanForDevices();
            const auto names = type->getDeviceNames (true);
            if (names.isEmpty()) return "No microphone input found on this audio device.";
            // ASIO / same-device types: the input is the output device itself
            setup.inputDeviceName = names.contains (setup.outputDeviceName) ? setup.outputDeviceName
                                                                           : names[juce::jmax (0, type->getDefaultDeviceIndex (true))];
        }
    setup.useDefaultInputChannels = false;
    setup.inputChannels.clear();
    setup.inputChannels.setRange (0, 2, true);
    auto err = deviceManager.setAudioDeviceSetup (setup, true);
    if (err.isNotEmpty()) { deviceManager.setAudioDeviceSetup (before, true); return "Couldn't open the mic input: " + err; }
    return {};
}

bool Engine::retryPreferred()
{
    if (preferredSetup == nullptr || fallbackDevice.isEmpty()) return false;
    auto* cur = deviceManager.getCurrentAudioDevice();
    if (cur == nullptr || cur->getName() != fallbackDevice) { fallbackDevice = {}; return false; }   // the user picked something else
    const auto backupType = deviceManager.getCurrentAudioDeviceType();
    const auto backup = deviceManager.getAudioDeviceSetup();
    const auto err = deviceManager.initialise (0, 4, preferredSetup.get(), false);
    if (err.isEmpty() && deviceManager.getCurrentAudioDevice() != nullptr && deviceManager.getCurrentAudioDevice()->getName() != fallbackDevice)
    {
        fallbackDevice = {}; fallbackNote = {};
        return true;
    }
    deviceManager.setCurrentAudioDeviceType (backupType, true);
    deviceManager.setAudioDeviceSetup (backup, true);
    return false;
}

juce::StringArray Engine::cueDeviceNames()
{
    juce::StringArray names;
    if (auto* t = cueDeviceType())
    {
        t->scanForDevices();
        names = t->getDeviceNames (false);
    }
    return names;
}

juce::AudioIODeviceType* Engine::cueDeviceType()
{
    // a second device has to be a shared-mode type (ASIO drivers are one per program)
    for (const char* want : { "Windows Audio", "CoreAudio", "ALSA", "DirectSound" })
        for (auto* t : deviceManager.getAvailableDeviceTypes())
            if (t->getTypeName() == want) return t;
    return nullptr;
}

juce::String Engine::setCueDevice (const juce::String& name)
{
    cueOut.close();
    if (name.isEmpty()) return {};
    auto* t = cueDeviceType();
    if (t == nullptr) return "No second audio device type available";
    if (auto* main = deviceManager.getCurrentAudioDevice())
        if (main->getName() == name && main->getTypeName() == t->getTypeName()) return "That's already the master device - pick a different one";
    routing.store (0);
    return cueOut.open (*t, name, sampleRate > 0 ? sampleRate : 48000.0);
}

juce::String Engine::followSystemDefault()
{
    if (! followDefault.load()) return {};
    auto* type = deviceManager.getCurrentDeviceTypeObject();
    if (type == nullptr || type->getTypeName().containsIgnoreCase ("ASIO")) return {};
    type->scanForDevices();
    const auto names = type->getDeviceNames (false);
    const int def = type->getDefaultDeviceIndex (false);
    if (! juce::isPositiveAndBelow (def, names.size())) return {};
    const auto want = names[def];
    auto setup = deviceManager.getAudioDeviceSetup();
    if (setup.outputDeviceName == want) return {};
    if (cueOut.isOpen() && cueOut.deviceName() == want) return {};   // that one is the headphones device
    setup.outputDeviceName = want;
    setup.useDefaultOutputChannels = true;
    if (deviceManager.setAudioDeviceSetup (setup, true).isNotEmpty()) return {};
    return want;
}
