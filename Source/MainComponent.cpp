#include "MainComponent.h"
#include "UsbExport.h"

namespace
{
    /** Settings: audio device (pick the DDJ-1000 ASIO driver), output routing, jog resolution, crossfader curve. */
    struct SmallLabelLnf : VegaLookAndFeel
    {
        juce::Font getLabelFont (juce::Label&) override { return Theme::ui (13.0f); }
    };

    struct SettingsComponent : juce::Component, private juce::ComponentListener, private juce::Timer
    {
        SmallLabelLnf smallLnf;
        SettingsComponent (Engine& e, juce::PropertiesFile& p, Ddj1000& c, StemManager& sm, bool& autoSt)
            : engine (e), props (p), ctl (c), stems (sm), autoStems (autoSt), devices (e.deviceManager, 0, 0, 2, 4, false, false, true, false)
        {
            devices.setLookAndFeel (&smallLnf);
            devices.setItemHeight (26);
            devices.addComponentListener (this);
            addAndMakeVisible (devices);

            routing.addItem ("Master on outputs 1/2, headphones on 3/4  (DDJ-1000)", 1);
            routing.addItem ("Split mono: headphones left, master right  (2-output interface)", 2);
            routing.setSelectedId (engine.routing.load() + 1, juce::dontSendNotification);
            routing.onChange = [this] { engine.routing.store (routing.getSelectedId() - 1); props.setValue ("routing", engine.routing.load()); };

            // headphones (cue) on a second sound device, e.g. master on a MiniFuse 2 + cue on the laptop's headphone jack
            cueDev.addItem ("Headphones: same device as the master (outputs 3/4, or Split mono)", 1);
            {
                const auto names = engine.cueDeviceNames();
                for (int i = 0; i < names.size(); ++i) cueDev.addItem ("Headphones on: " + names[i], i + 2);
                const auto cur = engine.cueOut.isOpen() ? engine.cueOut.deviceName() : juce::String();
                cueDev.setSelectedId (cur.isEmpty() ? 1 : names.indexOf (cur) + 2, juce::dontSendNotification);
            }
            cueDev.onChange = [this]
            {
                const auto name = cueDev.getSelectedId() <= 1 ? juce::String() : cueDev.getText().fromFirstOccurrenceOf ("Headphones on: ", false, false);
                const auto err = engine.setCueDevice (name);
                if (err.isNotEmpty())
                {
                    cueDev.setSelectedId (1, juce::dontSendNotification);
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Headphones device", err);
                    props.setValue ("cueDevice", juce::String());
                    return;
                }
                props.setValue ("cueDevice", name);
                if (name.isNotEmpty()) { routing.setSelectedId (1, juce::dontSendNotification); props.setValue ("routing", 0); }
            };
            addAndMakeVisible (cueDev);

            followToggle.setButtonText ("Use the Windows default output (follows the Windows sound menu)");
            followToggle.setToggleState (engine.followDefault.load(), juce::dontSendNotification);
            followToggle.onClick = [this]
            {
                engine.followDefault.store (followToggle.getToggleState());
                props.setValue ("followDefault", followToggle.getToggleState());
                engine.followSystemDefault();
            };
            addAndMakeVisible (followToggle);

            autoGainToggle.setButtonText ("AUTO GAIN - every track plays at the same loudness, with headroom (no distortion when decks overlap)");
            autoGainToggle.setToggleState (engine.autoGain.load(), juce::dontSendNotification);
            autoGainToggle.onClick = [this] { engine.autoGain.store (autoGainToggle.getToggleState()); props.setValue ("autoGain", autoGainToggle.getToggleState()); };
            addAndMakeVisible (autoGainToggle);

            for (int v : { 512, 720, 1024, 2048 }) jog.addItem (juce::String (v) + " ticks per turn", v);
            jog.setSelectedId ((int) engine.decks[0]->jogTicksPerRev.load(), juce::dontSendNotification);
            jog.onChange = [this]
            {
                for (auto& d : engine.decks) d->jogTicksPerRev.store ((float) jog.getSelectedId());
                props.setValue ("jogTicks", jog.getSelectedId());
            };
            curve.addItem ("Sharp  (scratch cut)", 1); curve.addItem ("Smooth  (constant power)", 2); curve.addItem ("Slow  (linear)", 3);
            curve.setSelectedId (engine.xfCurve.load() + 1, juce::dontSendNotification);
            curve.onChange = [this] { engine.xfCurve.store (curve.getSelectedId() - 1); props.setValue ("xfCurve", engine.xfCurve.load()); };
            trigger.addItem ("Instantly", 1); trigger.addItem ("On the next beat", 2); trigger.addItem ("On the next bar", 3);
            trigger.setSelectedId (engine.decks[0]->preTrigger.load() + 1, juce::dontSendNotification);
            trigger.onChange = [this]
            {
                for (auto& d : engine.decks) d->preTrigger.store (trigger.getSelectedId() - 1);
                props.setValue ("preTrigger", trigger.getSelectedId() - 1);
            };
            hqToggle.setButtonText ("High-quality key lock (more CPU)");
            hqToggle.setToggleState (Deck::highQualityStretch.load(), juce::dontSendNotification);
            hqToggle.onClick = [this] { Deck::highQualityStretch.store (hqToggle.getToggleState()); props.setValue ("hqStretch", hqToggle.getToggleState()); };
            addAndMakeVisible (hqToggle);
            fluidToggle.setButtonText ("Fluid beatgrids for live-drummer tracks");
            fluidToggle.setToggleState (analysis::fluidBeatgrids.load(), juce::dontSendNotification);
            fluidToggle.onClick = [this] { analysis::fluidBeatgrids.store (fluidToggle.getToggleState()); props.setValue ("fluidGrids", fluidToggle.getToggleState()); };
            addAndMakeVisible (fluidToggle);
            linkRole.addItem ("A playing deck leads (Link follows Vega)", 1);
            linkRole.addItem ("Link always leads (decks follow the session)", 2);
            linkRole.setSelectedId (engine.linkRole.load() + 1, juce::dontSendNotification);
            linkRole.onChange = [this] { engine.linkRole.store (linkRole.getSelectedId() - 1); props.setValue ("linkRole", engine.linkRole.load()); };
            addAndMakeVisible (linkRole);
            for (auto* cb : { &routing, &jog, &curve, &trigger }) addAndMakeVisible (*cb);

            autoStemsToggle.setButtonText ("Prepare stems automatically when a track is loaded");
            autoStemsToggle.setToggleState (autoStems, juce::dontSendNotification);
            autoStemsToggle.onClick = [this] { autoStems = autoStemsToggle.getToggleState(); props.setValue ("autoStems", autoStems); };
            midiLearnButton.setButtonText ("MIDI LEARN...");
            midiLearnButton.onClick = [this] { if (openLearn) openLearn(); };
            addAndMakeVisible (midiLearnButton);
            clearStems.setButtonText ("Clear stem cache");
            clearStems.onClick = [this] { stems.clearCache(); cacheText = "Stem cache cleared"; repaint(); };
            cacheText = "Stem cache: " + juce::String (stems.cacheBytes() / (1024 * 1024)) + " MB   (" + stems.cacheRoot().getFullPathName() + ")";
            addAndMakeVisible (autoStemsToggle);
            addAndMakeVisible (clearStems);
            done.onUp = [this] { if (auto* w = findParentComponentOfClass<juce::DialogWindow>()) w->exitModalState (0); };
            addAndMakeVisible (done);
            setSize (760, 100);
            layout();
            startTimerHz (4);
        }
        ~SettingsComponent() override { devices.removeComponentListener (this); devices.setLookAndFeel (nullptr); }

        static constexpr int pad = 16, cardGap = 12, titleH = 24;

        void layout()
        {
            const int w = 760;
            int y = 54;                                   // below the header
            audioCard = { pad, y, w - 2 * pad, titleH + devices.getHeight() + 14 + 86 };
            devices.setBounds (audioCard.getX() + 6, audioCard.getY() + titleH + 4, audioCard.getWidth() - 12, devices.getHeight());
            followToggle.setBounds (audioCard.getX() + 10, devices.getBottom() + 2, audioCard.getWidth() - 20, 24);
            autoGainToggle.setBounds (audioCard.getX() + 10, followToggle.getBottom() + 2, audioCard.getWidth() - 20, 24);
            y = audioCard.getBottom() + cardGap;

            routingCard = { pad, y, w - 2 * pad, titleH + 80 };
            routing.setBounds (routingCard.reduced (14, 0).withTop (routingCard.getY() + titleH + 4).withHeight (28));
            cueDev.setBounds (routingCard.reduced (14, 0).withTop (routingCard.getY() + titleH + 40).withHeight (28));
            y = routingCard.getBottom() + cardGap;

            const int half = (w - 2 * pad - cardGap) / 2;
            jogCard = { pad, y, half, titleH + 62 };
            curveCard = { pad + half + cardGap, y, half, titleH + 62 };
            jog.setBounds (jogCard.reduced (14, 0).withTop (jogCard.getY() + titleH + 4).withHeight (28));
            curve.setBounds (curveCard.reduced (14, 0).withTop (curveCard.getY() + titleH + 4).withHeight (28));
            y = jogCard.getBottom() + cardGap;

            trigCard = { pad, y, half, titleH + 62 };
            gridCard = { pad + half + cardGap, y, half, titleH + 62 };
            trigger.setBounds (trigCard.reduced (14, 0).withTop (trigCard.getY() + titleH + 4).withHeight (28));
            hqToggle.setBounds (trigCard.reduced (10, 0).withTop (trigCard.getY() + titleH + 34).withHeight (24));
            fluidToggle.setBounds (gridCard.reduced (10, 0).withTop (gridCard.getY() + titleH + 2).withHeight (26));
            y = trigCard.getBottom() + cardGap;

            linkCard = { pad, y, w - 2 * pad, titleH + 44 };
            linkRole.setBounds (linkCard.reduced (14, 0).withTop (linkCard.getY() + titleH + 4).withHeight (28).withWidth (420));
            y = linkCard.getBottom() + cardGap;

            stemsCard = { pad, y, w - 2 * pad, titleH + 64 };
            autoStemsToggle.setBounds (stemsCard.getX() + 10, stemsCard.getY() + titleH + 2, 420, 24);
            clearStems.setBounds (stemsCard.getRight() - 160, stemsCard.getY() + titleH + 2, 146, 24);
            y = stemsCard.getBottom() + cardGap;
            keysCard = { pad, y, w - 2 * pad, titleH + 132 };
            y = keysCard.getBottom() + cardGap;
            done.setBounds (w - pad - 96, y + 4, 96, 32);
            midiLearnButton.setBounds (pad, y + 4, 140, 32);
            const int h = y + 48;
            if (getWidth() != w || getHeight() != h) setSize (w, h);
            repaint();
        }

