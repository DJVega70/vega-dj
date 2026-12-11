#include "LibraryView.h"


// =====================================================================  SamplerView
SamplerView::SamplerView (Engine& e) : engine (e) { startTimerHz (20); }

juce::Rectangle<int> SamplerView::slotBounds (int i) const
{
    // two banks of 8 (PAGE 1 = slots 1-8 under the left decks, PAGE 2 = 9-16 under the right decks)
    auto r = getLocalBounds().reduced (6, 4);
    r.removeFromLeft (70);
    const int gap = 24;
    const int bankW = (r.getWidth() - gap) / 2;
    const int w = bankW / 8;
    const int bank = i / 8, k = i % 8;
    return { r.getX() + bank * (bankW + gap) + k * w, r.getY(), w, r.getHeight() };
}

int SamplerView::slotAt (juce::Point<int> p) const
{
    for (int i = 0; i < 16; ++i) if (slotBounds (i).contains (p)) return i;
    return -1;
}

void SamplerView::paint (juce::Graphics& g)
{
    g.setColour (Theme::panel);
    g.fillRect (getLocalBounds());
    g.setColour (Theme::line);
    g.drawRect (getLocalBounds());
    if (looperMode) { paintLooper (g); return; }
    auto lab = getLocalBounds().reduced (8, 4).removeFromLeft (64);
    g.setColour (Theme::purple);
    g.setFont (Theme::ui (11.0f, true));
    const int lh = lab.getHeight() / 3;
    g.drawText ("SAMPLER", lab.removeFromTop (lh + 2), juce::Justification::bottomLeft);
    g.setColour (Theme::textDim);
    g.setFont (Theme::ui (9.0f));
    g.drawText ("VOL " + juce::String ((int) (engine.samplerVol.load() * 100)) + "%", lab.removeFromTop (lh), juce::Justification::centredLeft);
    g.setColour (Theme::orange);
    g.drawText ("LOOPER >", lab, juce::Justification::topLeft);
    for (int i = 0; i < 16; ++i)
    {
        auto& s = engine.sampler[(size_t) i];
        const bool loaded = s.ui != nullptr;
        const bool playing = s.playing.load();
        paint::flatKey (g, slotBounds (i).toFloat().reduced (1.0f, 2.0f), loaded, false, pressed == i, playing ? Theme::yellow : juce::Colour (0xff7a4fd6),
                        loaded ? juce::String (i + 1) + "  " + s.ui->name : juce::String (i + 1), 9.5f);
    }
}

void SamplerView::mouseDown (const juce::MouseEvent& e)
{
    if (labelArea().contains (e.getPosition())) { toggleLooper(); return; }
    if (looperMode) { looperClick (e); return; }
    const int i = slotAt (e.getPosition());
    if (i < 0) return;
    if (e.mods.isPopupMenu() || engine.sampler[(size_t) i].ui == nullptr)
    {
        chooser = std::make_unique<juce::FileChooser> ("Load sample into slot " + juce::String (i + 1), juce::File(), "*.wav;*.aif;*.aiff;*.mp3;*.flac");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this, i] (const juce::FileChooser& fc)
        {
            if (fc.getResult().existsAsFile()) engine.loadSample (i, fc.getResult());
            repaint();
        });
        return;
    }
    if (e.mods.isShiftDown()) engine.sampler[(size_t) i].stop.store (1);
    else engine.sampler[(size_t) i].trigger.store (1);
    pressed = i;
    repaint();
}

void SamplerView::mouseUp (const juce::MouseEvent&) { pressed = -1; repaint(); }

