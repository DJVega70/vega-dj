#include "LibraryView.h"

namespace
{
    enum Cols { colTitle = 1, colArtist, colBpm, colKey, colTime };
    juce::Colour keyColour (int key)
    {
        if (key < 0) return Theme::textDim;
        const int num = analysis::camelot (key).getIntValue();
        return juce::Colour::fromHSV (std::fmod ((num - 1) / 12.0f + 0.55f, 1.0f), 0.65f, 0.95f, 1.0f);
    }
}

// =====================================================================  SamplerView
SamplerView::SamplerView (Engine& e) : engine (e) {}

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
    auto lab = getLocalBounds().reduced (8, 4).removeFromLeft (64);
    g.setColour (Theme::purple);
    g.setFont (Theme::ui (11.0f, true));
    g.drawText ("SAMPLER", lab.removeFromTop (lab.getHeight() / 2), juce::Justification::bottomLeft);
    g.setColour (Theme::textDim);
    g.setFont (Theme::ui (9.0f));
    g.drawText ("VOL " + juce::String ((int) (engine.samplerVol.load() * 100)) + "%", lab, juce::Justification::topLeft);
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

void SamplerView::filesDropped (const juce::StringArray& files, int x, int y)
{
    const int i = slotAt ({ x, y });
    if (i >= 0 && files.size() > 0) engine.loadSample (i, juce::File (files[0]));
    repaint();
}

void SamplerView::itemDropped (const SourceDetails& s)
{
    const int i = slotAt (s.localPosition.toInt());
    const juce::File f (s.description.toString());
    if (i >= 0 && f.existsAsFile()) engine.loadSample (i, f);
    repaint();
}

// =====================================================================  LibraryView
LibraryView::LibraryView (Library& l, Engine& e) : library (l), engine (e)
{
    auto& h = table.getHeader();
    h.addColumn ("TITLE", colTitle, 320, 80, 2000, juce::TableHeaderComponent::defaultFlags);
    h.addColumn ("ARTIST", colArtist, 220, 60, 1000, juce::TableHeaderComponent::defaultFlags);
    h.addColumn ("BPM", colBpm, 70, 50, 100, juce::TableHeaderComponent::defaultFlags);
    h.addColumn ("KEY", colKey, 60, 40, 100, juce::TableHeaderComponent::defaultFlags);
    h.addColumn ("TIME", colTime, 70, 50, 100, juce::TableHeaderComponent::defaultFlags);
    h.setStretchToFitActive (true);
    table.setRowHeight (21);
    table.setMultipleSelectionEnabled (false);
    table.setColour (juce::ListBox::backgroundColourId, Theme::bg);
    addAndMakeVisible (table);

    sources.setRowHeight (21);
    sources.setColour (juce::ListBox::backgroundColourId, Theme::panel);
    addAndMakeVisible (sources);

    search.setTextToShowWhenEmpty ("Search title, artist, BPM, key...", Theme::textFaint);
    search.onTextChange = [this] { rebuild(); };
    search.setFont (Theme::ui (13.0f));
    addAndMakeVisible (search);

    analyseButton.onClick = [this] { library.analyseAll (engine.formats); };
    addAndMakeVisible (analyseButton);

    library.addChangeListener (this);
    rebuild();
}

LibraryView::~LibraryView() { library.removeChangeListener (this); }

void LibraryView::changeListenerCallback (juce::ChangeBroadcaster*)
{
    sources.updateContent();
    rebuild();
}

int LibraryView::sourcesCount() const { return 2 + library.folders.size() + 1; }

void LibraryView::rebuild()
{
    const juce::File keep = selectedFile();
    rows.clear();
    const auto q = search.getText().trim();
    auto matches = [&q] (const TrackInfo& t)
    {
        if (q.isEmpty()) return true;
        return t.title.containsIgnoreCase (q) || t.artist.containsIgnoreCase (q) || (t.bpm > 0 && juce::String ((int) std::lround (t.bpm)) == q)
            || analysis::camelot (t.key).equalsIgnoreCase (q) || t.file.getFileName().containsIgnoreCase (q);
    };
    if (source == 1) { for (auto& t : library.history) if (matches (t)) rows.push_back (t); }
    else
    {
        const juce::File folder = source >= 2 && source - 2 < library.folders.size() ? library.folders[source - 2] : juce::File();
        for (auto& t : library.tracks)
            if ((folder == juce::File() || t.file.isAChildOf (folder)) && matches (t)) rows.push_back (t);
    }
    if (sortCol != 0)
    {
        std::stable_sort (rows.begin(), rows.end(), [this] (const TrackInfo& a, const TrackInfo& b)
        {
            int c = 0;
            switch (sortCol)
            {
                case colTitle: c = a.title.compareNatural (b.title); break;
                case colArtist: c = a.artist.compareNatural (b.artist); break;
                case colBpm: c = a.bpm < b.bpm ? -1 : (a.bpm > b.bpm ? 1 : 0); break;
                case colKey: c = analysis::camelot (a.key).compareNatural (analysis::camelot (b.key)); break;
                case colTime: c = a.duration < b.duration ? -1 : (a.duration > b.duration ? 1 : 0); break;
                default: break;
            }
            return sortFwd ? c < 0 : c > 0;
        });
    }
    table.updateContent();
    for (int i = 0; i < (int) rows.size(); ++i)
        if (rows[(size_t) i].file == keep) { table.selectRow (i); break; }
    if (table.getSelectedRow() < 0 && ! rows.empty()) table.selectRow (0);
    repaint();
}

