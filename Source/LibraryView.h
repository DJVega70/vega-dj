#pragma once
#include "Controls.h"
#include "Engine.h"
#include "Library.h"

/** 16 sampler slots (the DDJ-1000 SAMPLER pads, pages 1 + 2). Click = play, right-click / drop = load. */
class SamplerView : public juce::Component, public juce::FileDragAndDropTarget, public juce::DragAndDropTarget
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
};

class LibraryView : public juce::Component, private juce::TableListBoxModel, private juce::ChangeListener
{
public:
    LibraryView (Library&, Engine&);
    ~LibraryView() override;

    void resized() override;
    void paint (juce::Graphics&) override;

    void browse (int delta);
    void back();
    juce::File selectedFile() const;
    juce::File fileAfter (const juce::File&) const;
    std::function<void (int deck, const juce::File&)> onLoad;
    std::function<int()> pickDeck;      // first free deck for double-click
    void rebuild();

private:
    // table
    int getNumRows() override;
    void paintRowBackground (juce::Graphics&, int row, int w, int h, bool selected) override;
    void paintCell (juce::Graphics&, int row, int col, int w, int h, bool selected) override;
    void cellDoubleClicked (int row, int col, const juce::MouseEvent&) override;
    void cellClicked (int row, int col, const juce::MouseEvent&) override;
    void sortOrderChanged (int col, bool forwards) override;
    juce::var getDragSourceDescription (const juce::SparseSet<int>&) override;
    // sources list
    void paintListBoxItem (int row, juce::Graphics&, int w, int h, bool selected);
    void listBoxItemClicked (int row, const juce::MouseEvent&);
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    int sourcesCount() const;

    struct SourcesModel : juce::ListBoxModel
    {
        LibraryView& owner;
        explicit SourcesModel (LibraryView& o) : owner (o) {}
        int getNumRows() override { return owner.sourcesCount(); }
        void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool s) override { owner.paintListBoxItem (row, g, w, h, s); }
        void listBoxItemClicked (int row, const juce::MouseEvent& e) override { owner.listBoxItemClicked (row, e); }
    } sourcesModel { *this };

    Library& library;
    Engine& engine;
    juce::TableListBox table { "tracks", this };
    juce::ListBox sources { "sources", &sourcesModel };
    juce::TextEditor search;
    juce::TextButton analyseButton { "ANALYSE ALL" };
    std::vector<TrackInfo> rows;
    int source = 0;       // 0 all, 1 history, 2.. folders
    int sortCol = 0; bool sortFwd = true;
    std::unique_ptr<juce::FileChooser> chooser;
};
