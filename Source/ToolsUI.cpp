// TOOLS > Import music (high quality only) / Remove duplicate files - the dialogs (MainComponent members)
#include "MainComponent.h"
#include "LibraryTools.h"

namespace
{
    /** Background job with a progress window; done() runs on the message thread afterwards. */
    struct Job : juce::ThreadWithProgressWindow
    {
        Job (const juce::String& title) : juce::ThreadWithProgressWindow (title, true, true) {}
        std::function<void (Job&)> work;
        std::function<void (bool cancelled)> done;
        void run() override { if (work) work (*this); }
        void threadComplete (bool cancelled) override
        {
            auto d = done;
            juce::MessageManager::callAsync ([this, d, cancelled] { if (d) d (cancelled); delete this; });
        }
        bool report (double p, const juce::String& s) { setProgress (p); setStatusMessage (s); return ! threadShouldExit(); }
        tools::Progress progressFn() { return [this] (double p, const juce::String& s) { return report (p, s); }; }
    };

    struct Row { juce::Colour colour; juce::String tag, text, detail; };

    /** List of files with a coloured result tag and a reason line. */
    struct RowList : juce::ListBox, juce::ListBoxModel
    {
        std::vector<Row> rows;
        RowList() { setModel (this); setRowHeight (38); setColour (juce::ListBox::backgroundColourId, Theme::bg); }
        int getNumRows() override { return (int) rows.size(); }
        void paintListBoxItem (int r, juce::Graphics& g, int w, int h, bool) override
        {
            if (r < 0 || r >= (int) rows.size()) return;
            const auto& row = rows[(size_t) r];
            if (r % 2) g.fillAll (juce::Colour (0xff0e0e10));
            auto tag = juce::Rectangle<float> (8, 8, 86, 20);
            g.setColour (row.colour.withAlpha (0.18f)); g.fillRoundedRectangle (tag, 4.0f);
            g.setColour (row.colour); g.setFont (Theme::ui (10.0f, true));
            g.drawText (row.tag, tag, juce::Justification::centred);
            g.setColour (Theme::text); g.setFont (Theme::ui (12.0f, true));
            g.drawText (row.text, 104, 3, w - 110, 17, juce::Justification::centredLeft, true);
            g.setColour (Theme::textDim); g.setFont (Theme::ui (10.5f));
            g.drawText (row.detail, 104, 20, w - 110, 15, juce::Justification::centredLeft, true);
            g.setColour (Theme::line); g.drawHorizontalLine (h - 1, 0.0f, (float) w);
        }
    };

    juce::String gb (juce::int64 bytes)
    {
        if (bytes >= 1073741824) return juce::String (bytes / 1073741824.0, 2) + " GB";
        const double mb = bytes / 1048576.0;
        return (mb < 10.0 ? juce::String (mb, 1) : juce::String ((int) std::lround (mb))) + " MB";
    }

    void launchDialog (juce::Component* content, const juce::String& title)
    {
        juce::DialogWindow::LaunchOptions o;
        o.content.setOwned (content);
        o.dialogTitle = title;
        o.dialogBackgroundColour = Theme::panel;
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = true;
        o.launchAsync();
    }
    void closeDialog (juce::Component* c) { if (auto* w = c->findParentComponentOfClass<juce::DialogWindow>()) w->exitModalState (0); }
}

