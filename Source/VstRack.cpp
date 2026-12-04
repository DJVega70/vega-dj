#include "VstRack.h"

VstRack::VstRack()
{
   #if JUCE_PLUGINHOST_VST3
    formats.addFormat (new juce::VST3PluginFormat());
   #endif
}

VstRack::~VstRack()
{
    for (auto& u : units) { u.ui = nullptr; u.current.reset(); u.pending.reset(); u.retired.reset(); }
}

void VstRack::scan (const juce::StringArray& extra, const juce::File& scanner, std::function<bool (float, const juce::String&)> progress,
                    std::function<void()> save, bool retrySkipped)
{
    if (retrySkipped) known.clearBlacklistedFiles();
    for (auto* f : formats.getFormats())
    {
        auto where = f->getDefaultLocationsToSearch();
        for (auto& e : extra) if (juce::File::isAbsolutePath (e) && juce::File (e).isDirectory()) where.add (juce::File (e));
        const auto files = f->searchPathsForPlugins (where, true, true);
        for (int i = 0; i < files.size(); ++i)
        {
            const auto& file = files[i];
            if (progress && ! progress ((float) i / (float) juce::jmax (1, files.size()), file)) return;
            if (known.getBlacklistedFiles().contains (file) || known.isListingUpToDate (file, *f)) continue;

            const auto out = juce::File::createTempFile (".xml");
            juce::ChildProcess p;
            bool ok = false;
            // plain arguments: ChildProcess quotes the ones with spaces itself (pre-quoting broke every path on Windows)
            if (p.start (juce::StringArray { scanner.getFullPathName(), scanArg, file, out.getFullPathName() }, 0))
            {
                // give a slow plug-in 60 s; keep the Cancel button responsive
                for (int t = 0; t < 600 && p.isRunning(); ++t)
                {
                    p.waitForProcessToFinish (100);
                    if (progress && ! progress ((float) i / (float) juce::jmax (1, files.size()), file)) { p.kill(); out.deleteFile(); return; }
                }
                if (p.isRunning()) p.kill();
                if (auto xml = juce::parseXML (out))
                    for (auto* e : xml->getChildIterator())
                    {
                        juce::PluginDescription d;
                        if (d.loadFromXml (*e)) { known.addType (d); ok = true; }
                    }
            }
            out.deleteFile();
            if (! ok) known.addToBlacklist (file);   // crashed, hung, or isn't an effect we can use: skip it from now on
            if (save) save();
        }
    }
}

bool VstRack::scanOneFile (const juce::String& fileArg, const juce::File& outArg)
{
    // tolerate stray quotes / escapes around the paths
    auto tidy = [] (juce::String s) { return s.replace ("\\\"", "\"").trim().unquoted().trimCharactersAtStart ("\"").trimCharactersAtEnd ("\""); };
    const auto file = tidy (fileArg);
    const juce::File out (tidy (outArg.getFullPathName()));
    VstRack r;
    juce::OwnedArray<juce::PluginDescription> found;
    for (auto* f : r.formats.getFormats())
        if (f->fileMightContainThisPluginType (file)) f->findAllTypesForFile (found, file);
    juce::XmlElement x ("PLUGINS");
    for (auto* d : found) x.addChildElement (d->createXml().release());
    return ! found.isEmpty() && x.writeTo (out);
}

void VstRack::prepareInstance (juce::AudioPluginInstance& p, juce::AudioBuffer<float>& scratch) const
{
    // ask for plain stereo in / out; keep the plugin's own layout if it refuses
    juce::AudioProcessor::BusesLayout stereo;
    stereo.inputBuses.add (juce::AudioChannelSet::stereo());
    stereo.outputBuses.add (juce::AudioChannelSet::stereo());
    if (p.getBusCount (true) >= 1 && p.getBusCount (false) >= 1)
    {
        auto l = p.getBusesLayout();
        l.inputBuses.getReference (0) = juce::AudioChannelSet::stereo();
        l.outputBuses.getReference (0) = juce::AudioChannelSet::stereo();
        if (! p.setBusesLayout (l)) p.setBusesLayout (stereo);
    }
    p.setPlayConfigDetails (p.getTotalNumInputChannels(), p.getTotalNumOutputChannels(), sr, block);
    p.setPlayHead (const_cast<VstRack*> (this));
    p.prepareToPlay (sr, block);
    scratch.setSize (juce::jmax (2, p.getTotalNumInputChannels(), p.getTotalNumOutputChannels()), block);
}

void VstRack::load (int unit, const juce::PluginDescription& desc, std::function<void (const juce::String&)> done)
{
    if (unit < 0 || unit >= numUnits) return;
    formats.createPluginInstanceAsync (desc, sr, block, [this, unit, done] (std::unique_ptr<juce::AudioPluginInstance> inst, const juce::String& err)
    {
        if (inst == nullptr) { if (done) done (err.isNotEmpty() ? err : juce::String ("Couldn't load the plug-in")); return; }
        install (unit, std::move (inst));
        if (done) done ({});
    });
}

