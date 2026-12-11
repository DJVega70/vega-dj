#pragma once
#include "DeckView.h"
#include "MixerView.h"
#include "LibraryView.h"
#include "Ddj1000.h"
#include "Stems.h"
#include "Automix.h"
#include "MidiLearn.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include "LibraryTools.h"
#include "ControllerSkin.h"
#include "MetaLookup.h"
#include "MixMarkers.h"

class MainComponent : public juce::Component, public juce::DragAndDropContainer, private juce::Timer, private juce::ChangeListener
{
public:
    MainComponent();
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    bool keyStateChanged (bool) override;

private:
    void timerCallback() override;
    void loadToDeck (int deck, const juce::File&, bool fromController);
    int pickFreeDeck() const;
    void setDeckCount (int);
    void openSettings();
    void openMidiLearn();
    void openVstRack();
    void exportUsb (int playlist);
    // TOOLS > Import music / Remove duplicate files (ToolsUI.cpp)
    void openImportMusic();
    void showImportPlan (std::shared_ptr<tools::ImportPlan>);
    void runImportPlan (std::shared_ptr<tools::ImportPlan>);
    void openRemoveDuplicates();
    void openFixMeta (juce::Array<juce::File>);
    void showFixMeta (std::shared_ptr<std::vector<metalookup::Result>>);
    void applyFixMeta (std::vector<metalookup::Result> chosen, std::vector<metalookup::Result> notFound, bool replaceArt);
    void runRemoveDuplicates (std::shared_ptr<std::vector<tools::DupGroup>>);
    void scanPlugins (std::function<void()> then, bool retrySkipped = false);
    void openPluginEditor (int unit);
    juce::File pluginListFile();
    void appAction (const juce::String&, float);
    void toggleRecording();
    void finishRecording();
    void openCueSheetTool();
    mixmarkers::Log mixLog;
    int markerTick = 0, dropoutTick = 0;
    bool ddjWasConnected = false;
    std::unique_ptr<juce::FileChooser> cueChooser;
    void saveCues (int deck);

    VegaLookAndFeel lnf;
    juce::ApplicationProperties props;
    Engine engine;
    Library library;
    StemManager stems { engine.formats };
    bool autoStems = true, stemModelDeclined = false, modelDialogOpen = false;
    std::array<bool, 4> stemsLoading {};
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void ensureStemModel (std::function<void()> then);
    void prepareStems (const juce::File&, bool urgent);
    void loadStemsFor (int deck);
    juce::String stemText (int deck) const;
    VstRack& vstRack { engine.vst };
    std::unique_ptr<juce::DocumentWindow> rackWindow;
    std::array<std::unique_ptr<juce::DocumentWindow>, VstRack::numUnits> editorWindows;
    MidiLearn midiLearn { engine };
    Ddj1000 ctl { engine };
    AutoMixer automix { engine };
    WaveformStack waves { engine };
    std::array<std::unique_ptr<DeckView>, 4> deckViews;
    MixerView mixer { engine };
    MiniMixer miniMixer { engine };
    LibraryView libraryView { library, engine };
    SamplerView samplerView { engine };
    ControllerSkin skin { engine, ctl };
    ui::Key skinKey { "CONTROLLER", Theme::gold };
    bool skinMode = false;
    ui::Key twoDecks { "2 DECKS", Theme::accent }, fourDecks { "4 DECKS", Theme::accent }, rec { "REC", Theme::red }, settings { "SETTINGS", Theme::accent },
            libraryBig { "LIBRARY", Theme::accent }, mixerKey { "MIXER", Theme::accent }, detachKey { "DETACH", Theme::accent }, phraseKey { "PHRASE SYNC", Theme::green }, automixKey { "AUTOMIX", Theme::green }, fusionKey { "XF FUSION", Theme::green }, fxStemKey { "FX: WHOLE", Theme::accent }, linkKey { "LINK", Theme::green }, vstKey { "VST FX", Theme::accent };
    juce::ThreadPool pool { juce::ThreadPoolOptions{}.withNumberOfThreads (2).withDesiredThreadPriority (juce::Thread::Priority::low) };   // analysis never beats the audio
    juce::VBlankAttachment vblank;
    int deckCount = 2;
    bool bigLibrary = false, showMixer = false;
    void layoutDecks (juce::Rectangle<int> left, juce::Rectangle<int> right);
    juce::Rectangle<int> topBar;

    // detachable browser
    struct BrowserHost : juce::Component, juce::DragAndDropContainer
    {
        void resized() override { if (auto* c = getChildComponent (0)) c->setBounds (getLocalBounds()); }
        bool keyPressed (const juce::KeyPress& k) override { return onKey ? onKey (k) : false; }
        std::function<bool (const juce::KeyPress&)> onKey;
    };
    struct BrowserWindow : juce::DocumentWindow
    {
        explicit BrowserWindow (std::function<void()> close)
            : juce::DocumentWindow ("Vega Productions DJ - Browser", Theme::bg, juce::DocumentWindow::allButtons), onClose (std::move (close)) {}
        void closeButtonPressed() override { if (onClose) onClose(); }
        std::function<void()> onClose;
    };
    BrowserHost browserHost;
    std::unique_ptr<BrowserWindow> browserWindow;
    bool detached = false;
    std::array<bool, 2> cueKeyHeld { false, false };
    void setDetached (bool);
    std::array<juce::uint32, 4> noticeUntil {}, lastGrid {}, gridDirtyAt {};
};