// ---- LOOPER page: slots 1-8 = four layers (2 slots each), 9-12 = length 1/2/4/8 bars, 13-14 = source, 15-16 = clear all
void SamplerView::paintLooper (juce::Graphics& g)
{
    auto& lp = engine.looper;
    auto lab = labelArea().reduced (2, 0);
    g.setColour (Theme::orange);
    g.setFont (Theme::ui (11.0f, true));
    const int lh = lab.getHeight() / 3;
    g.drawText ("LOOPER", lab.removeFromTop (lh + 2), juce::Justification::bottomLeft);
    g.setColour (Theme::textDim);
    g.setFont (Theme::ui (9.0f));
    g.drawText ("VOL " + juce::String ((int) (lp.volume.load() * 100)) + "%", lab.removeFromTop (lh), juce::Justification::centredLeft);
    g.setColour (Theme::purple);
    g.drawText ("SAMPLER >", lab, juce::Justification::topLeft);

    for (int l = 0; l < Looper::numLayers; ++l)
    {
        auto r = slotBounds (2 * l).getUnion (slotBounds (2 * l + 1)).toFloat().reduced (1.0f, 2.0f);
        const int st = lp.state (l);
        const bool muted = lp.muted (l);
        const juce::Colour c = st == Looper::recording ? Theme::red : st == Looper::armed ? Theme::orange : muted ? Theme::textDim : Theme::green;
        juce::String txt = "LAYER " + juce::String (l + 1);
        if (st == Looper::armed) txt = juce::String (l + 1) + "  WAITING FOR BAR";
        else if (st == Looper::recording) txt = juce::String (l + 1) + "  REC " + juce::String (lp.bars (l)) + (lp.bars (l) == 1 ? " BAR" : " BARS");
        else if (st == Looper::playing) txt = juce::String (l + 1) + (muted ? "  MUTED" : "  LOOP " + juce::String (lp.bars (l)) + (lp.bars (l) == 1 ? " BAR" : " BARS"));
        const bool blink = st == Looper::armed && (juce::Time::getMillisecondCounter() / 250) % 2 == 0;
        paint::flatKey (g, r, st != Looper::empty && ! blink, false, false, c, txt, 9.5f);
        if (st == Looper::recording || st == Looper::playing)
        {
            g.setColour (juce::Colours::white.withAlpha (0.55f));
            g.fillRect (r.getX() + 3.0f, r.getBottom() - 4.0f, (r.getWidth() - 6.0f) * lp.progress (l), 2.0f);
        }
    }
    static const int lens[] { 1, 2, 4, 8 };
    for (int k = 0; k < 4; ++k)
        paint::flatKey (g, slotBounds (8 + k).toFloat().reduced (1.0f, 2.0f), lp.lengthBars.load() == lens[k], false, false, Theme::accent,
                        juce::String (lens[k]) + (lens[k] == 1 ? " BAR" : " BARS"), 9.5f);
    static const char* srcNames[] { "SOURCE: MASTER", "SOURCE: CH1", "SOURCE: CH2", "SOURCE: CH3", "SOURCE: CH4" };
    paint::flatKey (g, slotBounds (12).getUnion (slotBounds (13)).toFloat().reduced (1.0f, 2.0f), false, false, false, Theme::accent,
                    srcNames[juce::jlimit (0, 4, lp.source.load())], 9.5f);
    paint::flatKey (g, slotBounds (14).getUnion (slotBounds (15)).toFloat().reduced (1.0f, 2.0f), false, false, false, Theme::red,
                    lp.running() ? "CLEAR ALL" : "PLAY A DECK TO LOOP", 9.5f);
}

void SamplerView::looperClick (const juce::MouseEvent& e)
{
    auto& lp = engine.looper;
    const int i = slotAt (e.getPosition());
    if (i < 0) return;
    if (i < 8)
    {
        if (e.mods.isPopupMenu() || e.mods.isShiftDown()) lp.clear (i / 2);
        else lp.press (i / 2);
    }
    else if (i < 12) { static const int lens[] { 1, 2, 4, 8 }; lp.lengthBars.store (lens[i - 8]); }
    else if (i < 14) lp.source.store ((lp.source.load() + (e.mods.isPopupMenu() ? 4 : 1)) % 5);
    else lp.clearAll();
    repaint();
}

void SamplerView::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    auto& v = looperMode ? engine.looper.volume : engine.samplerVol;
    v.store (juce::jlimit (0.0f, 1.0f, v.load() + (w.deltaY > 0 ? 0.05f : -0.05f)));
    repaint();
}

void SamplerView::filesDropped (const juce::StringArray& files, int x, int y)
{
    const int i = slotAt ({ x, y });
    if (i >= 0 && files.size() > 0) engine.loadSample (i, juce::File (files[0]));
    repaint();
}

void SamplerView::itemDropped (const SourceDetails& s)
{
    const int i = slotAt (s.localPosition.toInt());
    const juce::File f (s.description.toString().upToFirstOccurrenceOf ("\n", false, false));
    if (i >= 0 && f.existsAsFile()) engine.loadSample (i, f);
    repaint();
}

// =====================================================================  LibraryView
namespace
{
    enum LCols { colArt = 1, colTitle, colArtist, colBpm, colKey, colEnergy, colRating, colTime, colMatch, colType, colAlbum };
}

LibraryView::LibraryView (Library& l, Engine& e) : library (l), engine (e)
{
    auto& h = table.getHeader();
    h.addColumn ("", colArt, 24, 24, 24, juce::TableHeaderComponent::notResizableOrSortable);
    h.addColumn ("TITLE", colTitle, 320, 80, 2000, juce::TableHeaderComponent::defaultFlags);
    h.addColumn ("ARTIST", colArtist, 220, 60, 1000, juce::TableHeaderComponent::defaultFlags);
    h.addColumn ("ALBUM", colAlbum, 180, 60, 1000, juce::TableHeaderComponent::defaultFlags);
    h.addColumn ("BPM", colBpm, 64, 44, 100, juce::TableHeaderComponent::defaultFlags);
    h.addColumn ("KEY", colKey, 52, 40, 100, juce::TableHeaderComponent::defaultFlags);
    h.addColumn ("ENERGY", colEnergy, 62, 44, 100, juce::TableHeaderComponent::defaultFlags);
    h.addColumn ("RATING", colRating, 80, 60, 120, juce::TableHeaderComponent::defaultFlags);
    h.addColumn ("TYPE", colType, 76, 50, 140, juce::TableHeaderComponent::defaultFlags);
    h.addColumn ("TIME", colTime, 56, 44, 100, juce::TableHeaderComponent::defaultFlags);
    h.addColumn ("MATCH", colMatch, 230, 80, 600, juce::TableHeaderComponent::notSortable);
    h.setColumnVisible (colMatch, false);
    h.setStretchToFitActive (true);
    table.setRowHeight (22);
    table.setMultipleSelectionEnabled (true);
    table.setColour (juce::ListBox::backgroundColourId, Theme::bg);
    addAndMakeVisible (table);

    sources.setRowHeight (21);
    sources.setColour (juce::ListBox::backgroundColourId, Theme::panel);
    addAndMakeVisible (sources);

    search.setTextToShowWhenEmpty ("Search title, artist, BPM, key...   (Ctrl+F)", Theme::textFaint);
    search.onTextChange = [this] { rebuild(); };
    search.onEscapeKey = [this] { search.clear(); rebuild(); unfocusAllComponents(); };
    search.setFont (Theme::ui (13.0f));
    addAndMakeVisible (search);

    analyseButton.onClick = [this] { library.analyseAll (engine.formats); };
    addAndMakeVisible (analyseButton);

    library.addChangeListener (this);
    buildSources();
    rebuild();
    startTimer (250);
}

