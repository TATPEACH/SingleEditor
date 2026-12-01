#include "MetadataEditComponent.h"
#include "UI/LookAndFeel/ModernPanelPainter.h"
#include <algorithm>
#include <charconv>
#include <cmath>

namespace singleeditor
{
namespace
{
template <class T> int rowOf(const std::vector<T>& rows, std::optional<uint32_t> id)
{
    const auto it = std::find_if(rows.begin(), rows.end(), [id](const auto& row) { return row.id == id; });
    return it == rows.end() ? -1 : static_cast<int>(it - rows.begin());
}
void setLabel(juce::Label& label, const juce::String& text) { label.setText(text, juce::dontSendNotification); }
}

MetadataEditComponent::MetadataEditComponent(SingleTrackDocument& d) : document(d)
{
    setTitle("Metadata Edit");
    getProperties().set("workspace.headerHeight", ModernPanelPainter::headerHeight);
    viewport.setViewedComponent(&body, false);
    viewport.setScrollBarsShown(true, false);
    viewport.setScrollBarThickness(6);
    addAndMakeVisible(viewport);
    for (auto* button : {&recordingTab, &markerTab, &loopTab, &undo, &save})
        addAndMakeVisible(button);
    for (auto* button : {&add, &remove, &units})
        body.addAndMakeVisible(button);
    for (auto* label : {&section, &secondarySection, &empty})
        body.addAndMakeVisible(label);
    addAndMakeVisible(status);
    body.addAndMakeVisible(list);
    list.setRowHeight(30);
    list.setOutlineThickness(0);
    list.setColour(juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    recordingTab.onClick = [this] { setPage(Page::recording); };
    markerTab.onClick = [this] { setPage(Page::markers); };
    loopTab.onClick = [this] { setPage(Page::loops); };
    recordingTab.setConnectedEdges(juce::Button::ConnectedOnRight);
    markerTab.setConnectedEdges(juce::Button::ConnectedOnLeft | juce::Button::ConnectedOnRight);
    loopTab.setConnectedEdges(juce::Button::ConnectedOnLeft);
    add.onClick = [this] { addItem(); };
    remove.onClick = [this] { removeItem(); };
    remove.getProperties().set("ghostButton", true);
    units.getProperties().set("ghostButton", true);
    units.setTooltip("Switch between sample frames and seconds");
    units.onClick = [this]
    {
        if (finishField())
        {
            seconds = !seconds;
            populate();
        }
    };
    undo.getProperties().set("ghostButton", true);
    undo.setTooltip("Undo the last document edit (Ctrl+Z)");
    undo.onClick = [this]
    {
        if (finishField())
            document.undo();
    };
    save.onClick = [this]
    {
        if (finishField() && onSave)
            onSave();
    };
    save.setTooltip("Save this document (Ctrl+S)");
    for (size_t i = 0; i < fields.size(); ++i)
    {
        auto& field = fields[i];
        body.addChildComponent(field);
        body.addChildComponent(captions[i]);
        field.setFont(ModernTypography::font(13));
        field.setSelectAllWhenFocused(true);
        field.onReturnKey = [this]
        {
            if (finishField())
                (page == Page::markers ? markerTab : page == Page::loops ? loopTab : recordingTab).grabKeyboardFocus();
        };
        field.onFocusLost = [this]
        {
            if (!syncing)
                finishField();
        };
        field.onEscapeKey = [this] { populate(); };
        field.onTextChange = [this]
        {
            if (!syncing && source)
                save.setEnabled(true);
        };
    }
    setLabel(status, "Open a recording");
    lookAndFeelChanged();
    populate();
}

MetadataEditComponent::~MetadataEditComponent()
{
    syncing = true;
    list.setModel(nullptr);
    for (auto& field : fields)
        field.onFocusLost = nullptr;
    viewport.setViewedComponent(nullptr, false);
}

namespace
{
// Windows text input can deliver Ctrl+A..Z as their ASCII control codes.
int shortcutLetter(const juce::KeyPress& key)
{
    const auto code = key.getKeyCode();
    return code >= 1 && code <= 26 ? 'A' + code - 1 : code;
}
}

bool MetadataEditComponent::Field::keyPressed(const juce::KeyPress& key)
{
    if (key.getModifiers().isCommandDown() || key.getModifiers().isCtrlDown())
    {
        const auto letter = shortcutLetter(key);
        if (letter == 'A') { selectAll(); return true; }
        if (letter == 'S')
            if (auto* mag = findParentComponentOfClass<MetadataEditComponent>())
                return mag->keyPressed(key);
        if (letter == 'C' || letter == 'X' || letter == 'V' || letter == 'Z' || letter == 'Y')
            return juce::TextEditor::keyPressed(juce::KeyPress(letter, key.getModifiers(), 0));
    }
    return juce::TextEditor::keyPressed(key);
}

void MetadataEditComponent::visibilityChanged()
{
    if (isShowing())
        publishOverlay();
    else if (onOverlay)
        onOverlay({}, 0, {}, {});
}

bool MetadataEditComponent::keyPressed(const juce::KeyPress& key)
{
    if (!key.getModifiers().isCommandDown() && !key.getModifiers().isCtrlDown())
        return false;
    if (shortcutLetter(key) == 'S' && !key.getModifiers().isShiftDown())
    {
        if (finishField() && onSave)
            onSave();
        return true;
    }
    if (shortcutLetter(key) == 'Y' && finishField()) return document.redo();
    if (shortcutLetter(key) == 'Z' && finishField())
        return key.getModifiers().isShiftDown() ? document.redo() : document.undo();
    return false;
}

void MetadataEditComponent::lookAndFeelChanged()
{
    for (auto* label : {&section, &secondarySection, &empty, &status})
    {
        label->setBorderSize({});
        label->setFont(ModernTypography::font(label == &section || label == &secondarySection ? 12.0f : 11.5f,
                                              label == &section || label == &secondarySection ? juce::Font::bold
                                                                                              : juce::Font::plain));
        label->setColour(juce::Label::textColourId, label == &section || label == &secondarySection
                                                        ? RendererVisualStyle::primaryText()
                                                        : RendererVisualStyle::secondaryText());
    }
    for (auto& label : captions)
    {
        label.setBorderSize({});
        label.setFont(ModernTypography::font(11.5f));
        label.setColour(juce::Label::textColourId, RendererVisualStyle::secondaryText());
    }
}

void MetadataEditComponent::refresh(SingleTrackDocument::StatePtr next, double transportTime,
                                    std::optional<juce::Range<double>> range)
{
    cursorSeconds = transportTime;
    selection = range;
    const auto file = next ? document.getDocumentFile() : juce::File();
    if (state == next && activeFile == file)
    {
        updateActions();
        return;
    }
    const bool sameFile = next && state && file == activeFile && next->sourceFileWitness == state->sourceFileWitness;
    state = std::move(next);
    activeFile = file;
    if (!sameFile)
    {
        cueId.reset();
        loopId.reset();
        source.reset();
    }
    unavailable = "Open a WAV, BWF or AIFF recording to edit its metadata.";
    if (state && state->info.isValid())
    {
        if (state->info.metadataSource && filemeta::sameContainer(state->info.metadataSource->format, file))
            source = state->info.metadataSource;
        else if (!source)
        {
            const auto result = document.openEditableMetadata(source);
            if (result.failed())
                unavailable = result.getErrorMessage();
        }
    }
    else
        source.reset();
    values = source ? filemeta::fromFacts(*source, state->info.metadata) : filemeta::Values{};
    populate();
}

void MetadataEditComponent::setPage(Page next)
{
    if (page == next || !finishField())
        return;
    page = next;
    viewport.setViewPosition(0, 0);
    populate();
}

void MetadataEditComponent::syncSelection()
{
    const auto normalise = [](const auto& rows, auto& id)
    {
        if (rowOf(rows, id) < 0)
            id = rows.empty() ? std::optional<uint32_t>{} : std::optional<uint32_t>{rows.front().id};
    };
    normalise(values.cues, cueId);
    normalise(values.loops, loopId);
}

void MetadataEditComponent::populate()
{
    const juce::ScopedValueSetter<bool> guard(syncing, true);
    syncSelection();
    const bool recording = page == Page::recording, markers = page == Page::markers;
    const auto row = markers ? rowOf(values.cues, cueId) : rowOf(values.loops, loopId);
    const bool bwf = source && source->format == filemeta::Format::wave;
    for (auto [button, which] :
         {std::pair{&recordingTab, Page::recording}, {&markerTab, Page::markers}, {&loopTab, Page::loops}})
        button->setToggleState(page == which, juce::dontSendNotification);
    setLabel(section, recording ? "Broadcast Wave" : markers ? "Cue markers" : "Sampler loops");
    setLabel(secondarySection, "iXML");
    list.setVisible(source && !recording && getNumRows() > 0);
    list.updateContent();
    if (row >= 0 && !recording)
        list.selectRow(row, true);
    else
        list.deselectAllRows();
    list.repaint();
    add.setVisible(source && !recording);
    remove.setVisible(source && !recording && row >= 0);
    units.setVisible(source && !recording);
    units.setButtonText(seconds ? "Seconds" : "Samples");
    add.setButtonText(markers ? "+ At cursor" : "+ From selection");
    add.setTooltip(markers ? "Add a named cue at the playback cursor"
                           : "Use the selected waveform range as a sampler loop");
    const bool showEmpty = !source || (recording ? !bwf : row < 0);
    empty.setVisible(showEmpty);
    setLabel(empty, !source     ? unavailable
                    : recording ? "BWF and iXML recording fields are available in WAV files."
                    : markers   ? "Place the cursor, then add your first cue."
                                : "Drag a range on the waveform, then add a loop.");
    section.setVisible(source && (!recording || bwf));
    secondarySection.setVisible(recording && bwf);
    const char* recordingNames[] = {"Description", "Originator", "Originator reference", "Scene", "Take", "Note"};
    for (size_t i = 0; i < fields.size(); ++i)
    {
        const bool visible = source && (recording ? bwf : row >= 0 && i < 2);
        auto& field = fields[i];
        field.setVisible(visible);
        captions[i].setVisible(visible);
        if (!visible)
            continue;
        const juce::String label = recording ? recordingNames[i]
                                   : markers ? (i == 0 ? "Name" : "Position")
                                             : (i == 0 ? "Start (inclusive)" : "End (exclusive)");
        field.setTitle(label);
        field.setTooltip(label);
        setLabel(captions[i], label);
        const auto text = recording ? values.recording[i]
                          : markers ? (i == 0 ? values.cues[row].name : formatPosition(values.cues[row].frame))
                                    : formatPosition(i == 0 ? values.loops[row].start : values.loops[row].end);
        if (field.getText() != text)
            field.setText(text, false);
    }
    setLabel(status, source ? (document.hasUnsavedChanges() ? "Unsaved changes" : "Saved") : juce::String{});
    status.setTooltip({});
    updateActions();
    publishOverlay();
    resized();
}

void MetadataEditComponent::updateActions()
{
    const bool valid = source && state;
    undo.setEnabled(valid && document.canUndo());
    add.setEnabled(valid && (page == Page::markers || (selection && !selection->isEmpty())));
    if (!std::any_of(fields.begin(), fields.end(), [](const auto& e) { return e.hasKeyboardFocus(true); }))
        save.setEnabled(valid && document.hasUnsavedChanges());
    if (valid && !document.hasUnsavedChanges() && status.getText() == "Unsaved changes")
        setLabel(status, "Saved");
}

juce::String MetadataEditComponent::timeText(int64_t frame) const
{
    return juce::String(static_cast<double>(frame) / state->info.sampleRate, 6)
               .trimCharactersAtEnd("0")
               .trimCharactersAtEnd(".") +
           " s";
}
juce::String MetadataEditComponent::formatPosition(int64_t frame) const
{
    return seconds ? juce::String(static_cast<double>(frame) / state->info.sampleRate, 9)
                   : juce::String(static_cast<juce::int64>(frame));
}
std::optional<int64_t> MetadataEditComponent::parsePosition(const juce::String& value) const
{
    const auto text = value.trim().toStdString();
    if (text.empty())
        return {};
    const auto* end = text.data() + text.size();
    if (!seconds)
    {
        int64_t n = 0;
        const auto r = std::from_chars(text.data(), end, n);
        if (r.ec == std::errc{} && r.ptr == end && n >= 0)
            return n;
    }
    else
    {
        double n = 0;
        const auto r = std::from_chars(text.data(), end, n);
        const auto samples = n * state->info.sampleRate;
        if (r.ec == std::errc{} && r.ptr == end && std::isfinite(samples) && samples >= 0 &&
            samples <= state->info.numSamples + 0.5)
            return std::llround(samples);
    }
    return {};
}

bool MetadataEditComponent::report(const juce::Result& result)
{
    if (result.wasOk())
        return true;
    setLabel(status, result.getErrorMessage());
    status.setTooltip(result.getErrorMessage());
    return false;
}

bool MetadataEditComponent::apply(const filemeta::Values& next, const juce::Result& check)
{
    if (!report(check))
        return false;
    if (next == values)
        return true;
    if (!report(document.editFileMetadata(state, source, next)))
        return false;
    state = document.getState();
    values = next;
    populate();
    return true;
}

bool MetadataEditComponent::finishField()
{
    if (syncing || !source || !state)
        return true;
    auto next = values;
    if (page == Page::recording)
    {
        if (source->format != filemeta::Format::wave)
            return true;
        for (size_t i = 0; i < fields.size(); ++i)
            next.recording[i] = fields[i].getText();
        return apply(next, juce::Result::ok());
    }
    const auto posError =
        juce::Result::fail(seconds ? "Enter a valid position in seconds." : "Enter a whole sample frame.");
    if (page == Page::markers && cueId)
    {
        const auto frame = parsePosition(fields[1].getText());
        if (!frame)
            return report(posError);
        const auto& cue = values.cues[static_cast<size_t>(rowOf(values.cues, cueId))];
        const bool moved = cue.frame != *frame;
        const auto result = next.putCue(source->format, cueId, *frame, fields[0].getText(), state->info.numSamples);
        if (!apply(next, result)) return false;
        if (moved && onSeek) onSeek(*frame / state->info.sampleRate);
        return true;
    }
    if (page == Page::loops && loopId)
    {
        const auto a = parsePosition(fields[0].getText()), b = parsePosition(fields[1].getText());
        if (!a || !b)
            return report(posError);
        const auto& loop = values.loops[static_cast<size_t>(rowOf(values.loops, loopId))];
        const bool moved = loop.start != *a || loop.end != *b;
        const auto result = next.putLoop(source->format, loopId, *a, *b, state->info.numSamples);
        if (!apply(next, result)) return false;
        if (moved && onSelectRange) onSelectRange({ *a / state->info.sampleRate, *b / state->info.sampleRate });
        return true;
    }
    return true;
}

void MetadataEditComponent::addItem()
{
    if (!state || !source || !finishField())
        return;
    auto next = values;
    const auto frames = state->info.numSamples;
    const auto frame = [&](double t)
    { return juce::jlimit<int64_t>(0, frames, std::llround(t * state->info.sampleRate)); };
    if (page == Page::markers)
    {
        const auto r = next.putCue(source->format, {}, juce::jmin(frames - 1, frame(cursorSeconds)),
                                   "Cue " + juce::String(static_cast<int>(next.cues.size()) + 1), frames);
        if (!report(r))
            return;
        cueId = next.cues.back().id;
    }
    else
    {
        if (!selection)
            return;
        const auto r = next.putLoop(source->format, {}, frame(selection->getStart()), frame(selection->getEnd()), frames);
        if (!report(r))
            return;
        loopId = next.loops.back().id;
    }
    if (!apply(next, juce::Result::ok())) return;
    if (page == Page::loops && selection && onSelectRange)
        onSelectRange(*selection);
    if (page == Page::markers)
    {
        fields[0].grabKeyboardFocus();
        fields[0].selectAll();
    }
}
void MetadataEditComponent::removeItem()
{
    if (!source || !finishField())
        return;
    auto next = values;
    if (page == Page::markers && cueId)
    {
        if (!report(next.removeCue(*cueId)))
            return;
    }
    else if (page == Page::loops && loopId)
        std::erase_if(next.loops, [id = *loopId](const auto& l) { return l.id == id; });
    else
        return;
    apply(next, juce::Result::ok());
}

int MetadataEditComponent::getNumRows()
{
    return static_cast<int>(page == Page::markers ? values.cues.size() : page == Page::loops ? values.loops.size() : 0);
}
void MetadataEditComponent::paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (row < 0 || row >= getNumRows())
        return;
    auto rect = juce::Rectangle<int>(0, 1, width, height - 2);
    if (selected)
    {
        g.setColour(RendererVisualStyle::accentSoft());
        g.fillRoundedRectangle(rect.toFloat(), 5);
        g.setColour(RendererVisualStyle::accentBlue());
        g.fillRoundedRectangle(1, 6, 2, static_cast<float>(height - 12), 1);
    }
    auto text = rect.reduced(8, 0);
    const bool marker = page == Page::markers;
    const auto prefix = marker ? "C" : "L";
    g.setColour(RendererVisualStyle::accentBlue());
    g.setFont(ModernTypography::font(10, juce::Font::bold));
    g.drawText(prefix + juce::String(row + 1), text.removeFromLeft(28), juce::Justification::centredLeft);
    const auto pos =
        marker ? timeText(values.cues[row].frame) : timeText(values.loops[row].end - values.loops[row].start);
    g.setColour(RendererVisualStyle::secondaryText());
    g.setFont(ModernTypography::font(11));
    g.drawText(pos, text.removeFromRight(juce::jmin(90, text.getWidth() / 2)), juce::Justification::centredRight);
    const auto name = marker ? (values.cues[row].name.isEmpty() ? juce::String("Unnamed cue") : values.cues[row].name)
                      : source->format == filemeta::Format::aiff
                          ? juce::String(values.loops[row].id == 0 ? "Sustain" : "Release")
                          : "Loop " + juce::String(row + 1);
    g.setColour(RendererVisualStyle::primaryText());
    g.setFont(ModernTypography::font(12.5f));
    g.drawText(name, text, juce::Justification::centredLeft);
}
void MetadataEditComponent::selectedRowsChanged(int row)
{
    if (!syncing && row >= 0 && row < getNumRows() && finishField())
        selectRow(row, false);
}
void MetadataEditComponent::listBoxItemClicked(int row, const juce::MouseEvent&)
{
    returnKeyPressed(row);
}
void MetadataEditComponent::returnKeyPressed(int row)
{
    if (row >= 0 && row < getNumRows() && finishField()) selectRow(row, true);
}
void MetadataEditComponent::selectRow(int row, bool navigate)
{
    if (!state || !source)
        return;
    if (page == Page::markers)
    {
        const auto cue = values.cues[static_cast<size_t>(row)];
        cueId = cue.id;
        populate();
        if (navigate && onSeek)
            onSeek(cue.frame / state->info.sampleRate);
    }
    else
    {
        const auto l = values.loops[static_cast<size_t>(row)];
        loopId = l.id;
        populate();
        if (navigate && onSelectRange)
            onSelectRange({l.start / state->info.sampleRate, l.end / state->info.sampleRate});
    }
}
void MetadataEditComponent::selectCue(uint32_t id)
{
    const auto row = rowOf(values.cues, id);
    if (row >= 0 && finishField())
    {
        page = Page::markers;
        selectRow(row, true);
    }
}
void MetadataEditComponent::publishOverlay()
{
    if (!onOverlay)
        return;
    if (!state || !source)
    {
        onOverlay({}, 0, {}, {});
        return;
    }
    std::optional<juce::Range<double>> range;
    const auto row = rowOf(values.loops, loopId);
    if (page == Page::loops && row >= 0)
        range.emplace(values.loops[row].start / state->info.sampleRate, values.loops[row].end / state->info.sampleRate);
    onOverlay(values.cues, state->info.sampleRate, page == Page::markers ? cueId : std::optional<uint32_t>{}, range);
}
void MetadataEditComponent::paint(juce::Graphics& g)
{
    ModernPanelPainter::paint(g, getLocalBounds(), "Metadata Edit", ModernPanelPainter::Icon::markers);
}
void MetadataEditComponent::resized()
{
    auto area = getLocalBounds().withTrimmedTop(ModernPanelPainter::headerHeight).reduced(8, 5);
    auto tabs = area.removeFromTop(26);
    const int tab = tabs.getWidth() / 3;
    recordingTab.setBounds(tabs.removeFromLeft(tab));
    markerTab.setBounds(tabs.removeFromLeft(tab));
    loopTab.setBounds(tabs);
    auto footer = area.removeFromBottom(28);
    save.setBounds(footer.removeFromRight(54).reduced(0, 2));
    undo.setBounds(footer.removeFromRight(46).reduced(1, 2));
    status.setBounds(footer.withTrimmedRight(4));
    area.removeFromTop(5);
    viewport.setBounds(area);
    const int width = juce::jmax(1, area.getWidth() - viewport.getScrollBarThickness() - 2);
    int y = 3;
    auto row = [&](int h)
    {
        auto r = juce::Rectangle<int>(1, y, width, h);
        y += h;
        return r;
    };
    if (section.isVisible())
    {
        auto heading = row(25);
        if (units.isVisible())
            units.setBounds(heading.removeFromRight(65).reduced(0, 1));
        section.setBounds(heading);
    }
    if (list.isVisible())
        list.setBounds(row(juce::jlimit(30, 150, getNumRows() * 30)));
    if (empty.isVisible())
        empty.setBounds(row(46));
    if (add.isVisible())
    {
        y += 3;
        auto actions = row(28);
        if (remove.isVisible())
            remove.setBounds(actions.removeFromRight(juce::jmin(70, actions.getWidth() / 3)));
        add.setBounds(actions.removeFromLeft(juce::jmin(125, actions.getWidth())));
        y += 6;
    }
    for (size_t i = 0; i < fields.size(); ++i)
    {
        if (!fields[i].isVisible())
            continue;
        if (i == 3 && secondarySection.isVisible())
        {
            y += 7;
            secondarySection.setBounds(row(24));
        }
        captions[i].setBounds(row(17));
        fields[i].setBounds(row(26));
        y += 4;
    }
    body.setSize(width + 2, juce::jmax(y + 3, area.getHeight()));
}
}
