#pragma once
#include "Controls.h"
#include "Engine.h"
#include "Library.h"

/** 16 sampler slots (the DDJ-1000 SAMPLER pads, pages 1 + 2). Click = play, right-click / drop = load. */
class SamplerView : public juce::Component, public juce::FileDragAndDropTarget, public juce::DragAndDropTarget, private juce::Timer
{
public:
    explicit SamplerView (Engine&);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void filesDropped (const juce::StringArray&, int x, int y) override;
    bool isInterestedInDragSource (const SourceDetails&) override { return true; }
    void itemDropped (const SourceDetails&) override;
private:
    int slotAt (juce::Point<int>) const;
    juce::Rectangle<int> slotBounds (int) const;
    Engine& engine;
    std::unique_ptr<juce::FileChooser> chooser;
    int pressed = -1;
    bool looperMode = false;
    void timerCallback() override { if (looperMode) repaint(); }
    void paintLooper (juce::Graphics&);
    void looperClick (const juce::MouseEvent&);
    juce::Rectangle<int> labelArea() const { return getLocalBounds().reduced (6, 4).removeFromLeft (70); }
public:
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void toggleLooper() { looperMode = ! looperMode; repaint(); }
};

struct SuggestRef { double bpm = 0; int key = -1; int energy = 0; juce::File file; int deck = -1; };

class LibraryView : public juce::Component, public juce::DragAndDropTarget, public juce::FileDragAndDropTarget,
                    private juce::TableListBoxModel, private juce::ChangeListener, private juce::Timer
{
public:
    LibraryView (Library&, Engine&);
    ~LibraryView() override;

    void resized() override;
    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;

    void browse (int delta);
    void back();
    void focusSearch() { search.grabKeyboardFocus(); }
    juce::File selectedFile() const;
    juce::Array<juce::File> currentFiles() const { juce::Array<juce::File> a; for (auto& r : rows) a.add (r.file); return a; }
    juce::File fileAfter (const juce::File&) const;
    std::function<void (int deck, const juce::File&)> onLoad;
    std::function<int()> pickDeck;           // first free deck for double-click
    std::function<SuggestRef()> suggestRef;  // what is playing now (for SUGGESTED)
    std::function<void (const juce::Array<juce::File>&)> onPrepareStems;
    std::function<void (int playlist)> onExportUsb;
    std::function<void()> onImportMusic, onRemoveDuplicates, onCueSheet;
    std::function<void (const juce::Array<juce::File>&)> onFixMeta;   // empty: tracks not looked up yet     // -1: choose in the dialog
    void rebuild();
    void repaintRows() { table.repaint(); }
    void showSuggestions() { selectSource ({ SourceType::suggested, 0 }); }

    // drops on playlists in the side list
    bool isInterestedInDragSource (const SourceDetails&) override { return true; }
    void itemDragMove (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override { dropRow = -1; sources.repaint(); }
    void itemDropped (const SourceDetails&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void fileDragMove (const juce::StringArray&, int, int) override;
    void fileDragExit (const juce::StringArray&) override { dropRow = -1; sources.repaint(); }
    void filesDropped (const juce::StringArray&, int, int) override;

    enum class SourceType { all, history, suggested, header, playlist, newPlaylist, newCrate, folder, addFolder, duplicates, missing, importRb, exportUsb, importMusic, removeDups, cueSheet, fixMeta };
    struct Source { SourceType type; int index; juce::String label; };

private:
    // table
    int getNumRows() override;
    void paintRowBackground (juce::Graphics&, int row, int w, int h, bool selected) override;
    void paintCell (juce::Graphics&, int row, int col, int w, int h, bool selected) override;
    void cellDoubleClicked (int row, int col, const juce::MouseEvent&) override;
    void returnKeyPressed (int row) override { if (row >= 0 && row < (int) rows.size() && onLoad && pickDeck) onLoad (pickDeck(), rows[(size_t) row].file); }
    void deleteKeyPressed (int) override;
    void cellClicked (int row, int col, const juce::MouseEvent&) override;
    void sortOrderChanged (int col, bool forwards) override;
    juce::var getDragSourceDescription (const juce::SparseSet<int>&) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;

    void paintSource (int row, juce::Graphics&, int w, int h, bool selected);
    void sourceClicked (int row, const juce::MouseEvent&);
    void selectSource (Source);
    void buildSources();
    int sourceRowAt (juce::Point<int> posInThis) const;
    juce::Array<juce::File> selectedFiles() const;
    void showTrackMenu (int row);
    bool dirty = false; int lastViewY = -1; juce::uint32 lastScroll = 0, ticks = 0;
    void dropFilesOnRow (int row, const juce::Array<juce::File>&);

    struct SourcesModel : juce::ListBoxModel
    {
        LibraryView& owner;
        explicit SourcesModel (LibraryView& o) : owner (o) {}
        int getNumRows() override { return (int) owner.sourceItems.size(); }
        void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool s) override { owner.paintSource (row, g, w, h, s); }
        void listBoxItemClicked (int row, const juce::MouseEvent& e) override { owner.sourceClicked (row, e); }
    } sourcesModel { *this };

    Library& library;
    Engine& engine;
    juce::TableListBox table { "tracks", this };
    juce::ListBox sources { "sources", &sourcesModel };
    juce::TextEditor search;
    juce::TextButton analyseButton { "ANALYSE ALL" };
    std::vector<Source> sourceItems;
    Source current { SourceType::all, 0, {} };
    std::vector<TrackInfo> rows;
    std::vector<juce::String> rowNote;       // MATCH column (suggestions)
    int sortCol = 0; bool sortFwd = true;
    int dropRow = -1;
    SuggestRef lastRef;
    std::unique_ptr<juce::FileChooser> chooser;
};