        void componentMovedOrResized (juce::Component&, bool, bool wasResized) override { if (wasResized && ! inLayout) { inLayout = true; layout(); inLayout = false; } }
        void timerCallback() override { repaint(); }
        void resized() override {}

        void card (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& title)
        {
            g.setColour (Theme::panel2);
            g.fillRoundedRectangle (r.toFloat(), 6.0f);
            g.setColour (Theme::line);
            g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 6.0f, 1.0f);
            g.setColour (Theme::textDim);
            g.setFont (Theme::ui (11.0f, true));
            g.drawText (title, r.getX() + 14, r.getY() + 6, r.getWidth() - 28, titleH - 6, juce::Justification::centredLeft);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (Theme::panel);
            // header
            g.setColour (Theme::gold);
            g.setFont (Theme::ui (17.0f, true));
            g.drawText ("SETTINGS", pad, 14, 200, 26, juce::Justification::centredLeft);
            g.setColour (Theme::line);
            g.fillRect (pad, 46, getWidth() - 2 * pad, 1);

            card (g, audioCard, "AUDIO DEVICE");
            card (g, routingCard, "OUTPUT ROUTING");
            card (g, jogCard, "JOG WHEEL RESOLUTION");
            card (g, curveCard, "CROSSFADER CURVE");
            card (g, trigCard, "HOT CUES WHILE PLAYING (PRE-TRIGGER)");
            card (g, gridCard, "BEAT GRIDS");
            g.setColour (Theme::textDim);
            g.setFont (Theme::ui (10.5f));
            g.drawText ("Applies to tracks analysed from now on", gridCard.getX() + 14, gridCard.getBottom() - 26, gridCard.getWidth() - 28, 18, juce::Justification::centredLeft, true);
            card (g, linkCard, "ABLETON LINK  (top bar LINK key)");
            g.setColour (Theme::textDim);
            g.setFont (Theme::ui (10.5f));
            g.drawText (engine.link.isEnabled() ? juce::String (engine.link.peers()) + " app(s) connected on the network" : "Link is off",
                        linkCard.getX() + 450, linkCard.getY() + titleH + 4, linkCard.getWidth() - 464, 28, juce::Justification::centredLeft, true);
            card (g, stemsCard, "STEMS");
            g.setColour (Theme::textDim);
            g.setFont (Theme::ui (10.5f));
            g.drawText (cacheText, stemsCard.getX() + 14, stemsCard.getBottom() - 26, stemsCard.getWidth() - 28, 18, juce::Justification::centredLeft, true);
            card (g, keysCard, "KEYBOARD SHORTCUTS");
            {
                const char* lines[] {
                    "Left deck:   Z cue (hold)   X play   C sync   A loop 4 / exit   S / D jump -4 / +4   1-4 hot cues A-D (Shift = delete)",
                    "Right deck:  N cue (hold)   M play   ,  sync   J loop 4 / exit   K / L jump -4 / +4   7 8 9 0 hot cues A-D",
                    "Browser:  Up / Down select   Page Up / Down   Enter load to a free deck   Shift+Left / Right load left / right deck",
                    "               Ctrl+F search   Esc clear search   Ctrl+G suggested tracks   Delete remove from playlist",
                    "App:  Ctrl+R record   Ctrl+M mixer   Ctrl+D detach browser   Ctrl+L big library   Ctrl+2 / Ctrl+4 decks",
                    "          F11 full screen   Ctrl+,  settings" };
                g.setFont (Theme::mono (10.5f));
                g.setColour (Theme::text);
                int ly = keysCard.getY() + titleH + 4;
                for (auto* l : lines) { g.drawText (l, keysCard.getX() + 14, ly, keysCard.getWidth() - 28, 18, juce::Justification::centredLeft, true); ly += 20; }
            }

            // audio hint / latency line
            auto hint = audioCard.withTop (audioCard.getBottom() - 30).reduced (14, 6);
            juce::String txt; juce::Colour c = Theme::textDim;
            if (auto* dev = engine.deviceManager.getCurrentAudioDevice())
            {
                const double ms = 1000.0 * dev->getCurrentBufferSizeSamples() / juce::jmax (1.0, dev->getCurrentSampleRate());
                txt = "Latency " + juce::String (ms, 1) + " ms  -  " + juce::String (engine.numOutputs.load()) + " outputs";
                if (ms > 12.0) { txt += "   |   Lower the buffer to 256 samples or less for tight scratching and cueing"; c = Theme::yellow; }
                txt += "  -  CPU " + juce::String ((int) (engine.cpu.load() * 100)) + "%";
                if (engine.dropouts.load() > 0) txt += "  -  " + juce::String (engine.dropouts.load()) + (engine.dropouts.load() == 1 ? " dropout" : " dropouts");
                if (const int f = engine.oversampleLog2.load(); f > 0)
                    txt += "   |   Mixing at " + juce::String (engine.getSampleRate() / 1000.0, 1) + " kHz, sent to the device at "
                         + juce::String (dev->getCurrentSampleRate() / 1000.0, 1) + " kHz (x" + juce::String (1 << f) + ")";
               #if JUCE_MAC
                else if (! dev->getName().containsIgnoreCase ("DDJ")) { txt += "   |   Tip: choose CoreAudio > DDJ-1000"; }
               #else
                else if (! dev->getName().containsIgnoreCase ("DDJ")) { txt += "   |   Tip: choose ASIO > Pioneer DDJ-1000"; }
               #endif
            }
            else { txt = "No audio device open"; c = Theme::red; }
            g.setColour (c);
            g.setFont (Theme::ui (11.0f));
            g.drawFittedText (txt, hint, juce::Justification::centredLeft, 1, 0.8f);

            g.setColour (Theme::textFaint);
            g.setFont (Theme::ui (10.5f));
            g.drawText ("Too fast / slow when scratching? Try another value.", jogCard.reduced (14, 0).withTop (jogCard.getBottom() - 26).withHeight (20), juce::Justification::centredLeft);
            g.drawText (ctl.connected.load() ? "DDJ-1000 connected" : "DDJ-1000 not connected", curveCard.reduced (14, 0).withTop (curveCard.getBottom() - 26).withHeight (20), juce::Justification::centredLeft);
        }

        Engine& engine;
        juce::PropertiesFile& props;
        Ddj1000& ctl;
        juce::AudioDeviceSelectorComponent devices;
        juce::ComboBox routing, jog, curve, cueDev;
        ui::Key done { "DONE", Theme::accent };
        juce::Rectangle<int> audioCard, routingCard, jogCard, curveCard, keysCard, stemsCard;
        StemManager& stems;
        bool& autoStems;
        juce::ToggleButton autoStemsToggle, fluidToggle, hqToggle, followToggle, autoGainToggle;
        juce::ComboBox trigger, linkRole;
        juce::Rectangle<int> linkCard;
        juce::Rectangle<int> trigCard, gridCard;
        juce::TextButton midiLearnButton;
        std::function<void()> openLearn;
        juce::TextButton clearStems;
        juce::String cacheText;
        bool inLayout = false;
    };
}

