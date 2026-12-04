#include "Stems.h"
#include "StemClient.h"

StemManager::StemManager (juce::AudioFormatManager& f) : juce::Thread ("Vega DJ stems"), formats (f)
{
    startThread (juce::Thread::Priority::low);
}

StemManager::~StemManager()
{
    cancelCurrent.store (true);
    signalThreadShouldExit();
    notify();
    stopThread (15000);
}

juce::File StemManager::cacheRoot() const
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("Vega Productions").getChildFile ("DJ").getChildFile ("Stems");
}

juce::File StemManager::folderFor (const juce::File& f) const
{
    const auto id = f.getFullPathName() + "|" + juce::String (f.getSize()) + "|" + juce::String (f.getLastModificationTime().toMilliseconds());
    return cacheRoot().getChildFile (juce::String::toHexString (id.hashCode64()) + juce::String::toHexString ((juce::int64) id.length()));
}

bool StemManager::isReady (const juce::File& f) const
{
    const auto d = folderFor (f);
    return d.getChildFile ("vocals.ogg").existsAsFile() && d.getChildFile ("drums.ogg").existsAsFile() && d.getChildFile ("ok").existsAsFile();
}

StemManager::Status StemManager::status (const juce::File& f) const
{
    if (isReady (f)) return { State::ready, 1.0f, "Stems ready" };
    const juce::ScopedLock sl (lock);
    if (auto it = statuses.find (f.getFullPathName()); it != statuses.end()) return it->second;
    return {};
}

void StemManager::setStatus (const juce::File& f, Status s)
{
    const juce::ScopedLock sl (lock);
    statuses[f.getFullPathName()] = s;
}

void StemManager::request (const juce::File& f, bool urgent)
{
    if (isReady (f)) return;
    {
        const juce::ScopedLock sl (lock);
        if (current == f) return;
        auto it = std::find (queue.begin(), queue.end(), f);
        if (it != queue.end())
        {
            if (! urgent) return;
            queue.erase (it);
        }
        if (urgent) queue.push_front (f); else queue.push_back (f);
        statuses[f.getFullPathName()] = { State::queued, 0.0f, "Waiting to prepare stems" };
    }
    notify();
    sendChangeMessage();
}

void StemManager::cancel (const juce::File& f)
{
    const juce::ScopedLock sl (lock);
    queue.erase (std::remove (queue.begin(), queue.end(), f), queue.end());
    if (current == f) cancelCurrent.store (true);
    statuses.erase (f.getFullPathName());
}

