// TOOLS > Import music (high quality only) / Remove duplicate files - the dialogs (MainComponent members)
#include "MainComponent.h"
#include "LibraryTools.h"
#include "MetaLookup.h"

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

// =====================================================================  fix artist / album / cover (MusicBrainz)
void MainComponent::openFixMeta (juce::Array<juce::File> files)
{
    std::vector<TrackInfo> todo;
    if (files.isEmpty())
    {
        for (auto& t : library.tracks) if (! library.metaFor (t.file).checked) todo.push_back (t);
        if (todo.empty())
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Fix artist, album + cover",
                "Every track in your library has been looked up already.\n\nTo look a track up again: right-click it > Fix artist, album + cover.");
            return;
        }
    }
    else
        for (auto& f : files) todo.push_back (library.infoFor (f));

    auto start = [this, todo]
    {
        auto results = std::make_shared<std::vector<metalookup::Result>>();
        auto* job = new Job ("Looking up on MusicBrainz...");
        job->work = [todo, results] (Job& j)
        {
            for (size_t i = 0; i < todo.size(); ++i)
            {
                const auto& t = todo[i];
                if (! j.report ((double) i / (double) todo.size(), juce::String ((int) i + 1) + " / " + juce::String ((int) todo.size()) + "   "
                                + (t.artist.isNotEmpty() ? t.artist + " - " : juce::String()) + t.title))
                    return;
                results->push_back (metalookup::lookup (t));
            }
        };
        job->done = [this, results] (bool) { if (! results->empty()) showFixMeta (results); };
        job->launchThread();
    };

    if (todo.size() > 20)
    {
        const int mins = juce::jmax (1, (int) std::lround (todo.size() * 1.6 / 60.0));
        auto opts = juce::MessageBoxOptions::makeOptionsOkCancel (juce::MessageBoxIconType::QuestionIcon, "Fix artist, album + cover",
            "Look up " + juce::String ((int) todo.size()) + " tracks on MusicBrainz?\n\nMusicBrainz allows about one search a second, so this takes about "
            + juce::String (mins) + (mins == 1 ? " minute" : " minutes") + ". You can stop at any time and still review what was found.\n\n"
            "Nothing changes until you approve the matches.", "Look up", "Cancel", this);
        juce::AlertWindow::showAsync (opts, [start] (int r) { if (r == 1) start(); });
    }
    else start();
}