LibraryView::~LibraryView() { library.removeChangeListener (this); }

void LibraryView::changeListenerCallback (juce::ChangeBroadcaster*)
{
    dirty = true;   // batched in timerCallback: background analysis sends one of these per track
}

void LibraryView::timerCallback()
{
    const auto now = juce::Time::getMillisecondCounter();
    if (auto* vp = table.getViewport())
        if (vp->getViewPositionY() != lastViewY) { lastViewY = vp->getViewPositionY(); lastScroll = now; }
    // don't rebuild the list under the mouse while scrolling; otherwise at most 4 times a second
    if (dirty && now - lastScroll > 600)
    {
        dirty = false;
        const int y = lastViewY;
        buildSources();
        rebuild();
        if (auto* vp = table.getViewport()) if (y >= 0) vp->setViewPosition (vp->getViewPositionX(), y);
    }
    if (++ticks % 6 != 0) return;
    if (current.type != SourceType::suggested || ! suggestRef) return;
    const auto r = suggestRef();
    if (r.file != lastRef.file || std::abs (r.bpm - lastRef.bpm) > 0.5 || r.key != lastRef.key) rebuild();
}

void LibraryView::buildSources()
{
    sourceItems.clear();
    sourceItems.push_back ({ SourceType::all, 0, "Collection" });
    sourceItems.push_back ({ SourceType::suggested, 0, "Suggested next" });
    sourceItems.push_back ({ SourceType::history, 0, "History" });
    sourceItems.push_back ({ SourceType::header, 0, "PLAYLISTS" });
    for (int i = 0; i < (int) library.playlists.size(); ++i)
        sourceItems.push_back ({ SourceType::playlist, i, library.playlists[(size_t) i].name });
    sourceItems.push_back ({ SourceType::newPlaylist, 0, "+ New playlist" });
    sourceItems.push_back ({ SourceType::newCrate, 0, "+ New crate" });
    sourceItems.push_back ({ SourceType::header, 1, "FOLDERS" });
    for (int i = 0; i < library.folders.size(); ++i)
    {
        const auto f = library.folders[i];
        int same = 0;
        for (auto& o : library.folders) if (o.getFileName() == f.getFileName()) ++same;
        sourceItems.push_back ({ SourceType::folder, i, same > 1 ? f.getFileName() + "  (" + f.getParentDirectory().getFileName() + ")" : f.getFileName() });
    }
    sourceItems.push_back ({ SourceType::addFolder, 0, "+ Add music folder" });
    sourceItems.push_back ({ SourceType::header, 2, "TOOLS" });
    sourceItems.push_back ({ SourceType::duplicates, 0, "Duplicates" });
    sourceItems.push_back ({ SourceType::missing, 0, "Missing files" });
    sourceItems.push_back ({ SourceType::importMusic, 0, "+ Import music (high quality only)" });
    sourceItems.push_back ({ SourceType::removeDups, 0, "+ Remove duplicate files" });
    sourceItems.push_back ({ SourceType::fixMeta, 0, "+ Fix artist, album + cover" });
    sourceItems.push_back ({ SourceType::cueSheet, 0, "+ Make CD cue sheet from a WAV" });
    sourceItems.push_back ({ SourceType::importRb, 0, "+ Import rekordbox library" });
    sourceItems.push_back ({ SourceType::exportUsb, 0, "+ Export to USB for CDJs" });
    if (current.type == SourceType::playlist && current.index >= (int) library.playlists.size()) current = { SourceType::all, 0, {} };
    if (current.type == SourceType::folder && current.index >= library.folders.size()) current = { SourceType::all, 0, {} };
    sources.updateContent();
    sources.repaint();
}

void LibraryView::selectSource (Source s)
{
    current = s;
    table.getHeader().setColumnVisible (colMatch, s.type == SourceType::suggested || s.type == SourceType::duplicates || s.type == SourceType::missing);
    sources.repaint();
    rebuild();
    table.deselectAllRows();
    if (! rows.empty()) table.selectRow (0);
}