MainComponent::MainComponent()
    : vblank (this, [this] { if (waves.isShowing()) { waves.tick(); waves.repaint(); } })
{
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);
    juce::PropertiesFile::Options o;
    o.applicationName = edition::name();   // the controller edition keeps its own settings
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
    engine.followDefault.store (p->getBoolValue ("followDefault", false));
    engine.autoGain.store (p->getBoolValue ("autoGain", true));
    engine.followSystemDefault();
    if (auto cueName = p->getValue ("cueDevice"); cueName.isNotEmpty())
        if (engine.setCueDevice (cueName).isNotEmpty()) engine.cueOut.close();   // that device isn't here today: cue goes with the master
    if (engine.fallbackNote.isNotEmpty())
    {
        // e.g. the DDJ-1000 driver is busy, unplugged, or not available for this PC (Windows on ARM)
        if (engine.routing.load() != 0 && engine.numOutputs.load() < 4) engine.routing.store (0);
        juce::MessageManager::callAsync ([note = engine.fallbackNote]
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Playing through this computer's speakers",
                note + "\n\nThe DDJ-1000's controls still work. For its own sound card (MASTER out + headphone cue), the Pioneer driver has to load: "
               #if JUCE_MAC
                "close rekordbox / other DJ apps, re-plug the DDJ, then pick CoreAudio > DDJ-1000 in SETTINGS.\n\n"
                "If it still won't open, the DDJ may be in use by another app. "
               #else
                "close rekordbox / FL Studio, re-plug the DDJ, then pick DDJ-1000 ASIO in SETTINGS.\n\n"
                "On Snapdragon (ARM) laptops Pioneer has no DDJ-1000 audio driver - the sound stays on the computer's output. "
               #endif
                "To cue in headphones there, choose \"Split mono\" in SETTINGS > Output routing (cue in the left ear, master in the right).");
        });
    }

    stems.addChangeListener (this);
    autoStems = p->getBoolValue ("autoStems", ! edition::controller());   // laptops: separate stems only when asked
    analysis::fluidBeatgrids.store (p->getBoolValue ("fluidGrids", true));
    Deck::highQualityStretch.store (p->getBoolValue ("hqStretch", ! edition::controller()));   // laptops: the lighter key lock unless chosen
    for (auto& d : engine.decks) d->preTrigger.store (p->getIntValue ("preTrigger", 0));
    library.analyseFormats = &engine.formats;
    if (! library.isScanning()) library.analyseAll (engine.formats);
    addAndMakeVisible (waves);
    waves.onLoadFile = [this] (int d, const juce::File& f) { loadToDeck (d, f, false); };
    for (int i = 0; i < 4; ++i)
    {
        deckViews[(size_t) i] = std::make_unique<DeckView> (engine, ctl, i);
        deckViews[(size_t) i]->onLoadFile = [this] (int d, const juce::File& f) { loadToDeck (d, f, false); };
        deckViews[(size_t) i]->artFor = [this] (const juce::File& f, int size) { return library.artwork.get (f, size); };
        deckViews[(size_t) i]->stemText = [this] (int d) { return stemText (d); };
        addChildComponent (*deckViews[(size_t) i]);
    }
    addChildComponent (mixer);
    addAndMakeVisible (miniMixer);
    addAndMakeVisible (libraryView);
    addAndMakeVisible (samplerView);
    addChildComponent (skin);
    skin.onBrowse = [this] (int delta) { libraryView.browse (delta); };
    skin.onLoad = [this] (int d) { auto f = libraryView.selectedFile(); if (f.existsAsFile()) loadToDeck (d, f, false); };
    skin.onLoadFile = [this] (int d, const juce::File& f) { loadToDeck (d, f, false); };
    skin.onBack = [this] { libraryView.back(); };
    skin.onView = [this] { if (detached && browserWindow) browserWindow->toFront (true); else { bigLibrary = ! bigLibrary; resized(); } };
    skin.onLink = [this] { appAction ("app.link", 1.0f); };
    skin.linkOn = [this] { return engine.link.isEnabled(); };
    skin.jogFeel = (float) p->getDoubleValue ("skinJogFeel", 0.5);
    skin.onChanged = [this] { props.getUserSettings()->setValue ("skinJogFeel", skin.jogFeel); };
    skin.artFor = [this] (const juce::File& f, int size) { return library.artwork.get (f, size); };
    libraryView.onLoad = [this] (int d, const juce::File& f) { loadToDeck (d, f, false); };
    libraryView.pickDeck = [this] { return pickFreeDeck(); };
    libraryView.onPrepareStems = [this] (const juce::Array<juce::File>& files) { for (auto& f : files) prepareStems (f, false); };
    libraryView.onExportUsb = [this] (int playlist) { exportUsb (playlist); };
    libraryView.onImportMusic = [this] { openImportMusic(); };
    libraryView.onRemoveDuplicates = [this] { openRemoveDuplicates(); };
    libraryView.onFixMeta = [this] (const juce::Array<juce::File>& f) { openFixMeta (f); };
    libraryView.onCueSheet = [this] { openCueSheetTool(); };
    library.artwork.onLoaded = [this] { libraryView.repaintRows(); skin.repaint(); for (auto& d : deckViews) if (d != nullptr && d->isVisible()) d->repaint(); };
    miniMixer.stemsReady = [this] (int d) { auto t = engine.decks[(size_t) d]->track(); return t != nullptr && t->stems.load() != nullptr; };
    miniMixer.onPrepareStems = [this] (int d) { if (auto t = engine.decks[(size_t) d]->track()) { stemModelDeclined = false; prepareStems (t->file, true); } };
    libraryView.suggestRef = [this]
    {
        SuggestRef r;
        int d = engine.syncMasterDeck.load();
        if (d < 0) for (int i = 0; i < 4; ++i) if (engine.decks[(size_t) i]->track() != nullptr && engine.decks[(size_t) i]->playing.load()) { d = i; break; }
        if (d < 0) for (int i = 0; i < 4; ++i) if (engine.decks[(size_t) i]->track() != nullptr) { d = i; break; }
        if (d < 0) return r;
        auto& deck = *engine.decks[(size_t) d];
        auto t = deck.track();
        r.deck = d;
        r.file = t->file;
        r.bpm = deck.effBpm.load() > 0 ? deck.effBpm.load() : t->bpm;
        r.key = deck.effectiveKey();
        r.energy = t->energy;
        return r;
    };
    browserHost.onKey = [this] (const juce::KeyPress& k) { return keyPressed (k); };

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
    ctl.onView = [this] { if (detached && browserWindow) browserWindow->toFront (true); else { bigLibrary = ! bigLibrary; resized(); } };

    twoDecks.isOn = [this] { return deckCount == 2; };
    twoDecks.onDown = [this] { setDeckCount (2); };
    fourDecks.isOn = [this] { return deckCount == 4; };
    fourDecks.onDown = [this] { setDeckCount (4); };
    rec.isOn = [this] { return engine.isRecording(); };
    rec.onDown = [this] { toggleRecording(); };
    settings.onDown = [this] { openSettings(); };
    ctl.learn = &midiLearn;
    midiLearn.onAppAction = [this] (const juce::String& a, float v) { appAction (a, v); };
    automix.loadTrack = [this] (int d, const juce::File& f) { loadToDeck (d, f, false); };
    automix.getList = [this] { return libraryView.currentFiles(); };
    automix.getStart = [this] { return libraryView.selectedFile(); };
    automixKey.isOn = [this] { return automix.isEnabled(); };
    automixKey.onDown = [this] { automix.setEnabled (! automix.isEnabled()); };
    phraseKey.isOn = [this] { return engine.phraseSync.load(); };
    phraseKey.onDown = [this] { engine.phraseSync.store (! engine.phraseSync.load()); props.getUserSettings()->setValue ("phraseSync", engine.phraseSync.load()); };
    detachKey.isOn = [this] { return detached; };
    detachKey.onDown = [this] { juce::MessageManager::callAsync ([this] { setDetached (! detached); }); };
    mixerKey.isOn = [this] { return showMixer; };
    mixerKey.onDown = [this] { showMixer = ! showMixer; props.getUserSettings()->setValue ("showMixer2", showMixer); resized(); };
    libraryBig.isOn = [this] { return bigLibrary && ! detached; };
    libraryBig.onDown = [this] { bigLibrary = ! bigLibrary; resized(); };
    fusionKey.isOn = [this] { return engine.xfFusion.load(); };
    fusionKey.onDown = [this] { appAction ("app.fusion", 1.0f); };
    fxStemKey.isOn = [this] { return engine.beatStem.load() >= 0; };
    fxStemKey.onDown = [this] { appAction ("app.fxStem", 1.0f); };
    linkKey.isOn = [this] { return engine.link.isEnabled(); };
    linkKey.onDown = [this] { appAction ("app.link", 1.0f); };
    vstKey.isOn = [this] { return vstRack.anyOn(); };
    vstKey.onDown = [this] { openVstRack(); };
    skinKey.isOn = [this] { return skinMode; };
    skinKey.onDown = [this] { if (edition::controller()) return; skinMode = ! skinMode; props.getUserSettings()->setValue ("skinController", skinMode); if (skinMode) bigLibrary = false; resized(); };
    skinMode = edition::controller() || p->getBoolValue ("skinController", false);
    for (auto* k : { &twoDecks, &fourDecks, &rec, &settings, &libraryBig, &mixerKey, &detachKey, &phraseKey, &automixKey, &fusionKey, &fxStemKey, &linkKey, &vstKey, &skinKey }) { k->fontH = 10.0f; addAndMakeVisible (*k); }

    showMixer = p->getBoolValue ("showMixer2", true);
    engine.phraseSync.store (p->getBoolValue ("phraseSync", false));
    engine.xfFusion.store (p->getBoolValue ("xfFusion", false));
    engine.linkRole.store (p->getIntValue ("linkRole", 0));
    engine.link.enable (p->getBoolValue ("linkOn", false));
    vstRack.onUnitChanging = [this] (int u) { editorWindows[(size_t) u].reset(); };
    if (auto xml = juce::parseXML (pluginListFile())) vstRack.known.recreateFromXml (*xml);
    if (p->getIntValue ("vstScanVersion", 1) < 2)
    {
        // scans before build 19 wrongly skipped every plug-in on Windows: forget those, the next scan retries them
        vstRack.known.clearBlacklistedFiles();
        p->setValue ("vstScanVersion", 2);
    }
    if (auto xml = p->getXmlValue ("vstRack")) vstRack.restoreState (*xml);
    setDeckCount (p->getIntValue ("decks", 2));
    if (p->getBoolValue ("browserDetached", false))
        juce::MessageManager::callAsync ([this] { setDetached (true); });
    setWantsKeyboardFocus (true);
    setSize (1600, 940);
    startTimerHz (30);
}