void MainComponent::showFixMeta (std::shared_ptr<std::vector<metalookup::Result>> results)
{
    struct View : juce::Component, juce::ListBoxModel
    {
        View (MainComponent& m, std::shared_ptr<std::vector<metalookup::Result>> r) : main (m), res (std::move (r))
        {
            for (auto& x : *res) on.push_back (x.found && x.confidence >= 85);
            list.setModel (this);
            list.setRowHeight (40);
            list.setColour (juce::ListBox::backgroundColourId, Theme::bg);
            replaceArt.setButtonText ("Also replace artwork that's already in the files");
            selectAll.setButtonText ("Tick all matches");
            selectAll.onClick = [this] { for (size_t i = 0; i < res->size(); ++i) on[i] = (*res)[i].found; refresh(); };
            selectSure.setButtonText ("Only sure matches (85%+)");
            selectSure.onClick = [this] { for (size_t i = 0; i < res->size(); ++i) on[i] = (*res)[i].found && (*res)[i].confidence >= 85; refresh(); };
            go.onClick = [this] { apply(); };
            cancel.setButtonText ("Cancel");
            cancel.onClick = [this] { closeDialog (this); };
            for (juce::Component* c : std::initializer_list<juce::Component*> { &list, &replaceArt, &selectAll, &selectSure, &go, &cancel }) addAndMakeVisible (c);
            setSize (980, 660);
            refresh();
        }
        int getNumRows() override { return (int) res->size(); }
        void paintListBoxItem (int r, juce::Graphics& g, int w, int h, bool) override
        {
            if (r < 0 || r >= (int) res->size()) return;
            const auto& x = (*res)[(size_t) r];
            if (r % 2) g.fillAll (juce::Colour (0xff0e0e10));
            // tick box
            const juce::Rectangle<float> box (10, 12, 16, 16);
            g.setColour (x.found ? Theme::text : Theme::textFaint); g.drawRoundedRectangle (box, 3, 1.2f);
            if (on[(size_t) r]) { g.setColour (Theme::accent); g.fillRoundedRectangle (box.reduced (3), 2); }
            // result tag
            const auto col = ! x.found ? (x.error.isNotEmpty() ? Theme::red : Theme::textDim) : x.confidence >= 85 ? Theme::green : Theme::yellow;
            const juce::String tag = ! x.found ? (x.error.isNotEmpty() ? "NO CONNECTION" : "NOT FOUND") : juce::String (x.confidence >= 85 ? "MATCH " : "CHECK ") + juce::String (x.confidence) + "%";
            auto tr = juce::Rectangle<float> (36, 10, 96, 20);
            g.setColour (col.withAlpha (0.18f)); g.fillRoundedRectangle (tr, 4.0f);
            g.setColour (col); g.setFont (Theme::ui (10.0f, true));
            g.drawText (tag, tr, juce::Justification::centred);
            const auto oldName = (x.oldArtist.isNotEmpty() ? x.oldArtist + " - " : juce::String()) + x.oldTitle;
            g.setFont (Theme::ui (12.0f, true)); g.setColour (Theme::text);
            if (x.found)
            {
                g.drawText (x.artist + " - " + x.title, 142, 3, w - 150, 18, juce::Justification::centredLeft, true);
                g.setColour (Theme::textDim); g.setFont (Theme::ui (10.5f));
                juce::String detail;
                if (x.album.isNotEmpty()) detail << "Album: " << x.album << (x.year.isNotEmpty() ? "  (" + x.year + ")" : juce::String()) << "      ";
                detail << "now: " << oldName;
                g.drawText (detail, 142, 21, w - 150, 15, juce::Justification::centredLeft, true);
            }
            else
            {
                g.setColour (Theme::textDim);
                g.drawText (oldName, 142, 3, w - 150, 18, juce::Justification::centredLeft, true);
                g.setFont (Theme::ui (10.5f));
                g.drawText (x.error.isNotEmpty() ? x.error : juce::String ("No match on MusicBrainz - stays as it is"), 142, 21, w - 150, 15, juce::Justification::centredLeft, true);
            }
            g.setColour (Theme::line); g.drawHorizontalLine (h - 1, 0.0f, (float) w);
        }
        void listBoxItemClicked (int r, const juce::MouseEvent&) override
        {
            if (r < 0 || r >= (int) res->size() || ! (*res)[(size_t) r].found) return;
            on[(size_t) r] = ! on[(size_t) r];
            refresh();
        }
        int count() const { int n = 0; for (auto b : on) n += b ? 1 : 0; return n; }
        void refresh()
        {
            list.updateContent(); list.repaint();
            const int n = count();
            go.setButtonText (n > 0 ? "Apply to " + juce::String (n) + (n == 1 ? " track" : " tracks") : juce::String ("Nothing ticked"));
            go.setEnabled (n > 0);
            repaint();
        }
        void apply()
        {
            std::vector<metalookup::Result> chosen, notFound;
            for (size_t i = 0; i < res->size(); ++i)
            {
                if (on[i]) chosen.push_back ((*res)[i]);
                else if (! (*res)[i].found && (*res)[i].error.isEmpty()) notFound.push_back ((*res)[i]);
            }
            main.applyFixMeta (std::move (chosen), std::move (notFound), replaceArt.getToggleState());
            closeDialog (this);
        }
        void paint (juce::Graphics& g) override
        {
            g.fillAll (Theme::panel);
            auto r = getLocalBounds().reduced (16);
            g.setColour (Theme::gold); g.setFont (Theme::ui (16.0f, true));
            g.drawText ("FIX ARTIST, ALBUM + COVER", r.removeFromTop (24), juce::Justification::centredLeft);
            int found = 0, sure = 0;
            for (auto& x : *res) { found += x.found ? 1 : 0; sure += x.found && x.confidence >= 85 ? 1 : 0; }
            g.setColour (Theme::text); g.setFont (Theme::ui (12.0f));
            g.drawText (juce::String (found) + " of " + juce::String ((int) res->size()) + " found on MusicBrainz, " + juce::String (sure) + " of them sure matches.",
                        r.removeFromTop (20), juce::Justification::centredLeft);
            g.setColour (Theme::textDim); g.setFont (Theme::ui (11.0f));
            g.drawText ("Click a row to tick / untick it. CHECK = probably right, have a look. Names are changed in Vega's library only - your music files stay as they are.",
                        r.removeFromTop (18), juce::Justification::centredLeft, true);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (16);
            r.removeFromTop (68);
            auto bottom = r.removeFromBottom (32);
            cancel.setBounds (bottom.removeFromRight (100)); bottom.removeFromRight (8);
            go.setBounds (bottom.removeFromRight (180));
            selectSure.setBounds (bottom.removeFromLeft (190)); bottom.removeFromLeft (8);
            selectAll.setBounds (bottom.removeFromLeft (150));
            r.removeFromBottom (8);
            replaceArt.setBounds (r.removeFromBottom (26));
            r.removeFromBottom (6);
            list.setBounds (r);
        }
        MainComponent& main;
        std::shared_ptr<std::vector<metalookup::Result>> res;
        std::vector<bool> on;
        juce::ListBox list;
        juce::ToggleButton replaceArt;
        juce::TextButton selectAll, selectSure, go, cancel;
    };
    launchDialog (new View (*this, results), "Vega Productions DJ - Fix artist, album + cover");
}

void MainComponent::applyFixMeta (std::vector<metalookup::Result> chosen, std::vector<metalookup::Result> notFound, bool replaceArt)
{
    for (auto& x : notFound)   // remembered as looked up, so a library-wide run skips them next time
        if (! library.metaFor (x.file).checked) { Library::Meta m; m.checked = true; library.setMeta (x.file, m); }
    auto covers = std::make_shared<int> (0);
    auto list = std::make_shared<std::vector<metalookup::Result>> (std::move (chosen));
    auto* job = new Job ("Fixing names and fetching covers...");
    job->work = [this, list, covers, replaceArt] (Job& j)
    {
        for (size_t i = 0; i < list->size(); ++i)
        {
            const auto& x = (*list)[i];
            if (! j.report ((double) i / (double) list->size(), x.artist + " - " + x.title)) return;
            Library::Meta m;
            m.title = x.title; m.artist = x.artist; m.album = x.album; m.year = x.year; m.mbid = x.recordingId; m.checked = true;
            library.setMeta (x.file, m);
            const auto dest = Library::coverFileFor (x.file);
            if (replaceArt || dest.existsAsFile() || ! ArtworkCache::load (x.file).isValid())
            {
                dest.deleteFile();
                if (metalookup::fetchCover (x, dest)) ++*covers;
            }
        }
    };
    job->done = [this, list, covers] (bool)
    {
        for (auto& x : *list) library.artwork.forget (x.file);
        library.save();
        libraryView.repaintRows();
        repaint();
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Fix artist, album + cover",
            juce::String ((int) list->size()) + ((int) list->size() == 1 ? " track" : " tracks") + " fixed, " + juce::String (*covers)
            + (*covers == 1 ? " cover" : " covers") + " added.\n\nYour music files themselves were not changed.");
    };
    job->launchThread();
}