void LibraryView::rebuild()
{
    const juce::File keep = selectedFile();
    rows.clear();
    rowNote.clear();
    const auto q = search.getText().trim();
    auto matches = [&q] (const TrackInfo& t)
    {
        if (q.isEmpty()) return true;
        return t.title.containsIgnoreCase (q) || t.artist.containsIgnoreCase (q) || (t.bpm > 0 && juce::String ((int) std::lround (t.bpm)) == q)
            || analysis::camelot (t.key).equalsIgnoreCase (q) || analysis::keyName (t.key).equalsIgnoreCase (q) || t.file.getFileName().containsIgnoreCase (q)
            || (q.length() >= 3 && t.format().containsIgnoreCase (q)) || (q.equalsIgnoreCase ("lossless") && t.lossless());
    };
    auto infoFor = [this] (const juce::File& f)
    {
        for (auto& t : library.tracks) if (t.file == f) return t;
        return library.infoFor (f);
    };

    switch (current.type)
    {
        case SourceType::history:
            for (auto& t : library.history) if (matches (t)) rows.push_back (t);
            break;
        case SourceType::suggested:
        {
            if (suggestRef)
            {
                lastRef = suggestRef();
                for (auto& sg : library.suggest (lastRef.bpm, lastRef.key, lastRef.energy, lastRef.file))
                    if (matches (sg.info)) { rows.push_back (sg.info); rowNote.push_back (sg.why); }
            }
            break;
        }
        case SourceType::playlist:
            if (current.index < (int) library.playlists.size())
                for (auto& f : library.playlists[(size_t) current.index].files)
                    if (auto t = infoFor (f); matches (t)) rows.push_back (t);
            break;
        case SourceType::duplicates:
        {
            int g = 0;
            for (auto& grp : library.findDuplicates())
            {
                ++g;
                for (auto& t : grp) if (matches (t)) { rows.push_back (t); rowNote.push_back ("same track #" + juce::String (g) + "  -  " + t.file.getParentDirectory().getFileName()); }
            }
            break;
        }
        case SourceType::missing:
            for (auto& t : library.missingFiles())
                if (matches (t)) { rows.push_back (t); rowNote.push_back ("missing: " + t.file.getParentDirectory().getFullPathName()); }
            break;
        case SourceType::folder:
        {
            const auto folder = current.index < library.folders.size() ? library.folders[current.index] : juce::File();
            for (auto& t : library.tracks) if (t.file.isAChildOf (folder) && matches (t)) rows.push_back (t);
            break;
        }
        default:
            for (auto& t : library.tracks) if (matches (t)) rows.push_back (t);
            break;
    }
    if (sortCol != 0 && current.type != SourceType::suggested && current.type != SourceType::duplicates && current.type != SourceType::missing)
    {
        std::stable_sort (rows.begin(), rows.end(), [this] (const TrackInfo& a, const TrackInfo& b)
        {
            int c = 0;
            auto cmp = [] (double x, double y) { return x < y ? -1 : (x > y ? 1 : 0); };
            switch (sortCol)
            {
                case colTitle: c = a.title.compareNatural (b.title); break;
                case colArtist: c = a.artist.compareNatural (b.artist); break;
                case colAlbum: c = a.album.compareNatural (b.album); break;
                case colBpm: c = cmp (a.bpm, b.bpm); break;
                case colKey: c = analysis::camelot (a.key).compareNatural (analysis::camelot (b.key)); break;
                case colEnergy: c = cmp (a.energy, b.energy); break;
                case colRating: c = cmp (a.rating, b.rating); break;
                case colTime: c = cmp (a.duration, b.duration); break;
                case colType: c = cmp (a.qualityRank(), b.qualityRank()); if (c == 0) c = a.format().compareNatural (b.format()); break;
                default: break;
            }
            return sortFwd ? c < 0 : c > 0;
        });
    }
    table.updateContent();
    // keep the selection without scrolling the list to it (the list mustn't jump while you browse)
    for (int i = 0; i < (int) rows.size(); ++i)
        if (rows[(size_t) i].file == keep) { table.selectRow (i, true); break; }
    if (table.getSelectedRow() < 0 && ! rows.empty()) table.selectRow (0, true);
    repaint();
}

void LibraryView::resized()
{
    auto r = getLocalBounds().reduced (4);
    auto left = r.removeFromLeft (210);
    analyseButton.setBounds (left.removeFromBottom (22));
    left.removeFromBottom (4);
    sources.setBounds (left);
    r.removeFromLeft (4);
    search.setBounds (r.removeFromTop (24));
    r.removeFromTop (4);
    table.setBounds (r);
}

void LibraryView::paint (juce::Graphics& g)
{
    g.fillAll (Theme::bg);
    g.setColour (Theme::line);
    g.drawRect (getLocalBounds());
}