MainComponent::~MainComponent()
{
    stopTimer();
    if (engine.isRecording())   // quitting mid-recording: still save the markers
    {
        const auto f = engine.recordingFile;
        engine.stopRecording();
        if (! mixLog.markers.empty()) mixmarkers::writeAll (f, mixLog.markers, f.getFileNameWithoutExtension(), true);
    }
    if (auto x = vstRack.saveState()) props.getUserSettings()->setValue ("vstRack", x.get());
    for (auto& w : editorWindows) w.reset();
    rackWindow.reset();
    stems.removeChangeListener (this);
    if (detached && browserWindow != nullptr)
        props.getUserSettings()->setValue ("browserWindow", browserWindow->getWindowStateAsString());
    props.getUserSettings()->setValue ("browserDetached", detached);
    browserWindow.reset();
    pool.removeAllJobs (true, 10000);
    for (int d = 0; d < 4; ++d) saveCues (d);
    library.save();
    // only remember the device the user chose: a fallback for this session (DDJ busy / unplugged) isn't saved
    const bool stillOnFallback = engine.fallbackDevice.isNotEmpty() && engine.deviceManager.getCurrentAudioDevice() != nullptr
                                 && engine.deviceManager.getCurrentAudioDevice()->getName() == engine.fallbackDevice;
    if (! stillOnFallback)
        if (auto xml = engine.deviceManager.createStateXml())
            props.getUserSettings()->setValue ("audioDevice", xml.get());
    props.getUserSettings()->setValue ("decks", deckCount);
    props.saveIfNeeded();
    engine.shutdown();
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

// ---------------------------------------------------------------- stems
void MainComponent::changeListenerCallback (juce::ChangeBroadcaster*)
{
    for (int d = 0; d < 4; ++d)
        if (auto t = engine.decks[(size_t) d]->track())
            if (t->stems.load() == nullptr && ! stemsLoading[(size_t) d] && stems.isReady (t->file)) loadStemsFor (d);
}

void MainComponent::loadStemsFor (int d)
{
    auto t = engine.decks[(size_t) d]->track();
    if (t == nullptr || t->stems.load() != nullptr || stemsLoading[(size_t) d]) return;
    stemsLoading[(size_t) d] = true;
    pool.addJob ([this, d, t]
    {
        auto st = stems.load (t->file, t->sampleRate, t->numFrames);
        auto* raw = st.release();
        juce::MessageManager::callAsync ([this, d, t, raw]
        {
            std::unique_ptr<StemAudio> owned (raw);
            stemsLoading[(size_t) d] = false;
            if (owned != nullptr && t->stems.load() == nullptr)
            {
                t->stemsOwner = std::move (owned);
                t->stems.store (t->stemsOwner.get(), std::memory_order_release);
            }
        });
    });
}

juce::String MainComponent::stemText (int d) const
{
    auto t = engine.decks[(size_t) d]->track();
    if (t == nullptr) return {};
    if (t->stems.load() != nullptr) return "STEMS";
    const auto st = stems.status (t->file);
    switch (st.state)
    {
        case StemManager::State::queued: return "STEMS QUEUED";
        case StemManager::State::separating: return "STEMS " + juce::String ((int) (st.progress * 100)) + "%";
        case StemManager::State::ready: return "STEMS LOADING";
        case StemManager::State::failed: return "STEMS FAILED";
        default: return {};
    }
}

void MainComponent::prepareStems (const juce::File& f, bool urgent)
{
    ensureStemModel ([this, f, urgent] { stems.request (f, urgent); });
}

void MainComponent::ensureStemModel (std::function<void()> then)
{
    if (StemManager::hasModel()) { then(); return; }
    if (stemModelDeclined || modelDialogOpen) return;
    modelDialogOpen = true;
    const auto m = StemManager::model;
    auto opts = juce::MessageBoxOptions().withTitle ("Stems: download the separation model").withIconType (juce::MessageBoxIconType::QuestionIcon)
        .withMessage ("Stems (VOCAL / INST / DRUMS) need the Demucs v4 model (" + StemSeparator::modelSizeText (m) + "), downloaded once from Hugging Face "
                      "(huggingface.co/datasets/Retrobear/demucs.cpp) into:\n" + StemSeparator::modelsFolder().getFullPathName()
                      + "\n\nVEGA FL49 uses the same file, so if you already have it there it won't download again."
                      "\nThe Demucs weights are released by Meta for research / non-commercial use.")
        .withButton ("Download").withButton ("Not now");        // AlertWindow result: first button = 1, last = 0
    juce::AlertWindow::showAsync (opts, [this, m, then] (int r)
    {
        if (r != 1) { stemModelDeclined = true; modelDialogOpen = false; return; }
        struct Downloader : juce::ThreadWithProgressWindow
        {
            Downloader (StemSeparator::Model mm, std::function<void (bool, juce::String)> done)
                : ThreadWithProgressWindow ("Downloading the stem model...", true, true), model (mm), onDone (std::move (done)) {}
            void run() override
            {
                StemSeparator::modelsFolder().createDirectory();
                auto tmp = StemSeparator::modelFile (model).withFileExtension ("part");
                tmp.deleteFile();
                auto in = StemSeparator::modelUrl (model).createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                                                .withConnectionTimeoutMs (20000).withNumRedirectsToFollow (8));
                if (in == nullptr) { error = "Couldn't connect to Hugging Face. Check your internet connection."; return; }
                std::unique_ptr<juce::FileOutputStream> out (tmp.createOutputStream());
                if (out == nullptr) { error = "Couldn't write to " + tmp.getFullPathName(); return; }
                const auto total = in->getTotalLength();
                juce::HeapBlock<char> buf (1 << 16);
                juce::int64 done = 0;
                while (! in->isExhausted() && ! threadShouldExit())
                {
                    const int n = in->read (buf.getData(), 1 << 16);
                    if (n <= 0) break;
                    out->write (buf.getData(), (size_t) n); done += n;
                    if (total > 0) setProgress ((double) done / (double) total);
                    setStatusMessage (juce::String (done / (1024 * 1024)) + " MB" + (total > 0 ? " of " + juce::String (total / (1024 * 1024)) + " MB" : juce::String()));
                }
                out.reset();
                if (threadShouldExit()) { tmp.deleteFile(); error = "cancelled"; return; }
                if (done < 10 * 1024 * 1024 || (total > 0 && done != total)) { tmp.deleteFile(); error = "The download didn't complete. Please try again."; return; }
                tmp.moveFileTo (StemSeparator::modelFile (model));
            }
            void threadComplete (bool cancelled) override
            {
                auto cb = onDone; const bool ok = ! cancelled && error.isEmpty(); const auto err = error;
                juce::MessageManager::callAsync ([this] { delete this; });
                if (cb) cb (ok, err);
            }
            StemSeparator::Model model; juce::String error;
            std::function<void (bool, juce::String)> onDone;
        };
        auto* dl = new Downloader (m, [this, then] (bool ok, juce::String err)
        {
            modelDialogOpen = false;
            if (ok) then();
            else if (err.isNotEmpty() && err != "cancelled") juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Stem model", err);
        });
        dl->launchThread();
    });
}

void MainComponent::appAction (const juce::String& a, float v)
{
    if (a.startsWith ("deck") && a.endsWith (".load"))
    {
        const int d = juce::jlimit (0, 3, a.upToFirstOccurrenceOf (".", false, false).getTrailingIntValue() - 1);
        auto f = libraryView.selectedFile();
        if (f.existsAsFile()) loadToDeck (d, f, true);
    }
    else if (a == "app.browseUp") libraryView.browse (-1);
    else if (a == "app.browseDown") libraryView.browse (1);
    else if (a == "app.browse") libraryView.browse ((int) v);
    else if (a == "app.automix") automix.setEnabled (! automix.isEnabled());
    else if (a == "app.phraseSync") engine.phraseSync.store (! engine.phraseSync.load());
    else if (a == "app.record") toggleRecording();
    else if (a.startsWith ("app.looper") && a != "app.looperClear") engine.looper.press (a.getTrailingIntValue() - 1);
    else if (a == "app.looperClear") engine.looper.clearAll();
    else if (a == "app.link")
    {
        engine.link.enable (! engine.link.isEnabled());
        props.getUserSettings()->setValue ("linkOn", engine.link.isEnabled());
    }
    else if (a == "app.vst1" || a == "app.vst2") vstRack.toggle (a.getTrailingIntValue() - 1);
    else if (a == "app.fusion")
    {
        engine.xfFusion.store (! engine.xfFusion.load());
        props.getUserSettings()->setValue ("xfFusion", engine.xfFusion.load());
    }
    else if (a == "app.fxStem")
    {
        const int s = engine.beatStem.load() + 1;
        engine.beatStem.store (s > 2 ? -1 : s);
    }
    static const char* names[] { "FX: WHOLE", "FX: VOCAL", "FX: INST", "FX: DRUMS" };
    fxStemKey.text = names[juce::jlimit (0, 3, engine.beatStem.load() + 1)];
    fusionKey.repaint(); fxStemKey.repaint();
}

void MainComponent::openMidiLearn()
{
    struct LearnView : juce::Component, private juce::ListBoxModel, private juce::Timer
    {
        explicit LearnView (MidiLearn& m) : learn (m)
        {
            list.setRowHeight (24);
            list.setColour (juce::ListBox::backgroundColourId, Theme::panel);
            addAndMakeVisible (list);
            clearAll.setButtonText ("Clear all");
            clearAll.onClick = [this] { learn.clearAll(); list.repaint(); };
            addAndMakeVisible (clearAll);
            learn.onLearned = [this] { list.repaint(); };
            setSize (620, 640);
            startTimerHz (4);
        }
        ~LearnView() override { learn.onLearned = nullptr; learn.learn ({}); }
        int getNumRows() override { return (int) MidiLearn::actions().size(); }
        void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
        {
            const auto& a = MidiLearn::actions()[(size_t) row];
            const bool learning = learn.learningAction() == a.id;
            g.fillAll (learning ? Theme::yellow.withAlpha (0.25f) : (selected ? juce::Colour (0xff1c4f9c) : (row % 2 ? Theme::panel : Theme::bg)));
            g.setColour (Theme::text);
            g.setFont (Theme::ui (12.0f));
            g.drawText (a.name, 10, 0, w / 2 - 10, h, juce::Justification::centredLeft, true);
            const auto d = learning ? juce::String ("Press or move a control...") : learn.describe (a.id);
            g.setColour (learning ? Theme::yellow : (d.isEmpty() ? Theme::textFaint : Theme::green));
            g.drawText (d.isEmpty() ? juce::String ("default") : d, w / 2, 0, w / 2 - 10, h, juce::Justification::centredLeft, true);
        }
        void listBoxItemClicked (int row, const juce::MouseEvent& e) override
        {
            const auto& a = MidiLearn::actions()[(size_t) row];
            if (e.mods.isPopupMenu()) learn.clear (a.id);
            else learn.learn (learn.learningAction() == a.id ? juce::String() : a.id);
            list.repaint();
        }
        void timerCallback() override { repaint (0, 0, getWidth(), 40); }
        void paint (juce::Graphics& g) override
        {
            g.fillAll (Theme::panel);
            g.setColour (Theme::gold);
            g.setFont (Theme::ui (15.0f, true));
            g.drawText ("MIDI LEARN", 14, 6, 200, 20, juce::Justification::centredLeft);
            g.setColour (Theme::textDim);
            g.setFont (Theme::ui (11.0f));
            auto devs = learn.openDevices();
            devs.insert (0, "DDJ-1000");
            g.drawText ("Click an action, then press / move a control. Right-click clears it.   Listening on: " + devs.joinIntoString (", "),
                        14, 26, getWidth() - 28, 16, juce::Justification::centredLeft, true);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (10);
            r.removeFromTop (38);
            clearAll.setBounds (r.removeFromBottom (28).removeFromRight (110));
            r.removeFromBottom (6);
            list.setBounds (r);
        }
        MidiLearn& learn;
        juce::ListBox list { "actions", this };
        juce::TextButton clearAll;
    };
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new LearnView (midiLearn));
    o.dialogTitle = "Vega Productions DJ - MIDI Learn";
    o.dialogBackgroundColour = Theme::panel;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = true;
    o.launchAsync();
}

