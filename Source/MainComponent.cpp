#include "MainComponent.h"

namespace
{
    /** Settings: audio device (pick the DDJ-1000 ASIO driver), output routing, jog resolution, crossfader curve. */
    struct SettingsComponent : juce::Component
    {
        SettingsComponent (Engine& e, juce::PropertiesFile& p)
            : engine (e), props (p), devices (e.deviceManager, 0, 0, 2, 8, false, false, false, false)
        {
            addAndMakeVisible (devices);
            routing.addItem ("Master on outputs 1/2, headphones on 3/4 (DDJ-1000)", 1);
            routing.addItem ("Split mono: headphones left, master right (2-output interface)", 2);
            routing.setSelectedId (engine.routing.load() + 1, juce::dontSendNotification);
            routing.onChange = [this] { engine.routing.store (routing.getSelectedId() - 1); props.setValue ("routing", engine.routing.load()); };
            jog.addItem ("512", 512); jog.addItem ("720", 720); jog.addItem ("1024", 1024); jog.addItem ("2048", 2048);
            jog.setSelectedId ((int) engine.decks[0]->jogTicksPerRev.load(), juce::dontSendNotification);
            jog.onChange = [this]
            {
                for (auto& d : engine.decks) d->jogTicksPerRev.store ((float) jog.getSelectedId());
                props.setValue ("jogTicks", jog.getSelectedId());
            };
            curve.addItem ("Sharp (scratch cut)", 1); curve.addItem ("Smooth (constant power)", 2); curve.addItem ("Slow (linear)", 3);
            curve.setSelectedId (engine.xfCurve.load() + 1, juce::dontSendNotification);
            curve.onChange = [this] { engine.xfCurve.store (curve.getSelectedId() - 1); props.setValue ("xfCurve", engine.xfCurve.load()); };
            for (auto* c : { &routing, &jog, &curve }) addAndMakeVisible (*c);
            setSize (640, 620);
        }
        void paint (juce::Graphics& g) override
        {
            g.fillAll (Theme::panel);
            g.setColour (Theme::textDim);
            g.setFont (Theme::ui (12.0f, true));
            g.drawText ("OUTPUT ROUTING", 20, getHeight() - 150, 200, 20, juce::Justification::centredLeft);
            g.drawText ("JOG RESOLUTION (ticks / turn)", 20, getHeight() - 100, 260, 20, juce::Justification::centredLeft);
            g.drawText ("CROSSFADER CURVE", 330, getHeight() - 100, 200, 20, juce::Justification::centredLeft);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (10);
            auto bottom = r.removeFromBottom (150);
            devices.setBounds (r);
            routing.setBounds (20, bottom.getY() + 22, getWidth() - 40, 26);
            jog.setBounds (20, bottom.getY() + 72, 280, 26);
            curve.setBounds (330, bottom.getY() + 72, getWidth() - 350, 26);
        }
        Engine& engine;
        juce::PropertiesFile& props;
        juce::AudioDeviceSelectorComponent devices;
        juce::ComboBox routing, jog, curve;
    };
}