void LibraryView::resized()
{
    auto r = getLocalBounds().reduced (4);
    auto left = r.removeFromLeft (200);
    analyseButton.setBounds (left.removeFromBottom (22));
    left.removeFromBottom (4);
    sources.setBounds (left);
    r.removeFromLeft (6);
    search.setBounds (r.removeFromTop (24));
    r.removeFromTop (4);
    table.setBounds (r);
}

void LibraryView::paint (juce::Graphics& g)
{
    g.fillAll (Theme::bg);
    g.setColour (Theme::line);
    g.drawRect (getLocalBounds());
    if (library.isScanning() || library.analyseTotal.load() > library.analysedCount.load())
    {
        juce::String s = library.isScanning() ? "Scanning folders..." : "Analysing " + juce::String (library.analysedCount.load()) + " / " + juce::String (library.analyseTotal.load());
        g.setColour (Theme::accent);
        g.setFont (Theme::ui (11.0f, true));
        g.drawText (s, search.getBounds().withTrimmedLeft (search.getWidth() - 220).reduced (8, 0), juce::Justification::centredRight);
    }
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
    g.setFont (Theme::ui (12.0f, col == colTitle));
    g.setColour (played ? Theme::textDim : Theme::text);
    juce::String s;
    switch (col)
    {
        case colTitle: s = t.title; break;
        case colArtist: s = t.artist; break;
        case colBpm: s = t.bpm > 0 ? juce::String (t.bpm, t.bpm == std::round (t.bpm) ? 0 : 2) : "-"; break;
        case colKey: s = analysis::camelot (t.key); g.setColour (keyColour (t.key)); g.setFont (Theme::ui (13.0f, true)); break;
        case colTime: s = t.duration > 0 ? juce::String ((int) t.duration / 60) + ":" + juce::String ((int) t.duration % 60).paddedLeft ('0', 2) : "-"; break;
        default: break;
    }
    g.drawText (s, 6, 0, w - 8, h, col >= colBpm ? juce::Justification::centred : juce::Justification::centredLeft, true);
}

void LibraryView::cellClicked (int row, int, const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu() || row < 0 || row >= (int) rows.size()) return;
    const auto f = rows[(size_t) row].file;
    juce::PopupMenu m;
    for (int d = 0; d < 4; ++d) m.addItem (d + 1, "Load to Deck " + juce::String (d + 1));
    juce::PopupMenu smp;
    for (int s = 0; s < 16; ++s) smp.addItem (100 + s, "Slot " + juce::String (s + 1));
    m.addSubMenu ("Load into sampler", smp);
    m.addItem (50, "Show in folder");
    m.showMenuAsync ({}, [this, f] (int r)
    {
        if (r >= 1 && r <= 4 && onLoad) onLoad (r - 1, f);
        else if (r >= 100) engine.loadSample (r - 100, f);
        else if (r == 50) f.revealToUser();
    });
}

void LibraryView::cellDoubleClicked (int row, int, const juce::MouseEvent&)
{
    if (row >= 0 && row < (int) rows.size() && onLoad && pickDeck) onLoad (pickDeck(), rows[(size_t) row].file);
}

void LibraryView::sortOrderChanged (int col, bool forwards)
{
    sortCol = col; sortFwd = forwards;
    rebuild();
}

juce::var LibraryView::getDragSourceDescription (const juce::SparseSet<int>& sel)
{
    if (sel.isEmpty()) return {};
    const int r = sel[0];
    return r >= 0 && r < (int) rows.size() ? juce::var (rows[(size_t) r].file.getFullPathName()) : juce::var();
}

void LibraryView::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    const bool current = row == source;
    if (current) { g.setColour (juce::Colour (0xff1c4f9c)); g.fillRect (0, 0, w, h); }
    juce::ignoreUnused (selected);
    g.setFont (Theme::ui (12.0f, current));
    if (row == 0) { g.setColour (Theme::text); g.drawText ("All Tracks  (" + juce::String ((int) library.tracks.size()) + ")", 10, 0, w - 12, h, juce::Justification::centredLeft); }
    else if (row == 1) { g.setColour (Theme::text); g.drawText ("History", 10, 0, w - 12, h, juce::Justification::centredLeft); }
    else if (row - 2 < library.folders.size())
    {
        g.setColour (Theme::textDim);
        const auto f = library.folders[row - 2];
        int same = 0;
        for (auto& o : library.folders) if (o.getFileName() == f.getFileName()) ++same;
        const auto name = same > 1 ? f.getFileName() + "  (" + f.getParentDirectory().getFileName() + ")" : f.getFileName();
        g.drawText (name, 22, 0, w - 24, h, juce::Justification::centredLeft);
    }
    else { g.setColour (Theme::accent); g.drawText ("+ Add music folder", 10, 0, w - 12, h, juce::Justification::centredLeft); }
}

void LibraryView::listBoxItemClicked (int row, const juce::MouseEvent& e)
{
    if (row == 2 + library.folders.size())
    {
        chooser = std::make_unique<juce::FileChooser> ("Add a music folder", juce::File::getSpecialLocation (juce::File::userMusicDirectory));
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [this] (const juce::FileChooser& fc) { if (fc.getResult().isDirectory()) library.addFolder (fc.getResult()); });
        return;
    }
    if (e.mods.isPopupMenu() && row >= 2)
    {
        juce::PopupMenu m;
        m.addItem (1, "Remove folder from library");
        m.addItem (2, "Rescan");
        m.showMenuAsync ({}, [this, row] (int r)
        {
            if (r == 1) { library.removeFolder (row - 2); source = 0; }
            if (r == 2) library.rescan();
        });
        return;
    }
    source = row;
    sources.repaint();
    rebuild();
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
    source = source == 0 ? 1 : 0;
    sources.repaint();
    rebuild();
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