void MainComponent::setDetached (bool d)
{
    if (d == detached) return;
    auto* settingsFile = props.getUserSettings();
    if (d)
    {
        removeChildComponent (&libraryView);
        browserHost.addAndMakeVisible (libraryView);
        browserWindow = std::make_unique<BrowserWindow> ([this] { juce::MessageManager::callAsync ([this] { setDetached (false); }); });
        browserWindow->setUsingNativeTitleBar (true);
        browserWindow->setContentNonOwned (&browserHost, false);
        browserWindow->setResizable (true, true);
        browserWindow->setResizeLimits (500, 300, 10000, 10000);
        const auto state = settingsFile->getValue ("browserWindow");
        if (state.isEmpty() || ! browserWindow->restoreWindowStateFromString (state))
            browserWindow->centreWithSize (1200, 720);
        browserWindow->setVisible (true);
        browserWindow->toFront (true);
    }
    else
    {
        if (browserWindow != nullptr)
            settingsFile->setValue ("browserWindow", browserWindow->getWindowStateAsString());
        browserWindow.reset();
        browserHost.removeChildComponent (&libraryView);
        addAndMakeVisible (libraryView);
    }
    detached = d;
    settingsFile->setValue ("browserDetached", detached);
    resized();
    repaint();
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
            library.applyMeta (f, t->title, t->artist);
            if (! library.applyCache (*t))
            {
                analysis::detectBeats (*t);
                analysis::detectKey (*t);
            }
            if (t->energy <= 0) analysis::computeEnergy (*t);
            analysis::computeWaveform (*t);
            t->phrases = analysis::detectPhrases (*t);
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
            const auto info = library.infoFor (f);
            library.updateTrackInfo (info);
            library.addToHistory (info);
            library.save();
            if (stems.isReady (f)) loadStemsFor (d);
            else if (autoStems && ! stemModelDeclined) prepareStems (f, true);
        });
    });
}

void MainComponent::toggleRecording()
{
    if (engine.isRecording()) { finishRecording(); return; }
    auto dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Vega Productions DJ Recordings");
    auto f = dir.getChildFile ("Vega DJ Set " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S") + ".wav");
    mixLog.start();
    engine.startRecording (f);
}

void MainComponent::finishRecording()
{
    const auto f = engine.recordingFile;
    engine.stopRecording();     // closes the WAV
    auto markers = mixLog.markers;
    if (markers.empty() || ! f.existsAsFile()) return;
    const bool ok = mixmarkers::writeAll (f, markers, f.getFileNameWithoutExtension(), true);
    const int n = (int) markers.size();
    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Recording saved",
        f.getFileName() + "\n\n" + juce::String (n) + (n == 1 ? " track marker" : " track markers")
        + (ok ? " written into the WAV, plus:\n  " : " (some files couldn't be written), plus:\n  ")
        + f.withFileExtension ("cue").getFileName() + "  (burn a continuous CD with track numbers + names)\n  "
        + f.getFileNameWithoutExtension() + " Tracklist.txt\n\nFolder: " + f.getParentDirectory().getFullPathName());
}

void MainComponent::openCueSheetTool()
{
    cueChooser = std::make_unique<juce::FileChooser> ("WAV with markers (e.g. exported from FL Studio)",
        juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Vega Productions DJ Recordings"), "*.wav");
    cueChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
    {
        const auto f = fc.getResult();
        if (! f.existsAsFile()) return;
        double sr = 0;
        auto markers = mixmarkers::readFromWav (f, sr);
        if (markers.empty())
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "No markers in this WAV",
                f.getFileName() + " has no markers.\n\nIn FL Studio: add a time marker in the Playlist at the start of each song "
                "(name it \"Artist - Title\"), then export the WAV - FL writes the markers into it.");
            return;
        }
        const bool ok = mixmarkers::writeAll (f, markers, f.getFileNameWithoutExtension(), false);
        juce::String list = mixmarkers::tracklist (markers);
        juce::AlertWindow::showMessageBoxAsync (ok ? juce::MessageBoxIconType::InfoIcon : juce::MessageBoxIconType::WarningIcon,
            ok ? "CD cue sheet made" : "Couldn't write the cue sheet",
            f.withFileExtension ("cue").getFileName() + "\n\n" + list.substring (0, 1500));
    });
}

juce::File MainComponent::pluginListFile()
{
    return props.getUserSettings()->getFile().getSiblingFile ("vst3-plugins.xml");
}

void MainComponent::scanPlugins (std::function<void()> then, bool retrySkipped)
{
    struct Scan : juce::ThreadWithProgressWindow
    {
        Scan (VstRack& r, juce::StringArray f) : juce::ThreadWithProgressWindow ("Scanning VST3 plug-ins...", true, true), rack (r), folders (std::move (f)) {}
        void run() override
        {
            rack.scan (folders, juce::File::getSpecialLocation (juce::File::currentExecutableFile), [this] (float p, const juce::String& file)
            {
                setProgress (p);
                setStatusMessage (juce::File (file).getFileName());
                return ! threadShouldExit();
            }, save, retry);
        }
        void threadComplete (bool) override { if (done) done(); }
        VstRack& rack;
        juce::StringArray folders;
        std::function<void()> done, save;
        bool retry = false;
    };
    auto folders = juce::StringArray::fromTokens (props.getUserSettings()->getValue ("vstFolders"), ";", {});
    auto* s = new Scan (vstRack, folders);
    s->retry = retrySkipped;
    s->save = [this] { if (auto xml = vstRack.known.createXml()) xml->writeTo (pluginListFile()); };
    s->done = [this, s, then]
    {
        if (auto xml = vstRack.known.createXml()) xml->writeTo (pluginListFile());
        juce::MessageManager::callAsync ([s] { delete s; });
        if (then) then();
    };
    s->launchThread();
}

void MainComponent::openPluginEditor (int unit)
{
    auto* p = vstRack.instance (unit);
    if (p == nullptr) return;
    auto& w = editorWindows[(size_t) unit];
    if (w != nullptr) { w->toFront (true); return; }
    struct EditorWindow : juce::DocumentWindow
    {
        EditorWindow (const juce::String& title, std::function<void()> c)
            : juce::DocumentWindow (title, Theme::panel, juce::DocumentWindow::closeButton), onClose (std::move (c)) {}
        void closeButtonPressed() override { if (onClose) juce::MessageManager::callAsync (onClose); }
        std::function<void()> onClose;
    };
    w = std::make_unique<EditorWindow> ("VST FX " + juce::String (unit + 1) + " - " + p->getName(),
                                        [this, unit] { editorWindows[(size_t) unit].reset(); });
    w->setUsingNativeTitleBar (true);
    juce::AudioProcessorEditor* ed = p->hasEditor() ? p->createEditorIfNeeded() : nullptr;
    if (ed == nullptr) ed = new juce::GenericAudioProcessorEditor (*p);
    w->setContentOwned (ed, true);
    w->setResizable (ed->isResizable(), false);
    w->centreWithSize (w->getWidth(), w->getHeight());
    w->setVisible (true);
}