void LibraryView::paintOverChildren (juce::Graphics& g)
{
    juce::String s;
    if (library.isScanning()) s = "Scanning folders...";
    else if (library.analyseTotal.load() > library.analysedCount.load())
        s = "Analysing " + juce::String (library.analysedCount.load()) + " / " + juce::String (library.analyseTotal.load()) + (library.pauseAnalysis.load() ? " (paused while playing)" : "");
    else if (current.type == SourceType::suggested && suggestRef)
    {
        const auto r = suggestRef();
        s = r.bpm > 0 ? "Matching deck " + juce::String (r.deck + 1) + ":  " + juce::String (r.bpm, 1) + " BPM  " + analysis::camelot (r.key) : "Play a track to get suggestions";
    }
    if (s.isEmpty()) return;
    g.setColour (Theme::accent);
    g.setFont (Theme::ui (11.0f, true));
    g.drawText (s, search.getBounds().reduced (8, 0), juce::Justification::centredRight);
}

int LibraryView::getNumRows() { return (int) rows.size(); }

void LibraryView::paintRowBackground (juce::Graphics& g, int row, int, int, bool selected)
{
    g.fillAll (selected ? juce::Colour (0xff1c4f9c) : (row % 2 ? Theme::bg : Theme::panel));
}

void LibraryView::paintCell (juce::Graphics& g, int row, int col, int w, int h, bool)
{
    if (row < 0 || row >= (int) rows.size()) return;
    const auto& t = rows[(size_t) row];
    bool played = false;
    for (auto& x : library.history) if (x.file == t.file) { played = true; break; }
    switch (col)
    {
        case colArt:
        {
            if (t.colour > 0) { g.setColour (Theme::trackColour (t.colour)); g.fillRect (0, 0, 3, h); }
            auto img = library.artwork.get (t.file, 40);
            auto box = juce::Rectangle<int> (4, 1, h - 2, h - 2).toFloat();
            if (img.isValid()) g.drawImage (img, box);
            else paint::vegaLogo (g, box, 0.85f);
            return;
        }
        case colRating:
        {
            for (int i = 0; i < 5; ++i)
            {
                juce::Path star;
                star.addStar ({ 8.0f + i * 14.0f, h * 0.5f }, 5, 2.4f, 5.5f);
                g.setColour (i < t.rating ? Theme::yellow : juce::Colour (0xff3a3a40));
                g.fillPath (star);
            }
            return;
        }
        case colEnergy:
        {
            if (t.energy <= 0) break;
            auto b = juce::Rectangle<float> (6, h * 0.35f, (float) (w - 12), h * 0.3f);
            g.setColour (juce::Colour (0xff26262a)); g.fillRect (b);
            g.setColour (juce::Colour::fromHSV (0.33f - t.energy / 10.0f * 0.33f, 0.8f, 0.95f, 1.0f));
            g.fillRect (b.withWidth (b.getWidth() * t.energy / 10.0f));
            return;
        }
        default: break;
    }
    g.setFont (Theme::ui (12.0f, col == colTitle));
    g.setColour (played ? Theme::textDim : Theme::text);
    juce::String s;
    switch (col)
    {
        case colTitle: s = t.title; break;
        case colArtist: s = t.artist; break;
        case colAlbum: s = t.album.isNotEmpty() && t.year.isNotEmpty() ? t.album + "  (" + t.year + ")" : t.album; break;
        case colBpm: s = t.bpm > 0 ? juce::String (t.bpm, t.bpm == std::round (t.bpm) ? 0 : 2) : "-"; break;
        case colKey:
        {
            s = analysis::camelot (t.key);
            const int num = s.getIntValue();
            g.setColour (t.key < 0 ? Theme::textDim : juce::Colour::fromHSV (std::fmod ((num - 1) / 12.0f + 0.55f, 1.0f), 0.65f, 0.95f, 1.0f));
            g.setFont (Theme::ui (12.0f, true));
            break;
        }
        case colTime: s = t.duration > 0 ? juce::String ((int) t.duration / 60) + ":" + juce::String ((int) t.duration % 60).paddedLeft ('0', 2) : "-"; break;
        case colMatch: s = row < (int) rowNote.size() ? rowNote[(size_t) row] : juce::String(); g.setColour (Theme::green); break;
        case colType:
            // lossless green; 256+ kbps normal; 192-255 yellow; under 192 red (sounds rough on a club system)
            s = t.format();
            g.setFont (Theme::ui (11.5f, true));
            if (t.lossless()) g.setColour (Theme::green);
            else if (t.kbps <= 0) g.setColour (Theme::textDim);
            else if (t.kbps < 192) g.setColour (Theme::red);
            else if (t.kbps < 256) g.setColour (Theme::yellow);
            else g.setColour (played ? Theme::textDim : Theme::text);
            break;
        default: break;
    }
    g.drawText (s, 6, 0, w - 8, h, (col == colBpm || col == colKey || col == colTime || col == colType) ? juce::Justification::centred : juce::Justification::centredLeft, true);
}

juce::Array<juce::File> LibraryView::selectedFiles() const
{
    juce::Array<juce::File> fs;
    const auto sel = table.getSelectedRows();
    for (int i = 0; i < sel.size(); ++i)
        if (sel[i] >= 0 && sel[i] < (int) rows.size()) fs.add (rows[(size_t) sel[i]].file);
    return fs;
}