MainComponent::MainComponent()
    : vblank (this, [this] { waves.repaint(); })
{
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);
    juce::PropertiesFile::Options o;
    o.applicationName = "Vega Productions DJ";
    o.filenameSuffix = ".settings";
    o.folderName = "Vega Productions";
    o.osxLibrarySubFolder = "Application Support";
    props.setStorageParameters (o);
    auto* p = props.getUserSettings();

    engine.routing.store (p->getIntValue ("routing", 0));
    engine.xfCurve.store (p->getIntValue ("xfCurve", 1));
    for (auto& d : engine.decks) d->jogTicksPerRev.store ((float) p->getIntValue ("jogTicks", 1024));
    auto saved = p->getXmlValue ("audioDevice");
    engine.start (saved.get());

    addAndMakeVisible (waves);
    for (int i = 0; i < 4; ++i)
    {
        deckViews[(size_t) i] = std::make_unique<DeckView> (engine, ctl, i);
        deckViews[(size_t) i]->onLoadFile = [this] (int d, const juce::File& f) { loadToDeck (d, f, false); };
        addChildComponent (*deckViews[(size_t) i]);
    }
    addAndMakeVisible (mixer);
    addAndMakeVisible (libraryView);
    libraryView.onLoad = [this] (int d, const juce::File& f) { loadToDeck (d, f, false); };
    libraryView.pickDeck = [this] { return pickFreeDeck(); };

    ctl.onBrowse = [this] (int delta) { libraryView.browse (delta); };
    ctl.onLoad = [this] (int d) { auto f = libraryView.selectedFile(); if (f.existsAsFile()) loadToDeck (d, f, true); };
    ctl.onLoadNext = [this] (int d)
    {
        if (auto t = engine.decks[(size_t) d]->track())
        {
            auto f = libraryView.fileAfter (t->file);
            if (f.existsAsFile()) loadToDeck (d, f, true);
        }
    };
    ctl.onBack = [this] { libraryView.back(); };
    ctl.onView = [this] { bigLibrary = ! bigLibrary; resized(); };

    twoDecks.isOn = [this] { return deckCount == 2; };
    twoDecks.onDown = [this] { setDeckCount (2); };
    fourDecks.isOn = [this] { return deckCount == 4; };
    fourDecks.onDown = [this] { setDeckCount (4); };
    rec.isOn = [this] { return engine.isRecording(); };
    rec.onDown = [this] { toggleRecording(); };
    settings.onDown = [this] { openSettings(); };
    libraryBig.isOn = [this] { return bigLibrary; };
    libraryBig.onDown = [this] { bigLibrary = ! bigLibrary; resized(); };
    for (auto* k : { &twoDecks, &fourDecks, &rec, &settings, &libraryBig }) { k->fontH = 10.0f; addAndMakeVisible (*k); }

    setDeckCount (p->getIntValue ("decks", 2));
    setWantsKeyboardFocus (true);
    setSize (1600, 940);
    startTimerHz (30);
}