void MainComponent::openVstRack()
{
    if (rackWindow != nullptr) { rackWindow->toFront (true); return; }
    struct RackView : juce::Component, private juce::Timer
    {
        RackView (MainComponent& m) : main (m), rack (m.vstRack)
        {
            for (int u = 0; u < VstRack::numUnits; ++u)
            {
                auto& r = rows[(size_t) u];
                r.plugin.onClick = [this, u] { choose (u); };
                for (auto* n : { "CH1", "CH2", "CH3", "CH4", "MASTER" }) r.target.addItem (n, r.target.getNumItems() + 1);
                r.target.setSelectedId (rack.units[(size_t) u].target.load() + 1, juce::dontSendNotification);
                r.target.onChange = [this, u] { rack.units[(size_t) u].target.store (rows[(size_t) u].target.getSelectedId() - 1); };
                r.on = std::make_unique<ui::Key> ("ON", Theme::green);
                r.on->isOn = [this, u] { return rack.units[(size_t) u].on.load() && rack.instance (u) != nullptr; };
                r.on->onDown = [this, u] { if (rack.instance (u) != nullptr) rack.toggle (u); };
                r.edit.setButtonText ("EDIT");
                r.edit.onClick = [this, u] { main.openPluginEditor (u); };
                r.remove.setButtonText ("REMOVE");
                r.remove.onClick = [this, u] { rack.unload (u); refresh(); };
                for (juce::Component* c : std::initializer_list<juce::Component*> { &r.plugin, &r.target, r.on.get(), &r.edit, &r.remove }) addAndMakeVisible (c);
            }
            scan.setButtonText ("Scan for VST3 plug-ins");
            scan.onClick = [this]
            {
                if (rack.skippedCount() == 0) { main.scanPlugins ([this] { refresh(); }); return; }
                juce::PopupMenu m;
                m.addItem (1, "Scan for new plug-ins");
                m.addItem (2, "Rescan, and retry the " + juce::String (rack.skippedCount()) + " skipped");
                m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&scan), [this] (int r)
                {
                    if (r > 0) main.scanPlugins ([this] { refresh(); }, r == 2);
                });
            };
            folder.setButtonText ("Add folder...");
            folder.onClick = [this]
            {
                chooser = std::make_unique<juce::FileChooser> ("Folder with VST3 plug-ins");
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& fc)
                {
                    if (! fc.getResult().isDirectory()) return;
                    auto* p = main.props.getUserSettings();
                    auto f = juce::StringArray::fromTokens (p->getValue ("vstFolders"), ";", {});
                    f.addIfNotAlreadyThere (fc.getResult().getFullPathName());
                    f.removeEmptyStrings();
                    p->setValue ("vstFolders", f.joinIntoString (";"));
                    main.scanPlugins ([this] { refresh(); });
                });
            };
            addAndMakeVisible (scan); addAndMakeVisible (folder);
            setSize (640, 60 + VstRack::numUnits * 44 + 56);
            refresh();
            startTimerHz (4);
        }
        void timerCallback() override { refresh(); }
        void refresh()
        {
            for (int u = 0; u < VstRack::numUnits; ++u)
            {
                auto& r = rows[(size_t) u];
                const auto n = rack.name (u);
                r.plugin.setButtonText (n.isNotEmpty() ? n : "Choose plug-in...");
                r.edit.setEnabled (n.isNotEmpty()); r.remove.setEnabled (n.isNotEmpty());
                r.on->repaint();
            }
            repaint();
        }
        void choose (int u)
        {
            juce::PopupMenu m;
            auto types = rack.known.getTypes();
            std::sort (types.begin(), types.end(), [] (const auto& a, const auto& b) { return a.manufacturerName + a.name < b.manufacturerName + b.name; });
            std::map<juce::String, juce::PopupMenu> byMaker;
            int id = 1;
            for (auto& t : types) { if (! t.isInstrument) byMaker[t.manufacturerName].addItem (id, t.name); ++id; }
            for (auto& [maker, sub] : byMaker) m.addSubMenu (maker.isNotEmpty() ? maker : juce::String ("Other"), sub);
            if (byMaker.empty()) m.addItem (-1, "No plug-ins yet - press Scan for VST3 plug-ins", false);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&rows[(size_t) u].plugin), [this, u, types] (int r)
            {
                if (r <= 0 || r > types.size()) return;
                rack.load (u, types.getReference (r - 1), [this] (const juce::String& err)
                {
                    if (err.isNotEmpty()) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "VST FX", err);
                    refresh();
                });
            });
        }
        void resized() override
        {
            auto a = getLocalBounds().reduced (16);
            a.removeFromTop (28);
            for (auto& r : rows)
            {
                auto row = a.removeFromTop (34);
                row.removeFromLeft (70);
                r.remove.setBounds (row.removeFromRight (74).reduced (0, 3)); row.removeFromRight (6);
                r.edit.setBounds (row.removeFromRight (56).reduced (0, 3)); row.removeFromRight (6);
                r.on->setBounds (row.removeFromRight (44).reduced (0, 3)); row.removeFromRight (6);
                r.target.setBounds (row.removeFromRight (92).reduced (0, 3)); row.removeFromRight (6);
                r.plugin.setBounds (row.reduced (0, 3));
                a.removeFromTop (10);
            }
            auto f = getLocalBounds().reduced (16).removeFromBottom (30);
            scan.setBounds (f.removeFromLeft (190)); f.removeFromLeft (8);
            folder.setBounds (f.removeFromLeft (120));
        }
        void paint (juce::Graphics& g) override
        {
            g.fillAll (Theme::panel);
            auto a = getLocalBounds().reduced (16);
            g.setColour (Theme::textDim);
            g.setFont (Theme::ui (11.0f, true));
            g.drawText ("VST3 EFFECTS  -  each unit runs on a channel (after the fader) or on the master, in time with the master tempo",
                        a.removeFromTop (20), juce::Justification::centredLeft, true);
            a.removeFromTop (8);
            for (int u = 0; u < VstRack::numUnits; ++u)
            {
                g.setColour (Theme::text);
                g.drawText ("FX " + juce::String (u + 1), a.removeFromTop (34).removeFromLeft (64), juce::Justification::centredLeft);
                a.removeFromTop (10);
            }
            g.setColour (Theme::textDim);
            g.setFont (Theme::ui (10.5f));
            g.drawText (juce::String (rack.known.getNumTypes()) + " plug-ins" + (rack.skippedCount() > 0 ? ", " + juce::String (rack.skippedCount()) + " skipped (crashed or not usable)" : juce::String()),
                        getLocalBounds().reduced (16).removeFromBottom (30).withTrimmedLeft (330), juce::Justification::centredRight, true);
        }
        struct Row { juce::TextButton plugin, edit, remove; juce::ComboBox target; std::unique_ptr<ui::Key> on; };
        MainComponent& main;
        VstRack& rack;
        std::array<Row, VstRack::numUnits> rows;
        juce::TextButton scan, folder;
        std::unique_ptr<juce::FileChooser> chooser;
    };
    struct RackWindow : juce::DocumentWindow
    {
        RackWindow (std::function<void()> c) : juce::DocumentWindow ("Vega Productions DJ - VST FX", Theme::panel, juce::DocumentWindow::closeButton), onClose (std::move (c)) {}
        void closeButtonPressed() override { if (onClose) juce::MessageManager::callAsync (onClose); }
        std::function<void()> onClose;
    };
    rackWindow = std::make_unique<RackWindow> ([this] { rackWindow.reset(); });
    rackWindow->setUsingNativeTitleBar (true);
    rackWindow->setContentOwned (new RackView (*this), true);
    rackWindow->centreWithSize (rackWindow->getWidth(), rackWindow->getHeight());
    rackWindow->setVisible (true);
    if (vstRack.known.getNumTypes() == 0 && vstRack.skippedCount() == 0) scanPlugins ({});
}

void MainComponent::exportUsb (int preselect)
{
    struct ExportView : juce::Component
    {
        ExportView (MainComponent& m, int pre) : main (m)
        {
            auto& lib = main.library;
            for (int i = 0; i < (int) lib.playlists.size(); ++i)
            {
                auto* t = toggles.add (new juce::ToggleButton (lib.playlists[(size_t) i].name + "   (" + juce::String ((int) lib.playlists[(size_t) i].files.size()) + ")"));
                t->setToggleState (i == pre || (pre < 0 && lib.playlists.size() == 1), juce::dontSendNotification);
                list.addAndMakeVisible (t);
            }
            whole.setButtonText ("Whole collection  (" + juce::String ((int) lib.tracks.size()) + " tracks, as one playlist)");
            list.addAndMakeVisible (whole);
            viewport.setViewedComponent (&list, false);
            addAndMakeVisible (viewport);
            drive.setButtonText ("Choose the USB drive...");
            drive.onClick = [this]
            {
                chooser = std::make_unique<juce::FileChooser> ("USB drive for the CDJs (FAT32 or exFAT)", target);
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& fc)
                {
                    if (fc.getResult().isDirectory()) { target = fc.getResult(); repaint(); }
                });
            };
            go.setButtonText ("Export");
            go.onClick = [this] { start(); };
            cancel.setButtonText ("Cancel");
            cancel.onClick = [this] { if (auto* w = findParentComponentOfClass<juce::DialogWindow>()) w->exitModalState (0); };
            for (auto* b : { &drive, &go, &cancel }) addAndMakeVisible (b);
            setSize (560, 460);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (16);
            r.removeFromTop (48);
            auto bottom = r.removeFromBottom (32);
            cancel.setBounds (bottom.removeFromRight (90)); bottom.removeFromRight (8);
            go.setBounds (bottom.removeFromRight (110));
            r.removeFromBottom (10);
            auto d = r.removeFromBottom (30);
            drive.setBounds (d.removeFromLeft (190));
            infoArea = r.removeFromBottom (40);
            viewport.setBounds (r.withTrimmedBottom (6));
            int y = 0;
            for (auto* t : toggles) { t->setBounds (0, y, r.getWidth() - 16, 26); y += 26; }
            whole.setBounds (0, y + 6, r.getWidth() - 16, 26);
            list.setSize (r.getWidth() - 12, y + 40);
        }
        void paint (juce::Graphics& g) override
        {
            g.fillAll (Theme::panel);
            auto r = getLocalBounds().reduced (16);
            g.setColour (Theme::gold);
            g.setFont (Theme::ui (16.0f, true));
            g.drawText ("EXPORT TO USB FOR CDJs", r.removeFromTop (24), juce::Justification::centredLeft);
            g.setColour (Theme::textDim);
            g.setFont (Theme::ui (11.0f));
            g.drawText ("Playlists go into a VEGA DJ folder on the stick, with beat grids, hot cues, memory cues and waveforms.", r.removeFromTop (20), juce::Justification::centredLeft, true);
            auto info = infoArea;
            g.setColour (target.isDirectory() ? Theme::text : Theme::textDim);
            g.drawText (target.isDirectory() ? "To: " + target.getFullPathName() : juce::String ("No drive chosen yet"), info.removeFromTop (20), juce::Justification::centredLeft, true);
            g.setColour (Theme::textFaint);
            g.drawText ("A stick rekordbox already exported to is added to - nothing on it is removed.", info, juce::Justification::centredLeft, true);
        }
        void start()
        {
            std::vector<usb::Playlist> pls;
            auto& lib = main.library;
            for (int i = 0; i < toggles.size(); ++i)
                if (toggles[i]->getToggleState() && i < (int) lib.playlists.size())
                    pls.push_back ({ lib.playlists[(size_t) i].name, lib.playlists[(size_t) i].files });
            if (whole.getToggleState())
            {
                usb::Playlist all { "Collection", {} };
                for (auto& t : lib.tracks) all.files.push_back (t.file);
                pls.push_back (std::move (all));
            }
            if (pls.empty()) { juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "USB export", "Tick at least one playlist."); return; }
            if (! target.isDirectory()) { juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "USB export", "Choose the USB drive first."); return; }
            struct Job : juce::ThreadWithProgressWindow
            {
                Job (MainComponent& m, juce::File t, std::vector<usb::Playlist> p)
                    : juce::ThreadWithProgressWindow ("Exporting to USB...", true, true), main (m), target (std::move (t)), pls (std::move (p)) {}
                void run() override
                {
                    result = usb::exportPlaylists (target, pls, main.library, main.engine.formats, usb::helperExecutable(),
                                                   [this] (double p, const juce::String& s) { setProgress (p); setStatusMessage (s); return ! threadShouldExit(); });
                }
                void threadComplete (bool) override
                {
                    auto r = result;
                    juce::MessageManager::callAsync ([r, this]
                    {
                        juce::String msg;
                        if (r.ok) msg << r.tracks << " tracks and " << r.playlists << " playlists on the stick (" << r.copied << " files copied).\n"
                                      << "Eject the drive before unplugging it.";
                        else msg << "The export didn't finish: " << r.error;
                        if (! r.warnings.isEmpty()) msg << "\n\n" << r.warnings.joinIntoString ("\n");
                        juce::AlertWindow::showMessageBoxAsync (r.ok ? juce::MessageBoxIconType::InfoIcon : juce::MessageBoxIconType::WarningIcon, "USB export", msg);
                        main.library.save();
                        delete this;
                    });
                }
                MainComponent& main;
                juce::File target;
                std::vector<usb::Playlist> pls;
                usb::Result result;
            };
            main.props.getUserSettings()->setValue ("usbTarget", target.getFullPathName());
            (new Job (main, target, std::move (pls)))->launchThread();
            if (auto* w = findParentComponentOfClass<juce::DialogWindow>()) w->exitModalState (1);
        }
        MainComponent& main;
        juce::OwnedArray<juce::ToggleButton> toggles;
        juce::ToggleButton whole;
        juce::Component list;
        juce::Viewport viewport;
        juce::TextButton drive, go, cancel;
        juce::Rectangle<int> infoArea;
        juce::File target;
        std::unique_ptr<juce::FileChooser> chooser;
    };
    auto* v = new ExportView (*this, preselect);
    v->target = juce::File (props.getUserSettings()->getValue ("usbTarget"));
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (v);
    o.dialogTitle = "Vega Productions DJ - USB export";
    o.dialogBackgroundColour = Theme::panel;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}