void LibraryView::cellClicked (int row, int col, const juce::MouseEvent& e)
{
    if (row < 0 || row >= (int) rows.size()) return;
    if (e.mods.isPopupMenu()) { if (! table.isRowSelected (row)) table.selectRow (row); showTrackMenu (row); return; }
    if (col == colRating)
    {
        const int stars = juce::jlimit (0, 5, (e.x + 6) / 14);
        library.setRating (rows[(size_t) row].file, stars == rows[(size_t) row].rating ? 0 : stars);
    }
}

void LibraryView::showTrackMenu (int row)
{
    const auto files = selectedFiles();
    if (files.isEmpty()) return;
    const auto f = rows[(size_t) row].file;
    juce::PopupMenu m;
    for (int d = 0; d < 4; ++d) m.addItem (d + 1, "Load to Deck " + juce::String (d + 1));
    m.addSeparator();
    juce::PopupMenu pl;
    for (int i = 0; i < (int) library.playlists.size(); ++i) pl.addItem (200 + i, library.playlists[(size_t) i].name);
    if (! library.playlists.empty()) pl.addSeparator();
    pl.addItem (199, "New playlist...");
    m.addSubMenu ("Add to playlist", pl);
    if (current.type == SourceType::playlist) m.addItem (60, "Remove from this playlist");
    juce::PopupMenu col;
    for (int c = 0; c <= 8; ++c) col.addColouredItem (300 + c, Theme::trackColourName (c), c == 0 ? Theme::text : Theme::trackColour (c));
    m.addSubMenu ("Colour", col);
    juce::PopupMenu rate;
    for (int r = 0; r <= 5; ++r) rate.addItem (400 + r, r == 0 ? juce::String ("No rating") : juce::String::repeatedString ("*", r));
    m.addSubMenu ("Rating", rate);
    juce::PopupMenu smp;
    for (int s = 0; s < 16; ++s) smp.addItem (100 + s, "Slot " + juce::String (s + 1));
    m.addSubMenu ("Load into sampler", smp);
    m.addItem (70, "Prepare stems");
    m.addItem (75, files.size() == 1 ? "Fix artist, album + cover (MusicBrainz)" : "Fix artist, album + cover for " + juce::String (files.size()) + " tracks (MusicBrainz)");
    if (current.type == SourceType::missing) m.addItem (80, "Find moved files in a folder...");
    else m.addItem (50, "Show in folder");
    m.showMenuAsync ({}, [this, f, files] (int r)
    {
        if (r == 70) { if (onPrepareStems) onPrepareStems (files); return; }
        if (r == 75) { if (onFixMeta) onFixMeta (files); return; }
        if (r == 80)
        {
            chooser = std::make_unique<juce::FileChooser> ("Folder to search for the moved files", juce::File::getSpecialLocation (juce::File::userMusicDirectory));
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& fc)
            {
                if (! fc.getResult().isDirectory()) return;
                const int n = library.relocate (fc.getResult());
                rebuild();
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Missing files",
                    n > 0 ? juce::String (n) + " file(s) found and relinked (playlists, cues and grids kept)." : juce::String ("None of the missing files are in that folder."));
            });
            return;
        }
        if (r >= 1 && r <= 4 && onLoad) onLoad (r - 1, f);
        else if (r >= 100 && r < 116) engine.loadSample (r - 100, f);
        else if (r == 50) f.revealToUser();
        else if (r == 60) library.removeFromPlaylist (current.index, files);
        else if (r >= 200) library.addToPlaylist (r - 200, files);
        else if (r == 199)
        {
            const int idx = library.createPlaylist ("Playlist " + juce::String ((int) library.playlists.size() + 1), false);
            library.addToPlaylist (idx, files);
        }
        else if (r >= 300 && r <= 308) for (auto& x : files) library.setColour (x, r - 300);
        else if (r >= 400 && r <= 405) for (auto& x : files) library.setRating (x, r - 400);
    });
}

void LibraryView::cellDoubleClicked (int row, int, const juce::MouseEvent&)
{
    if (row >= 0 && row < (int) rows.size() && onLoad && pickDeck) onLoad (pickDeck(), rows[(size_t) row].file);
}

void LibraryView::deleteKeyPressed (int)
{
    if (current.type == SourceType::playlist) library.removeFromPlaylist (current.index, selectedFiles());
}

void LibraryView::sortOrderChanged (int col, bool forwards)
{
    sortCol = col; sortFwd = forwards;
    rebuild();
}

juce::var LibraryView::getDragSourceDescription (const juce::SparseSet<int>& sel)
{
    juce::StringArray paths;
    for (int i = 0; i < sel.size(); ++i)
        if (sel[i] >= 0 && sel[i] < (int) rows.size()) paths.add (rows[(size_t) sel[i]].file.getFullPathName());
    return paths.isEmpty() ? juce::var() : juce::var (paths.joinIntoString ("\n"));
}