// =====================================================================  import
void MainComponent::openImportMusic()
{
    auto chooser = std::make_shared<juce::FileChooser> ("Folder with the music to import (a download, a record pool pack, a USB stick...)",
                                                        juce::File (props.getUserSettings()->getValue ("importFrom", juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Downloads").getFullPathName())));
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this, chooser] (const juce::FileChooser& fc)
    {
        const auto from = fc.getResult();
        if (! from.isDirectory()) return;
        props.getUserSettings()->setValue ("importFrom", from.getFullPathName());
        auto to = library.folders.isEmpty() ? juce::File::getSpecialLocation (juce::File::userMusicDirectory) : library.folders[0];
        const auto savedTo = juce::File (props.getUserSettings()->getValue ("importTo"));
        if (savedTo.isDirectory()) to = savedTo;
        auto plan = std::make_shared<tools::ImportPlan>();
        auto* job = new Job ("Checking the files...");
        auto tracks = library.tracks;
        const bool byArtist = props.getUserSettings()->getBoolValue ("importByArtist", false);
        job->work = [this, plan, from, to, tracks, byArtist] (Job& j) { *plan = tools::planImport (library, tracks, from, to, byArtist, true, 320, 256, j.progressFn()); };
        job->done = [this, plan] (bool cancelled)
        {
            if (cancelled) return;
            tools::assignDestinations (*plan, false);
            showImportPlan (plan);
        };
        job->launchThread();
    });
}

void MainComponent::showImportPlan (std::shared_ptr<tools::ImportPlan> plan)
{
    struct View : juce::Component
    {
        View (MainComponent& m, std::shared_ptr<tools::ImportPlan> p) : main (m), plan (std::move (p))
        {
            upgrade.setButtonText ("Swap in better versions of songs I have (my old copy goes to the Recycle Bin)");
            upgrade.onClick = [this] { tools::assignDestinations (*plan, upgrade.getToggleState()); refresh(); };
            byArtist.setButtonText ("One folder per artist");
            byArtist.setToggleState (plan->byArtist, juce::dontSendNotification);
            byArtist.onClick = [this] { plan->byArtist = byArtist.getToggleState(); main.props.getUserSettings()->setValue ("importByArtist", plan->byArtist); tools::assignDestinations (*plan, upgrade.getToggleState()); refresh(); };
            dest.onClick = [this]
            {
                chooser = std::make_unique<juce::FileChooser> ("Import into", plan->to);
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& fc)
                {
                    if (! fc.getResult().isDirectory()) return;
                    plan->to = fc.getResult();
                    main.props.getUserSettings()->setValue ("importTo", plan->to.getFullPathName());
                    tools::assignDestinations (*plan, upgrade.getToggleState());
                    refresh();
                });
            };
            go.onClick = [this] { main.runImportPlan (plan); closeDialog (this); };
            cancel.setButtonText ("Cancel");
            cancel.onClick = [this] { closeDialog (this); };
            for (juce::Component* c : std::initializer_list<juce::Component*> { &list, &upgrade, &byArtist, &dest, &go, &cancel }) addAndMakeVisible (c);
            setSize (900, 640);
            refresh();
        }
        void refresh()
        {
            using R = tools::ImportItem;
            list.rows.clear();
            for (auto& it : plan->items)
            {
                Row r;
                r.text = it.source.getFileName() + "   -   " + it.q.label();
                switch (it.result)
                {
                    case R::import:    r.tag = "IMPORT"; r.colour = Theme::green; r.detail = "to " + it.dest.getFullPathName(); break;
                    case R::upgrade:   r.tag = "SWAP IN"; r.colour = Theme::accent; r.detail = it.why; break;
                    case R::better:    r.tag = "BETTER"; r.colour = Theme::yellow; r.detail = it.why; break;
                    case R::duplicate: r.tag = "HAVE IT"; r.colour = Theme::textDim; r.detail = it.why; break;
                    case R::rejected:  r.tag = "NOT HI-Q"; r.colour = Theme::red; r.detail = it.why; break;
                }
                list.rows.push_back (r);
            }
            list.updateContent(); list.repaint();
            const int n = plan->count (R::import) + plan->count (R::upgrade);
            go.setButtonText (n > 0 ? "Import " + juce::String (n) + (n == 1 ? " file" : " files") : juce::String ("Nothing to import"));
            go.setEnabled (n > 0);
            upgrade.setEnabled (plan->count (R::better) + plan->count (R::upgrade) > 0);
            dest.setButtonText ("Into: " + plan->to.getFullPathName() + "   (change...)");
            repaint();
        }
        void paint (juce::Graphics& g) override
        {
            using R = tools::ImportItem;
            g.fillAll (Theme::panel);
            auto r = getLocalBounds().reduced (16);
            g.setColour (Theme::gold); g.setFont (Theme::ui (16.0f, true));
            g.drawText ("IMPORT MUSIC  -  HIGH QUALITY ONLY", r.removeFromTop (24), juce::Justification::centredLeft);
            g.setColour (Theme::text); g.setFont (Theme::ui (12.0f));
            g.drawText (juce::String (plan->count (R::import)) + " to import   -   " + juce::String (plan->count (R::upgrade) + plan->count (R::better)) + " better than yours   -   "
                        + juce::String (plan->count (R::duplicate)) + " you already have   -   " + juce::String (plan->count (R::rejected)) + " not good enough",
                        r.removeFromTop (20), juce::Justification::centredLeft);
            g.setColour (Theme::textDim); g.setFont (Theme::ui (11.0f));
            g.drawText ("Let in: MP3 320, AAC 256+, FLAC / WAV / AIFF / Apple Lossless (hi-res too).  From: " + plan->from.getFullPathName() + "  (left as it is)",
                        r.removeFromTop (18), juce::Justification::centredLeft, true);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (16);
            r.removeFromTop (68);
            auto bottom = r.removeFromBottom (32);
            cancel.setBounds (bottom.removeFromRight (100)); bottom.removeFromRight (8);
            go.setBounds (bottom.removeFromRight (180));
            r.removeFromBottom (8);
            dest.setBounds (r.removeFromBottom (28).withWidth (juce::jmin (r.getWidth(), 620)));
            r.removeFromBottom (4);
            auto t = r.removeFromBottom (26);
            byArtist.setBounds (t.removeFromRight (200));
            upgrade.setBounds (t);
            r.removeFromBottom (6);
            list.setBounds (r);
        }
        MainComponent& main;
        std::shared_ptr<tools::ImportPlan> plan;
        RowList list;
        juce::ToggleButton upgrade, byArtist;
        juce::TextButton dest, go, cancel;
        std::unique_ptr<juce::FileChooser> chooser;
    };
    launchDialog (new View (*this, plan), "Vega Productions DJ - Import music");
}