void MainComponent::openSettings()
{
    juce::DialogWindow::LaunchOptions o;
    auto* sc = new SettingsComponent (engine, *props.getUserSettings(), ctl, stems, autoStems);
    sc->openLearn = [this] { openMidiLearn(); };
    o.content.setOwned (sc);
    o.dialogTitle = "Vega Productions DJ - Settings";
    o.dialogBackgroundColour = Theme::panel;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}

void MainComponent::timerCallback()
{
    engine.releaseRetired();
    if (++dropoutTick % 30 == 0) engine.pollDropouts();
    if (dropoutTick % 45 == 0)   // headphones plugged in / output picked in the Windows sound menu
        if (auto now = engine.followSystemDefault(); now.isNotEmpty()) skin.toast ("Sound now on " + now);
    // playing on the fallback output and the DDJ just (re)connected: go back to the device the user chose
    {
        const bool c = ctl.connected.load();
        if (c && ! ddjWasConnected && engine.fallbackDevice.isNotEmpty() && engine.retryPreferred())
            if (auto* dev = engine.deviceManager.getCurrentAudioDevice()) skin.toast ("Audio back on " + dev->getName());
        ddjWasConnected = c;
    }
    // track markers for the recording: follow the deck you can hear the most
    if (engine.isRecording() && ++markerTick % 3 == 0)
    {
        int loud = -1; float best = 0.03f;   // about -30 dB
        for (int d = 0; d < 4; ++d)
        {
            const auto& dk = *engine.decks[(size_t) d];
            const float pk = engine.channels[(size_t) d].peak.load();
            if (dk.playing.load() && dk.track() != nullptr && pk > best) { best = pk; loud = d; }
        }
        if (loud >= 0)
        {
            auto t = engine.decks[(size_t) loud]->track();
            mixLog.update (engine.recordingSeconds(), t->file.getFullPathName(), t->artist,
                           t->title.isNotEmpty() ? t->title : t->file.getFileNameWithoutExtension());
        }
        else mixLog.update (engine.recordingSeconds(), {}, {}, {});
    }
    vstRack.releaseRetired();
    {
        const int peers = engine.link.isEnabled() ? engine.link.peers() : 0;
        const juce::String lt = peers > 0 ? "LINK " + juce::String (peers) : "LINK";
        if (linkKey.text != lt) { linkKey.text = lt; linkKey.repaint(); }
    }
    for (int d = 0; d < 4; ++d)
    {
        const auto gc = engine.decks[(size_t) d]->gridCounter.load();
        if (gc != lastGrid[(size_t) d])
        {
            lastGrid[(size_t) d] = gc;
            gridDirtyAt[(size_t) d] = juce::Time::getMillisecondCounter();
            if (auto t = engine.decks[(size_t) d]->track()) t->phrases = analysis::detectPhrases (*t);   // phrases follow the grid
        }
        if (gridDirtyAt[(size_t) d] != 0 && juce::Time::getMillisecondCounter() - gridDirtyAt[(size_t) d] > 1500)
        {
            gridDirtyAt[(size_t) d] = 0;
            saveCues (d);
            library.save();
        }
    }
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
    if (showMixer) miniMixer.repaint();
    samplerView.repaint();
    bool anyPlaying = false;
    for (auto& d : engine.decks) anyPlaying |= d->playing.load();
    library.pauseAnalysis.store (anyPlaying);
    libraryView.repaint (libraryView.getLocalBounds().removeFromTop (40));
    repaint (topBar);
}

void MainComponent::resized()
{
    auto r = getLocalBounds();
    topBar = r.removeFromTop (30);
    {
        auto t = topBar.reduced (6, 4);
        t.removeFromRight (64);    // clock
        settings.setBounds (t.removeFromRight (70)); t.removeFromRight (4);
        rec.setBounds (t.removeFromRight (44)); t.removeFromRight (4);
        detachKey.setBounds (t.removeFromRight (60)); t.removeFromRight (4);
        libraryBig.setBounds (t.removeFromRight (62)); t.removeFromRight (4);
        mixerKey.setBounds (t.removeFromRight (54)); t.removeFromRight (4);
        if (edition::controller()) skinKey.setVisible (false); else { skinKey.setBounds (t.removeFromRight (84)); t.removeFromRight (12); }
        fourDecks.setBounds (t.removeFromRight (58)); t.removeFromRight (3);
        twoDecks.setBounds (t.removeFromRight (58)); t.removeFromRight (12);
        phraseKey.setBounds (t.removeFromRight (90)); t.removeFromRight (4);
        automixKey.setBounds (t.removeFromRight (70)); t.removeFromRight (4);
        fxStemKey.setBounds (t.removeFromRight (76)); t.removeFromRight (4);
        fusionKey.setBounds (t.removeFromRight (74)); t.removeFromRight (4);
        vstKey.setBounds (t.removeFromRight (56)); t.removeFromRight (4);
        linkKey.setBounds (t.removeFromRight (64));
    }
    const bool libHere = ! detached;
    const bool big = bigLibrary && libHere;
    skin.setVisible (skinMode && ! big);
    waves.setVisible (! (skinMode && ! big));
    if (skinMode && ! big)
    {
        // CONTROLLER skin: the waveforms live in the jog screens; the controller, the library below it
        waves.setVisible (false);
        for (auto& d : deckViews) d->setVisible (false);
        mixer.setVisible (false);
        miniMixer.setVisible (false);
        samplerView.setVisible (false);
        const int minLib = libHere ? 190 : 0;
        const int skinH = juce::jmin (r.getHeight() - minLib, (int) (r.getWidth() / ControllerSkin::aspect()));
        skin.setBounds (r.removeFromTop (juce::jmax (200, skinH)));
        if (libHere) libraryView.setBounds (r);
        return;
    }
    int waveH = big ? (deckCount == 4 ? 4 * 32 : 2 * 44) : (deckCount == 4 ? 4 * 56 : 2 * 92);
    if (! libHere)   // browser in its own window: waveforms + decks take the whole screen
    {
        const int spare = r.getHeight() - 46;
        waveH = juce::jlimit (waveH, deckCount == 4 ? 4 * 100 : 2 * 160, spare * 45 / 100);
    }
    waves.setBounds (r.removeFromTop (waveH));

    int deckH = 0;
    if (! big)
    {
        const int want = deckCount == 4 ? 2 * 182 : 304;
        deckH = libHere ? juce::jmax (deckCount == 4 ? 250 : 200, juce::jmin (want, r.getHeight() - 240))
                        : r.getHeight() - 46;
    }
    auto row = r.removeFromTop (deckH);
    for (auto& d : deckViews) d->setVisible (false);
    mixer.setVisible (false);
    miniMixer.setVisible (deckH > 0 && showMixer);
    if (deckH > 0)
    {
        if (showMixer)
        {
            if (deckCount == 4) miniMixer.setChannels ({ 2, 0, 1, 3 });
            else miniMixer.setChannels ({ ctl.activeDeck[0].load(), ctl.activeDeck[1].load() });
            const int mixW = miniMixer.preferredWidth();
            const int side = (row.getWidth() - mixW) / 2;
            auto left = row.removeFromLeft (side);
            auto right = row.removeFromRight (side);
            miniMixer.setBounds (row);
            layoutDecks (left, right);
        }
        else
        {
            auto left = row.removeFromLeft (row.getWidth() / 2);
            layoutDecks (left, row);
        }
    }
    samplerView.setVisible (! big);
    if (! big)
        samplerView.setBounds (r.removeFromTop (46));
    if (libHere) libraryView.setBounds (r);
}