// ---------------- side list
void LibraryView::paintSource (int row, juce::Graphics& g, int w, int h, bool)
{
    if (row < 0 || row >= (int) sourceItems.size()) return;
    const auto& s = sourceItems[(size_t) row];
    const bool isCurrent = s.type == current.type && s.index == current.index && s.type != SourceType::header;
    if (isCurrent) { g.setColour (juce::Colour (0xff1c4f9c)); g.fillRect (0, 0, w, h); }
    if (row == dropRow) { g.setColour (Theme::accent); g.drawRect (0, 0, w, h, 2); }
    switch (s.type)
    {
        case SourceType::header:
            g.setColour (Theme::textFaint); g.setFont (Theme::ui (9.5f, true));
            g.drawText (s.label, 8, 0, w - 10, h, juce::Justification::bottomLeft);
            return;
        case SourceType::newPlaylist: case SourceType::newCrate: case SourceType::addFolder: case SourceType::importRb: case SourceType::exportUsb: case SourceType::importMusic: case SourceType::removeDups: case SourceType::cueSheet: case SourceType::fixMeta:
            g.setColour (Theme::accent); g.setFont (Theme::ui (11.5f));
            g.drawText (s.label, 14, 0, w - 16, h, juce::Justification::centredLeft);
            return;
        case SourceType::playlist:
        {
            const auto& pl = library.playlists[(size_t) s.index];
            g.setColour (Theme::textDim); g.setFont (Theme::ui (10.0f));
            g.drawText (pl.crate ? "[ ]" : "=", 10, 0, 18, h, juce::Justification::centredLeft);
            g.setColour (Theme::text); g.setFont (Theme::ui (12.0f, isCurrent));
            g.drawText (s.label, 28, 0, w - 60, h, juce::Justification::centredLeft, true);
            g.setColour (Theme::textFaint); g.setFont (Theme::ui (10.0f));
            g.drawText (juce::String ((int) pl.files.size()), w - 34, 0, 30, h, juce::Justification::centredRight);
            return;
        }
        case SourceType::folder:
        case SourceType::duplicates:
        case SourceType::missing:
            g.setColour (Theme::textDim); g.setFont (Theme::ui (12.0f, isCurrent));
            g.drawText (s.label, 18, 0, w - 20, h, juce::Justification::centredLeft, true);
            return;
        default:
        {
            g.setColour (s.type == SourceType::suggested ? Theme::green : Theme::text);
            g.setFont (Theme::ui (12.0f, true));
            juce::String label = s.label;
            if (s.type == SourceType::all) label += "  (" + juce::String ((int) library.tracks.size()) + ")";
            g.drawText (label, 10, 0, w - 12, h, juce::Justification::centredLeft, true);
            return;
        }
    }
}

void LibraryView::sourceClicked (int row, const juce::MouseEvent& e)
{
    if (row < 0 || row >= (int) sourceItems.size()) return;
    const auto s = sourceItems[(size_t) row];
    switch (s.type)
    {
        case SourceType::header: return;
        case SourceType::newPlaylist:
        case SourceType::newCrate:
        {
            const bool crate = s.type == SourceType::newCrate;
            auto* w = new juce::AlertWindow (crate ? "New crate" : "New playlist", "Name:", juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", crate ? "New crate" : "New playlist");
            w->addButton ("Create", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w, crate] (int r)
            {
                if (r == 1 && w->getTextEditorContents ("name").trim().isNotEmpty())
                {
                    const int idx = library.createPlaylist (w->getTextEditorContents ("name").trim(), crate);
                    selectSource ({ SourceType::playlist, idx, {} });
                }
            }), true);
            return;
        }
        case SourceType::exportUsb:
            if (onExportUsb) onExportUsb (-1);
            return;
        case SourceType::importMusic:
            if (onImportMusic) onImportMusic();
            return;
        case SourceType::removeDups:
            if (onRemoveDuplicates) onRemoveDuplicates();
            return;
        case SourceType::fixMeta:
            if (onFixMeta) onFixMeta ({});
            return;
        case SourceType::cueSheet:
            if (onCueSheet) onCueSheet();
            return;
        case SourceType::importRb:
            chooser = std::make_unique<juce::FileChooser> ("rekordbox collection (File > Export Collection in xml format)",
                                                           juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), "*.xml");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
            {
                if (! fc.getResult().existsAsFile()) return;
                const auto r = library.importRekordbox (fc.getResult());
                if (r.error.isNotEmpty()) { juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "rekordbox import", r.error); return; }
                juce::String msg;
                msg << r.tracks << " tracks:  " << r.grids << " beat grids (" << r.fluid << " variable tempo), " << r.cues << " cues\n"
                    << r.playlists << " playlists imported";
                if (r.missing > 0) msg << "\n" << r.missing << " files weren't found - see TOOLS > Missing files";
                if (! r.addedFolders.isEmpty()) msg << "\n\nAdded music folders:\n";
                for (auto& f : r.addedFolders) msg << f.getFullPathName() << "\n";
                buildSources();
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "rekordbox import", msg);
            });
            return;
        case SourceType::addFolder:
            chooser = std::make_unique<juce::FileChooser> ("Add a music folder", juce::File::getSpecialLocation (juce::File::userMusicDirectory));
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                  [this] (const juce::FileChooser& fc) { if (fc.getResult().isDirectory()) library.addFolder (fc.getResult()); });
            return;
        default: break;
    }
    if (e.mods.isPopupMenu() && s.type == SourceType::playlist)
    {
        juce::PopupMenu m;
        m.addItem (1, "Rename...");
        m.addItem (2, "Delete playlist");
        m.addItem (3, "Export to USB for CDJs...");
        m.showMenuAsync ({}, [this, s] (int r)
        {
            if (r == 2) library.deletePlaylist (s.index);
            if (r == 3 && onExportUsb) onExportUsb (s.index);
            if (r == 1)
            {
                auto* w = new juce::AlertWindow ("Rename", "Name:", juce::MessageBoxIconType::NoIcon);
                w->addTextEditor ("name", library.playlists[(size_t) s.index].name);
                w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
                w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
                w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w, s] (int res)
                {
                    if (res == 1) library.renamePlaylist (s.index, w->getTextEditorContents ("name").trim());
                }), true);
            }
        });
        return;
    }
    if (e.mods.isPopupMenu() && s.type == SourceType::folder)
    {
        juce::PopupMenu m;
        m.addItem (1, "Remove folder from library");
        m.addItem (2, "Rescan");
        m.showMenuAsync ({}, [this, s] (int r)
        {
            if (r == 1) { library.removeFolder (s.index); current = { SourceType::all, 0, {} }; }
            if (r == 2) library.rescan();
        });
        return;
    }
    selectSource (s);
}