void MainComponent::runImportPlan (std::shared_ptr<tools::ImportPlan> plan)
{
    if (! plan->to.isDirectory() && ! plan->to.createDirectory()) return;
    auto result = std::make_shared<tools::ImportResult>();
    auto* job = new Job ("Importing...");
    job->work = [plan, result] (Job& j) { *result = tools::runImport (*plan, j.progressFn()); };
    job->done = [this, plan, result] (bool)
    {
        for (auto& r : result->relinks) library.relink (r.from, r.to, r.moveAnalysis);
        bool covered = false;
        for (auto& f : library.folders) covered |= plan->to == f || plan->to.isAChildOf (f);
        if (! covered) library.folders.add (plan->to);
        library.save();
        library.rescan();
        juce::String msg;
        msg << result->imported << (result->imported == 1 ? " track" : " tracks") << " imported";
        if (result->upgraded > 0) msg << ", " << result->upgraded << " swapped in for a better version (old copies are in the Recycle Bin)";
        msg << ".";
        if (! result->errors.isEmpty()) msg << "\n\n" << result->errors.joinIntoString ("\n");
        juce::AlertWindow::showMessageBoxAsync (result->errors.isEmpty() ? juce::MessageBoxIconType::InfoIcon : juce::MessageBoxIconType::WarningIcon, "Import music", msg);
    };
    job->launchThread();
}