void MainComponent::layoutDecks (juce::Rectangle<int> left, juce::Rectangle<int> right)
{
    auto place = [this] (int d, juce::Rectangle<int> b) { deckViews[(size_t) d]->setBounds (b); deckViews[(size_t) d]->setVisible (true); };
    if (deckCount == 4)
    {
        place (0, left.removeFromTop (left.getHeight() / 2)); place (2, left);
        place (1, right.removeFromTop (right.getHeight() / 2)); place (3, right);
    }
    else
    {
        place (ctl.activeDeck[0].load(), left);
        place (ctl.activeDeck[1].load(), right);
    }
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (Theme::bg);
    auto t = topBar.reduced (12, 0).withRight (linkKey.getX() - 12);
    g.setColour (Theme::panel);
    g.fillRect (topBar);
    g.setColour (Theme::line);
    g.fillRect (topBar.withTop (topBar.getBottom() - 1));

    g.setColour (Theme::textDim);
    g.setFont (Theme::mono (12.0f, true));
    g.drawText (juce::Time::getCurrentTime().formatted ("%H:%M"), topBar.withTrimmedRight (10).removeFromRight (60), juce::Justification::centredRight);
    g.setFont (Theme::ui (12.5f, true));
    g.setColour (Theme::gold);
    g.drawText ("VEGA PRODUCTIONS", t.removeFromLeft (132), juce::Justification::centredLeft);
    g.setColour (Theme::text);
    g.drawText ("DJ  PERFORMANCE", t.removeFromLeft (120), juce::Justification::centredLeft);
    t.removeFromLeft (8);

    // master tempo
    const int m = engine.syncMasterDeck.load();
    g.setFont (Theme::mono (12.5f, true));
    g.setColour (m >= 0 ? Theme::text : Theme::textDim);
    g.drawText (engine.linkLeading.load() ? juce::String (engine.linkBpm.load(), 1) + " LINK"
                : m >= 0 ? juce::String (engine.decks[(size_t) m]->effBpm.load(), 1) + " BPM" : "--- BPM", t.removeFromLeft (110), juce::Justification::centredLeft);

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
    if (engine.dropouts.load() > 0)
    {
        audio << "  " << engine.dropouts.load() << (engine.dropouts.load() == 1 ? " dropout" : " dropouts");
        g.setColour (Theme::yellow);
    }
    g.drawText (audio, t.removeFromLeft (juce::jmin (360, juce::jmax (0, t.getWidth() - 390))), juce::Justification::centredLeft);
    if (automix.isEnabled())
    {
        auto am = t.removeFromRight (juce::jmin (420, t.getWidth())).reduced (0, 7);
        g.setColour (Theme::green.withAlpha (0.15f));
        g.fillRoundedRectangle (am.toFloat(), 3.0f);
        g.setColour (Theme::green);
        g.setFont (Theme::ui (11.0f, true));
        g.drawText (automix.statusText(), am.reduced (8, 0), juce::Justification::centredLeft, true);
    }
    else if (! showMixer)
    {
        static const char* chNames[] { "CH1", "CH2", "CH3", "CH4", "MASTER", "MIC", "SAMPLER" };
        static const char* colorNames[] { "FILTER", "D-ECHO", "PITCH", "NOISE", "SPACE", "CRUSH" };
        static const char* stemNames[] { "VOCAL", "INST", "DRUMS" };
        auto fxArea = t.removeFromRight (juce::jmin (380, t.getWidth())).reduced (0, 7);
        g.setColour (Theme::panel2);
        g.fillRoundedRectangle (fxArea.toFloat(), 3.0f);
        g.setFont (Theme::ui (11.0f, true));
        g.setColour (engine.beatOn.load() ? Theme::red : Theme::textDim);
        g.drawText ("BEAT FX  " + juce::String (fx::beatTypeName ((fx::BeatType) engine.beatType.load())) + "  " + fx::beatFractionName (engine.beatFrac.load())
                    + "  > " + chNames[juce::jlimit (0, 6, engine.beatChannel.load())]
                    + (engine.beatStem.load() >= 0 && engine.beatChannel.load() < 4 ? juce::String (" ") + stemNames[engine.beatStem.load()] : juce::String())
                    + (engine.beatOn.load() ? "  ON" : ""),
                    fxArea.reduced (8, 0), juce::Justification::centredLeft);
        g.setColour (Theme::accent);
        g.drawText ("COLOR " + juce::String (colorNames[juce::jlimit (0, 5, engine.colorType.load())]), fxArea.reduced (8, 0), juce::Justification::centredRight);
    }
    if (engine.isRecording())
    {
        const int s = (int) engine.recordingSeconds();
        g.setColour (Theme::red);
        g.setFont (Theme::mono (12.0f, true));
        g.drawText ("REC " + juce::String (s / 3600) + ":" + juce::String ((s / 60) % 60).paddedLeft ('0', 2) + ":" + juce::String (s % 60).paddedLeft ('0', 2),
                    t.removeFromLeft (120), juce::Justification::centredLeft);
    }
}

/*  Keyboard shortcuts (also listed in Settings):
      Left deck  Z cue (hold) · X play · C sync · A loop 4 / exit · S / D beat jump -4 / +4 · 1-4 hot cues A-D (Shift = delete)
      Right deck N cue (hold) · M play · , sync · J loop 4 / exit · K / L beat jump -4 / +4 · 7 8 9 0 hot cues A-D
      Browser    Up / Down select · Page Up / Down · Enter load to a free deck · Shift+Left / Right load to left / right deck
                 Ctrl+F search · Esc clear search · Ctrl+G suggested tracks
      App        Ctrl+R record · Ctrl+M mixer · Ctrl+D detach browser · Ctrl+L big library · Ctrl+2 / Ctrl+4 decks · F11 full screen · Ctrl+, settings  */
bool MainComponent::keyPressed (const juce::KeyPress& k)
{
    using C = Deck::Cmd;
    const int code = k.getKeyCode();
    const auto mods = k.getModifiers();
    const int left = deckCount == 4 ? 0 : ctl.activeDeck[0].load();
    const int right = deckCount == 4 ? 1 : ctl.activeDeck[1].load();
    auto& L = *engine.decks[(size_t) left];
    auto& R = *engine.decks[(size_t) right];

    if (mods.isCommandDown())
    {
        switch (code)
        {
            case 'F': libraryView.focusSearch(); return true;
            case 'G': libraryView.showSuggestions(); return true;
            case 'R': toggleRecording(); return true;
            case 'M': showMixer = ! showMixer; resized(); return true;
            case 'D': setDetached (! detached); return true;
            case 'L': bigLibrary = ! bigLibrary; resized(); return true;
            case '2': setDeckCount (2); return true;
            case '4': setDeckCount (4); return true;
            case ',': openSettings(); return true;
            default: break;
        }
    }
    if (code == juce::KeyPress::F11Key)
    {
        if (auto* w = findParentComponentOfClass<juce::ResizableWindow>()) w->setFullScreen (! w->isFullScreen());
        return true;
    }
    if (code == juce::KeyPress::upKey) { libraryView.browse (-1); return true; }
    if (code == juce::KeyPress::downKey) { libraryView.browse (1); return true; }
    if (code == juce::KeyPress::pageUpKey) { libraryView.browse (-15); return true; }
    if (code == juce::KeyPress::pageDownKey) { libraryView.browse (15); return true; }
    if (code == juce::KeyPress::returnKey) { auto f = libraryView.selectedFile(); if (f.existsAsFile()) loadToDeck (pickFreeDeck(), f, false); return true; }
    if (mods.isShiftDown() && (code == juce::KeyPress::leftKey || code == juce::KeyPress::rightKey))
    {
        auto f = libraryView.selectedFile();
        if (f.existsAsFile()) loadToDeck (code == juce::KeyPress::leftKey ? left : right, f, false);
        return true;
    }
    if (mods.isCommandDown() || mods.isAltDown()) return false;

    const bool shift = mods.isShiftDown();
    auto hot = [shift] (Deck& d, int i) { d.post (shift ? C::hotDelete : C::hotDown, i); d.post (C::hotUp, i); };
    switch (juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) code))
    {
        case 'Z': if (! cueKeyHeld[0]) { cueKeyHeld[0] = true; L.post (C::cueDown); } return true;
        case 'X': L.post (C::playToggle); return true;
        case 'C': engine.toggleSync (left); return true;
        case 'A': L.post (C::fourBeatExit); return true;
        case 'S': L.post (C::beatJump, 0, -4); return true;
        case 'D': L.post (C::beatJump, 0, 4); return true;
        case 'N': if (! cueKeyHeld[1]) { cueKeyHeld[1] = true; R.post (C::cueDown); } return true;
        case 'M': R.post (C::playToggle); return true;
        case ',': case '<': engine.toggleSync (right); return true;
        case 'J': R.post (C::fourBeatExit); return true;
        case 'K': R.post (C::beatJump, 0, -4); return true;
        case 'L': R.post (C::beatJump, 0, 4); return true;
        case '1': case '!': hot (L, 0); return true;
        case '2': case '@': hot (L, 1); return true;
        case '3': case '#': hot (L, 2); return true;
        case '4': case '$': hot (L, 3); return true;
        case '7': case '&': hot (R, 0); return true;
        case '8': case '*': hot (R, 1); return true;
        case '9': case '(': hot (R, 2); return true;
        case '0': case ')': hot (R, 3); return true;
        default: break;
    }
    return false;
}

bool MainComponent::keyStateChanged (bool)
{
    const int left = deckCount == 4 ? 0 : ctl.activeDeck[0].load();
    const int right = deckCount == 4 ? 1 : ctl.activeDeck[1].load();
    if (cueKeyHeld[0] && ! juce::KeyPress::isKeyCurrentlyDown ('Z') && ! juce::KeyPress::isKeyCurrentlyDown ('z'))
    { cueKeyHeld[0] = false; engine.decks[(size_t) left]->post (Deck::Cmd::cueUp); }
    if (cueKeyHeld[1] && ! juce::KeyPress::isKeyCurrentlyDown ('N') && ! juce::KeyPress::isKeyCurrentlyDown ('n'))
    { cueKeyHeld[1] = false; engine.decks[(size_t) right]->post (Deck::Cmd::cueUp); }
    return false;
}
