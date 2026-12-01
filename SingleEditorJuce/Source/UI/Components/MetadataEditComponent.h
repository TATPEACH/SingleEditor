#pragma once

#include "Document/SingleTrackDocument.h"
#include "Metadata/AudioFileMetadata.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace singleeditor
{
class MetadataEditComponent final : public juce::Component, private juce::ListBoxModel
{
public:
    explicit MetadataEditComponent(SingleTrackDocument&);
    ~MetadataEditComponent() override;
    void refresh(SingleTrackDocument::StatePtr, double cursor, std::optional<juce::Range<double>> selection);
    void selectCue(uint32_t id);
    bool finishField();
    void paint(juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;
    void visibilityChanged() override;
    bool keyPressed(const juce::KeyPress&) override;

    std::function<void(double)> onSeek;
    std::function<void(juce::Range<double>)> onSelectRange;
    std::function<void()> onSave;
    std::function<void(const std::vector<filemeta::Cue>&, double, std::optional<uint32_t>,
                       std::optional<juce::Range<double>>)>
        onOverlay;

private:
    enum class Page
    {
        recording,
        markers,
        loops
    };
    int getNumRows() override;
    void paintListBoxItem(int, juce::Graphics&, int, int, bool) override;
    void selectedRowsChanged(int) override;
    void listBoxItemClicked(int, const juce::MouseEvent&) override;
    void returnKeyPressed(int) override;
    void setPage(Page);
    void populate();
    void updateActions();
    void publishOverlay();
    void addItem();
    void removeItem();
    void selectRow(int, bool navigate);
    void syncSelection();
    bool apply(const filemeta::Values&, const juce::Result&);
    bool report(const juce::Result&);
    juce::String formatPosition(int64_t) const;
    std::optional<int64_t> parsePosition(const juce::String&) const;
    juce::String timeText(int64_t) const;

    SingleTrackDocument& document;
    SingleTrackDocument::StatePtr state;
    juce::File activeFile;
    std::shared_ptr<const filemeta::Source> source;
    filemeta::Values values;
    double cursorSeconds = 0;
    std::optional<juce::Range<double>> selection;
    std::optional<uint32_t> cueId, loopId;
    Page page = Page::markers;
    bool syncing = false, seconds = false;
    juce::String unavailable;
    juce::Viewport viewport;
    juce::Component body;
    juce::TextButton recordingTab{"Recording"}, markerTab{"Markers"}, loopTab{"Loops"};
    juce::Label section, secondarySection, empty, status;
    juce::ListBox list{"File annotations", this};
    std::array<juce::Label, 6> captions;
    class Field final : public juce::TextEditor
    {
    public:
        bool keyPressed(const juce::KeyPress& key) override;
    };
    std::array<Field, 6> fields;
    juce::TextButton add, remove{"Remove"}, units{"Samples"}, undo{"Undo"}, save{"Save"};
};
}