// =====================================================================  duplicates
void MainComponent::openRemoveDuplicates()
{
    auto groups = std::make_shared<std::vector<tools::DupGroup>>();
    auto* job = new Job ("Looking for duplicates...");
    auto tracks = library.tracks;
    job->work = [this, groups, tracks] (Job& j) { *groups = tools::planDuplicates (library, tracks, true, j.progressFn()); };
    job->done = [this, groups] (bool cancelled)
    {
        if (cancelled) return;
        struct View : juce::Component
        {
            View (MainComponent& m, std::shared_ptr<std::vector<tools::DupGroup>> g) : main (m), groups (std::move (g))
            {
                sameSong.setButtonText ("Also different files of the same song (same artist + title + length) - keeps the best quality");
                sameSong.onClick = [this] { refresh(); };
                go.onClick = [this] { confirm(); };
                cancel.setButtonText ("Cancel");
                cancel.onClick = [this] { closeDialog (this); };
                for (juce::Component* c : std::initializer_list<juce::Component*> { &list, &sameSong, &go, &cancel }) addAndMakeVisible (c);
                setSize (900, 640);
                refresh();
            }
            std::vector<tools::DupGroup> chosen() const
            {
                std::vector<tools::DupGroup> v;
                for (auto& g : *groups) if (g.identical || sameSong.getToggleState()) v.push_back (g);
                return v;
            }
            void refresh()
            {
                list.rows.clear();
                files = 0; bytes = 0;
                for (auto& g : chosen())
                {
                    list.rows.push_back ({ Theme::green, "KEEP", g.keep.getFileName(), g.keep.getParentDirectory().getFullPathName() + (g.keepWhy.isNotEmpty() ? "   -   " + g.keepWhy : juce::String()) });
                    for (auto& f : g.remove)
                    {
                        list.rows.push_back ({ Theme::red, g.identical ? "REMOVE" : "REMOVE (SONG)", f.getFileName(),
                                               f.getParentDirectory().getFullPathName() + "   -   " + (g.identical ? "identical file" : quality::probe (f).label()) });
                        ++files;
                    }
                    bytes += g.bytes;
                }
                list.updateContent(); list.repaint();
                go.setButtonText (files > 0 ? "Remove " + juce::String (files) + (files == 1 ? " file" : " files") : juce::String ("No duplicates"));
                go.setEnabled (files > 0);
                repaint();
            }
            void confirm()
            {
                auto opts = juce::MessageBoxOptions::makeOptionsOkCancel (juce::MessageBoxIconType::QuestionIcon, "Remove duplicate files",
                    "Move " + juce::String (files) + (files == 1 ? " file (" : " files (") + gb (bytes) + ") to the Recycle Bin?\n\nPlaylists and cues move to the copies that stay. "
                    "Files on USB / external drives go to a \"_Duplicates removed\" folder instead.", "Remove", "Cancel", this);
                juce::AlertWindow::showAsync (opts, [this] (int r)
                {
                    if (r != 1) return;
                    main.runRemoveDuplicates (std::make_shared<std::vector<tools::DupGroup>> (chosen()));
                    closeDialog (this);
                });
            }
            void paint (juce::Graphics& g) override
            {
                g.fillAll (Theme::panel);
                auto r = getLocalBounds().reduced (16);
                g.setColour (Theme::gold); g.setFont (Theme::ui (16.0f, true));
                g.drawText ("REMOVE DUPLICATE FILES", r.removeFromTop (24), juce::Justification::centredLeft);
                g.setColour (Theme::text); g.setFont (Theme::ui (12.0f));
                g.drawText (juce::String (files) + (files == 1 ? " extra copy, " : " extra copies, ") + gb (bytes), r.removeFromTop (20), juce::Justification::centredLeft);
                g.setColour (Theme::textDim); g.setFont (Theme::ui (11.0f));
                g.drawText ("Kept: the copy in your playlists, then the one with cues, then the one already analysed (then the best quality).",
                            r.removeFromTop (18), juce::Justification::centredLeft, true);
            }
            void resized() override
            {
                auto r = getLocalBounds().reduced (16);
                r.removeFromTop (68);
                auto bottom = r.removeFromBottom (32);
                cancel.setBounds (bottom.removeFromRight (100)); bottom.removeFromRight (8);
                go.setBounds (bottom.removeFromRight (180));
                r.removeFromBottom (8);
                sameSong.setBounds (r.removeFromBottom (26));
                r.removeFromBottom (6);
                list.setBounds (r);
            }
            MainComponent& main;
            std::shared_ptr<std::vector<tools::DupGroup>> groups;
            RowList list;
            juce::ToggleButton sameSong;
            juce::TextButton go, cancel;
            int files = 0;
            juce::int64 bytes = 0;
        };
        launchDialog (new View (*this, groups), "Vega Productions DJ - Remove duplicate files");
    };
    job->launchThread();
}

void MainComponent::runRemoveDuplicates (std::shared_ptr<std::vector<tools::DupGroup>> groups)
{
    auto result = std::make_shared<tools::RemoveResult>();
    auto* job = new Job ("Removing duplicates...");
    job->work = [groups, result] (Job& j) { *result = tools::removeDuplicates (*groups, j.progressFn()); };
    job->done = [this, result] (bool)
    {
        for (auto& r : result->relinks) library.relink (r.from, r.to, r.moveAnalysis);
        library.save();
        library.rescan();
        juce::String msg;
        msg << result->removed << (result->removed == 1 ? " file" : " files") << " removed (" << gb (result->bytes) << " freed).";
        if (result->usedTrash) msg << "\nChanged your mind? They're in the Recycle Bin.";
        if (! result->movedTo.isEmpty()) msg << "\nFiles from drives without a Recycle Bin are in:\n" << result->movedTo.joinIntoString ("\n");
        if (! result->errors.isEmpty()) msg << "\n\n" << result->errors.joinIntoString ("\n");
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Remove duplicate files", msg);
    };
    job->launchThread();
}