MainComponent::~MainComponent()
{
    stopTimer();
    pool.removeAllJobs (true, 10000);
    for (int d = 0; d < 4; ++d) saveCues (d);
    library.save();
    if (auto xml = engine.deviceManager.createStateXml())
        props.getUserSettings()->setValue ("audioDevice", xml.get());
    props.getUserSettings()->setValue ("decks", deckCount);
    props.saveIfNeeded();
    engine.shutdown();
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

void MainComponent::setDeckCount (int n)
{
    deckCount = n == 4 ? 4 : 2;
    waves.setDeckCount (deckCount);
    for (auto& d : deckViews) d->setCompact (deckCount == 4);
    resized();
}

int MainComponent::pickFreeDeck() const
{
    const int order4[] { 0, 1, 2, 3 };
    const int order2[] { ctl.activeDeck[0].load(), ctl.activeDeck[1].load() };
    const int* order = deckCount == 4 ? order4 : order2;
    for (int k = 0; k < deckCount; ++k) if (engine.decks[(size_t) order[k]]->track() == nullptr) return order[k];
    for (int k = 0; k < deckCount; ++k) if (! engine.decks[(size_t) order[k]]->playing.load()) return order[k];
    return order[0];
}

void MainComponent::saveCues (int d)
{
    auto& deck = *engine.decks[(size_t) d];
    if (auto t = deck.track())
    {
        std::vector<double> hot, mem;
        deck.captureCues (hot, mem);
        library.storeAnalysis (*t);        // keeps grid edits (SHIFT + jog)
        library.storeCues (t->file, hot, mem);
    }
}

void MainComponent::loadToDeck (int d, const juce::File& f, bool fromController)
{
    auto& deck = *engine.decks[(size_t) d];
    auto& view = *deckViews[(size_t) d];
    if (fromController && deck.playing.load())
    {
        view.notice = "Deck " + juce::String (d + 1) + " is playing - pause it to load";
        noticeUntil[(size_t) d] = juce::Time::getMillisecondCounter() + 2500;
        return;
    }
    if (view.loading.load()) return;
    saveCues (d);
    view.loading.store (true);
    view.notice = {};
    pool.addJob ([this, d, f]
    {
        auto t = analysis::decode (f, engine.formats);
        if (t != nullptr)
        {
            Library::readTags (f, t->title, t->artist);
            if (! library.applyCache (*t))
            {
                analysis::detectBeats (*t);
                analysis::detectKey (*t);
            }
            analysis::computeWaveform (*t);
        }
        juce::MessageManager::callAsync ([this, d, f, t]
        {
            auto& v = *deckViews[(size_t) d];
            v.loading.store (false);
            if (t == nullptr)
            {
                v.notice = "Can't read " + f.getFileName();
                noticeUntil[(size_t) d] = juce::Time::getMillisecondCounter() + 3000;
                return;
            }
            library.storeAnalysis (*t);
            engine.decks[(size_t) d]->load (t);
            const TrackInfo info { f, t->title, t->artist, t->bpm, t->lengthSeconds(), t->key };
            for (auto& x : library.tracks) if (x.file == f) { x = info; break; }
            library.addToHistory (info);
            library.save();
        });
    });
}

void MainComponent::toggleRecording()
{
    if (engine.isRecording()) { engine.stopRecording(); return; }
    auto dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Vega Productions DJ Recordings");
    auto f = dir.getChildFile ("Vega DJ Set " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S") + ".wav");
    engine.startRecording (f);
}

void MainComponent::openSettings()
{
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new SettingsComponent (engine, *props.getUserSettings()));
    o.dialogTitle = "Vega Productions DJ - Settings";
    o.dialogBackgroundColour = Theme::panel;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = true;
    o.launchAsync();
}

void MainComponent::timerCallback()
{
    engine.releaseRetired();
    const auto now = juce::Time::getMillisecondCounter();
    for (int i = 0; i < 4; ++i)
    {
        if (noticeUntil[(size_t) i] != 0 && now > noticeUntil[(size_t) i]) { deckViews[(size_t) i]->notice = {}; noticeUntil[(size_t) i] = 0; }
        if (deckViews[(size_t) i]->isVisible()) deckViews[(size_t) i]->refresh();
    }
    if (deckCount == 2)
    {
        const int l = ctl.activeDeck[0].load(), r = ctl.activeDeck[1].load();
        waves.laneDecks = { l, r, 2, 3 };
        if (! deckViews[(size_t) l]->isVisible() || ! deckViews[(size_t) r]->isVisible()) resized();
    }
    mixer.refresh();
    libraryView.repaint (libraryView.getLocalBounds().removeFromTop (40));
    repaint (topBar);
}

void MainComponent::resized()
{
    auto r = getLocalBounds();
    topBar = r.removeFromTop (44);
    {
        auto t = topBar.reduced (8, 8);
        settings.setBounds (t.removeFromRight (80)); t.removeFromRight (6);
        rec.setBounds (t.removeFromRight (56)); t.removeFromRight (6);
        libraryBig.setBounds (t.removeFromRight (70)); t.removeFromRight (16);
        fourDecks.setBounds (t.removeFromRight (70)); t.removeFromRight (4);
        twoDecks.setBounds (t.removeFromRight (70));
    }
    const int waveH = bigLibrary ? (deckCount == 4 ? 4 * 36 : 2 * 50) : (deckCount == 4 ? 4 * 54 : 2 * 86);
    waves.setBounds (r.removeFromTop (waveH).reduced (6, 2));
    const int deckH = bigLibrary ? 0 : juce::jlimit (410, 470, r.getHeight() - 230);
    auto row = r.removeFromTop (deckH).reduced (4, 2);
    for (auto& d : deckViews) d->setVisible (false);
    mixer.setVisible (deckH > 0);
    if (deckH > 0)
    {
        const int mixW = juce::jlimit (440, 520, row.getWidth() / 3);
        auto left = row.removeFromLeft ((row.getWidth() - mixW) / 2);
        auto right = row.removeFromRight (left.getWidth());
        mixer.setBounds (row.reduced (4, 0));
        auto place = [this] (int d, juce::Rectangle<int> b) { deckViews[(size_t) d]->setBounds (b); deckViews[(size_t) d]->setVisible (true); };
        if (deckCount == 4)
        {
            place (0, left.removeFromTop (left.getHeight() / 2).reduced (0, 2)); place (2, left.reduced (0, 2));
            place (1, right.removeFromTop (right.getHeight() / 2).reduced (0, 2)); place (3, right.reduced (0, 2));
        }
        else
        {
            place (ctl.activeDeck[0].load(), left);
            place (ctl.activeDeck[1].load(), right);
        }
    }
    libraryView.setBounds (r.reduced (4, 2));
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (Theme::bg);
    auto t = topBar.reduced (12, 0);
    g.setColour (Theme::panel);
    g.fillRect (topBar);
    g.setColour (Theme::line);
    g.fillRect (topBar.removeFromBottom (1));

    g.setFont (Theme::ui (15.0f, true));
    g.setColour (Theme::gold);
    g.drawText ("VEGA PRODUCTIONS", t.removeFromLeft (160), juce::Justification::centredLeft);
    g.setColour (Theme::text);
    g.drawText ("DJ", t.removeFromLeft (30), juce::Justification::centredLeft);
    t.removeFromLeft (16);

    // master tempo
    const int m = engine.syncMasterDeck.load();
    g.setFont (Theme::mono (16.0f, true));
    g.setColour (m >= 0 ? Theme::deck (m) : Theme::textDim);
    g.drawText (m >= 0 ? juce::String (engine.decks[(size_t) m]->effBpm.load(), 1) + " BPM" : "--- BPM", t.removeFromLeft (110), juce::Justification::centredLeft);

    // controller
    const bool on = ctl.connected.load();
    auto c = t.removeFromLeft (230);
    g.setColour (on ? Theme::green : Theme::red);
    g.fillEllipse (c.removeFromLeft (10).withSizeKeepingCentre (8, 8).toFloat());
    c.removeFromLeft (6);
    g.setFont (Theme::ui (12.0f, true));
    g.setColour (on ? Theme::text : Theme::textDim);
    g.drawText (on ? "DDJ-1000 connected" : "DDJ-1000 not connected", c, juce::Justification::centredLeft);

    // audio
    g.setFont (Theme::ui (11.0f));
    g.setColour (Theme::textDim);
    juce::String audio = "No audio device";
    if (auto* dev = engine.deviceManager.getCurrentAudioDevice())
        audio = dev->getName() + "  " + juce::String (dev->getCurrentSampleRate() / 1000.0, 1) + " kHz  "
              + juce::String (dev->getCurrentBufferSizeSamples()) + " smp  " + juce::String (engine.numOutputs.load()) + " out  CPU "
              + juce::String ((int) (engine.cpu.load() * 100)) + "%";
    g.drawText (audio, t.removeFromLeft (420), juce::Justification::centredLeft);
    if (engine.isRecording())
    {
        const int s = (int) engine.recordingSeconds();
        g.setColour (Theme::red);
        g.setFont (Theme::mono (12.0f, true));
        g.drawText ("REC " + juce::String (s / 3600) + ":" + juce::String ((s / 60) % 60).paddedLeft ('0', 2) + ":" + juce::String (s % 60).paddedLeft ('0', 2),
                    t.removeFromLeft (120), juce::Justification::centredLeft);
    }
}

bool MainComponent::keyPressed (const juce::KeyPress& k)
{
    // keyboard fallback when the controller is not plugged in
    auto& d1 = *engine.decks[0];
    auto& d2 = *engine.decks[1];
    using C = Deck::Cmd;
    switch (k.getKeyCode())
    {
        case 'Z': d1.post (C::cueDown); d1.post (C::cueUp); return true;
        case 'X': d1.post (C::playToggle); return true;
        case 'C': engine.toggleSync (0); return true;
        case 'N': d2.post (C::cueDown); d2.post (C::cueUp); return true;
        case 'M': d2.post (C::playToggle); return true;
        case ',': engine.toggleSync (1); return true;
        default: break;
    }
    if (k == juce::KeyPress::upKey) { libraryView.browse (-1); return true; }
    if (k == juce::KeyPress::downKey) { libraryView.browse (1); return true; }
    return false;
}