void VstRack::install (int unit, std::unique_ptr<juce::AudioPluginInstance> inst)
{
    if (unit < 0 || unit >= numUnits || inst == nullptr) return;
    auto& u = units[(size_t) unit];
    if (onUnitChanging) onUnitChanging (unit);
    juce::AudioBuffer<float> scratch;
    prepareInstance (*inst, scratch);
    u.ui = inst.get();
    const juce::SpinLock::ScopedLockType sl (u.lock);
    u.pending = std::move (inst);
    u.pendingScratch = std::move (scratch);
    u.hasPending = true;
}

void VstRack::unload (int unit)
{
    if (unit < 0 || unit >= numUnits) return;
    auto& u = units[(size_t) unit];
    if (onUnitChanging) onUnitChanging (unit);
    u.ui = nullptr;
    u.on.store (false);
    const juce::SpinLock::ScopedLockType sl (u.lock);
    u.pending.reset();
    u.hasPending = true;
}

void VstRack::releaseRetired()
{
    for (auto& u : units)
    {
        std::unique_ptr<juce::AudioPluginInstance> old;
        {
            const juce::SpinLock::ScopedLockType sl (u.lock);
            old = std::move (u.retired);
        }
        if (old != nullptr) old->releaseResources();
    }
}

void VstRack::prepare (double rate, int maxBlock)
{
    sr = rate; block = maxBlock;
    for (auto& u : units)
    {
        const juce::SpinLock::ScopedLockType sl (u.lock);
        if (u.current != nullptr) { u.current->releaseResources(); prepareInstance (*u.current, u.scratch); }
        if (u.pending != nullptr) { u.pending->releaseResources(); prepareInstance (*u.pending, u.pendingScratch); }
    }
}

void VstRack::process (int target, float* L, float* R, int n)
{
    for (auto& u : units)
    {
        if (target == 0 || target == master)   // hand-over once per block (channel 0 / master are always processed)
        {
            const juce::SpinLock::ScopedTryLockType sl (u.lock);
            if (sl.isLocked() && u.hasPending && u.retired == nullptr)
            {
                u.retired = std::move (u.current);
                u.current = std::move (u.pending);
                std::swap (u.scratch, u.pendingScratch);
                u.hasPending = false;
            }
        }
        if (u.target.load() != target || u.current == nullptr) continue;
        const bool on = u.on.load();
        if (! on && ! u.wasOn) continue;
        u.wasOn = on;
        auto& p = *u.current;
        n = juce::jmin (n, u.scratch.getNumSamples());
        u.scratch.clear();
        u.scratch.copyFrom (0, 0, L, n);
        u.scratch.copyFrom (1, 0, R, n);
        juce::AudioBuffer<float> view (u.scratch.getArrayOfWritePointers(), u.scratch.getNumChannels(), n);
        midi.clear();
        if (on) p.processBlock (view, midi);
        else p.processBlockBypassed (view, midi);
        juce::FloatVectorOperations::copy (L, view.getReadPointer (0), n);
        juce::FloatVectorOperations::copy (R, view.getReadPointer (juce::jmin (1, view.getNumChannels() - 1)), n);
    }
}

juce::Optional<juce::AudioPlayHead::PositionInfo> VstRack::getPosition() const
{
    PositionInfo info;
    info.setBpm (tBpm);
    info.setTimeSignature (TimeSignature { 4, 4 });
    info.setPpqPosition (tBeat);
    info.setPpqPositionOfLastBarStart (std::floor (tBeat / 4.0) * 4.0);
    info.setIsPlaying (tPlaying);
    info.setTimeInSeconds (tBeat * 60.0 / juce::jmax (1.0, tBpm));
    return info;
}

std::unique_ptr<juce::XmlElement> VstRack::saveState() const
{
    auto x = std::make_unique<juce::XmlElement> ("VSTRACK");
    for (int i = 0; i < numUnits; ++i)
    {
        auto& u = units[(size_t) i];
        auto* e = x->createNewChildElement ("UNIT");
        e->setAttribute ("target", u.target.load());
        e->setAttribute ("on", u.on.load());
        if (u.ui != nullptr)
        {
            e->addChildElement (u.ui->getPluginDescription().createXml().release());
            juce::MemoryBlock state;
            u.ui->getStateInformation (state);
            e->setAttribute ("state", state.toBase64Encoding());
        }
    }
    return x;
}

void VstRack::restoreState (const juce::XmlElement& x)
{
    int i = 0;
    for (auto* e : x.getChildWithTagNameIterator ("UNIT"))
    {
        if (i >= numUnits) break;
        const int unit = i++;
        units[(size_t) unit].target.store (juce::jlimit (0, master, e->getIntAttribute ("target", master)));
        const bool on = e->getBoolAttribute ("on");
        if (auto* d = e->getChildByName ("PLUGIN"))
        {
            juce::PluginDescription desc;
            if (! desc.loadFromXml (*d)) continue;
            const juce::String state = e->getStringAttribute ("state");
            load (unit, desc, [this, unit, state, on] (const juce::String& err)
            {
                if (err.isNotEmpty()) return;
                if (auto* p = instance (unit))
                {
                    juce::MemoryBlock mb;
                    if (mb.fromBase64Encoding (state)) p->setStateInformation (mb.getData(), (int) mb.getSize());
                }
                units[(size_t) unit].on.store (on);
            });
        }
    }
}