int LibraryView::sourceRowAt (juce::Point<int> p) const
{
    if (! sources.getBounds().contains (p)) return -1;
    return sources.getRowContainingPosition (p.x - sources.getX(), p.y - sources.getY());
}

void LibraryView::dropFilesOnRow (int row, const juce::Array<juce::File>& files)
{
    if (row < 0 || row >= (int) sourceItems.size() || files.isEmpty()) return;
    const auto s = sourceItems[(size_t) row];
    if (s.type == SourceType::playlist) library.addToPlaylist (s.index, files);
    else if (s.type == SourceType::newPlaylist || s.type == SourceType::newCrate)
    {
        const int idx = library.createPlaylist ("Playlist " + juce::String ((int) library.playlists.size() + 1), s.type == SourceType::newCrate);
        library.addToPlaylist (idx, files);
    }
}

void LibraryView::itemDragMove (const SourceDetails& d) { dropRow = sourceRowAt (d.localPosition.toInt()); sources.repaint(); }
void LibraryView::fileDragMove (const juce::StringArray&, int x, int y) { dropRow = sourceRowAt ({ x, y }); sources.repaint(); }

void LibraryView::itemDropped (const SourceDetails& d)
{
    const int row = sourceRowAt (d.localPosition.toInt());
    dropRow = -1;
    juce::Array<juce::File> files;
    for (auto& p : juce::StringArray::fromLines (d.description.toString())) if (p.isNotEmpty()) files.add (juce::File (p));
    dropFilesOnRow (row, files);
    sources.repaint();
}

void LibraryView::filesDropped (const juce::StringArray& paths, int x, int y)
{
    const int row = sourceRowAt ({ x, y });
    dropRow = -1;
    juce::Array<juce::File> files;
    for (auto& p : paths) if (Library::isAudioFile (juce::File (p))) files.add (juce::File (p));
    dropFilesOnRow (row, files);
    sources.repaint();
}

void LibraryView::browse (int delta)
{
    if (rows.empty()) return;
    const int r = juce::jlimit (0, (int) rows.size() - 1, juce::jmax (0, table.getSelectedRow()) + delta);
    table.selectRow (r);
    table.scrollToEnsureRowIsOnscreen (r);
}

void LibraryView::back()
{
    // BACK on the controller: step through the side list (Collection -> Suggested -> History -> playlists ...)
    int idx = 0;
    for (int i = 0; i < (int) sourceItems.size(); ++i)
        if (sourceItems[(size_t) i].type == current.type && sourceItems[(size_t) i].index == current.index) idx = i;
    for (int k = 1; k <= (int) sourceItems.size(); ++k)
    {
        const auto& s = sourceItems[(size_t) ((idx + k) % (int) sourceItems.size())];
        if (s.type == SourceType::all || s.type == SourceType::suggested || s.type == SourceType::history || s.type == SourceType::playlist || s.type == SourceType::folder)
        {
            selectSource (s);
            return;
        }
    }
}

juce::File LibraryView::selectedFile() const
{
    const int r = table.getSelectedRow();
    return r >= 0 && r < (int) rows.size() ? rows[(size_t) r].file : juce::File();
}

juce::File LibraryView::fileAfter (const juce::File& f) const
{
    for (size_t i = 0; i + 1 < rows.size(); ++i)
        if (rows[i].file == f) return rows[i + 1].file;
    return selectedFile();
}