void StemManager::run()
{
    while (! threadShouldExit())
    {
        juce::File job;
        {
            const juce::ScopedLock sl (lock);
            if (! queue.empty()) { job = queue.front(); queue.pop_front(); current = job; }
        }
        if (job == juce::File()) { wait (500); continue; }
        cancelCurrent.store (false);

        if (! hasModel())
        {
            setStatus (job, { State::failed, 0.0f, "Stem model not downloaded" });
        }
        else
        {
            setStatus (job, { State::separating, 0.0f, "Preparing stems..." });
            sendChangeMessage();
            auto tmp = cacheRoot().getChildFile ("tmp-" + juce::String (juce::Random::getSystemRandom().nextInt64()));
            auto res = StemClient::separate (model, job, tmp, [this, job] (float p, const juce::String& msg)
            {
                if (p >= 0) setStatus (job, { State::separating, juce::jlimit (0.0f, 1.0f, p), msg });
                return ! threadShouldExit() && ! cancelCurrent.load();
            });
            if (res.ok)
            {
                // keep vocals + drums (stemNames order: Drums, Bass, Other, Vocals) as Ogg Vorbis
                const auto names = StemSeparator::stemNames (model);
                const auto out = folderFor (job);
                out.createDirectory();
                bool ok = true;
                juce::OggVorbisAudioFormat ogg;
                for (auto [idx, name] : { std::pair<int, const char*> { names.indexOf ("Vocals"), "vocals.ogg" }, { names.indexOf ("Drums"), "drums.ogg" } })
                {
                    if (idx < 0 || idx >= res.stems.size()) { ok = false; break; }
                    std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (res.stems[idx]));
                    if (r == nullptr) { ok = false; break; }
                    juce::AudioBuffer<float> buf (2, (int) r->lengthInSamples);
                    r->read (&buf, 0, (int) r->lengthInSamples, 0, true, true);
                    auto dst = out.getChildFile (name);
                    dst.deleteFile();
                    std::unique_ptr<juce::OutputStream> os (dst.createOutputStream().release());
                    std::unique_ptr<juce::AudioFormatWriter> w (os != nullptr ? ogg.createWriterFor (os.get(), r->sampleRate, 2, 16, {}, 8) : nullptr);
                    if (w == nullptr) { ok = false; break; }
                    os.release();
                    w->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples());
                }
                if (ok) out.getChildFile ("ok").replaceWithText (job.getFullPathName());
                setStatus (job, ok ? Status { State::ready, 1.0f, "Stems ready" } : Status { State::failed, 0.0f, "Couldn't save the stems" });
            }
            else if (! cancelCurrent.load() && ! threadShouldExit())
                setStatus (job, { State::failed, 0.0f, res.error.isEmpty() ? juce::String ("Stem separation failed") : res.error });
            tmp.deleteRecursively();
        }
        {
            const juce::ScopedLock sl (lock);
            current = juce::File();
        }
        sendChangeMessage();
    }
}

std::unique_ptr<StemAudio> StemManager::load (const juce::File& f, double sampleRate, juce::int64 frames) const
{
    if (! isReady (f) || frames <= 0) return {};
    const auto d = folderFor (f);
    auto st = std::make_unique<StemAudio>();
    st->frames = frames;
    for (auto [name, dest] : { std::pair<const char*, std::vector<int16_t>*> { "vocals.ogg", &st->vocals }, { "drums.ogg", &st->drums } })
    {
        std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (d.getChildFile (name)));
        if (r == nullptr) return {};
        juce::AudioBuffer<float> src (2, (int) r->lengthInSamples);
        r->read (&src, 0, (int) r->lengthInSamples, 0, true, true);
        const double ratio = r->sampleRate / sampleRate;
        dest->assign ((size_t) frames * 2, 0);
        for (int c = 0; c < 2; ++c)
        {
            std::vector<float> outCh ((size_t) frames, 0.0f);
            if (std::abs (ratio - 1.0) < 1.0e-9)
                std::copy (src.getReadPointer (c), src.getReadPointer (c) + juce::jmin ((juce::int64) src.getNumSamples(), frames), outCh.begin());
            else
            {
                juce::WindowedSincInterpolator interp;
                const int avail = src.getNumSamples();
                const int outN = (int) juce::jmin (frames, (juce::int64) std::floor ((avail - 4) / ratio));
                if (outN > 0) interp.process (ratio, src.getReadPointer (c), outCh.data(), outN, avail, 0);
            }
            for (juce::int64 i = 0; i < frames; ++i)
                (*dest)[(size_t) (2 * i + c)] = (int16_t) juce::jlimit (-32767, 32767, (int) std::lround (outCh[(size_t) i] * 32767.0f));
        }
    }
    return st;
}

juce::int64 StemManager::cacheBytes() const
{
    juce::int64 total = 0;
    for (const auto& e : juce::RangedDirectoryIterator (cacheRoot(), true, "*", juce::File::findFiles))
        total += e.getFileSize();
    return total;
}

void StemManager::clearCache()
{
    {
        const juce::ScopedLock sl (lock);
        queue.clear();
        statuses.clear();
    }
    for (const auto& e : juce::RangedDirectoryIterator (cacheRoot(), false, "*", juce::File::findDirectories))
        if (e.getFile() != folderFor (current)) e.getFile().deleteRecursively();
    sendChangeMessage();
}
