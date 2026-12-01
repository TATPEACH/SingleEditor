#include "Document/SingleTrackDocument.h"
#include "Metadata/AudioFileMetadata.h"
#include "Recovery/RecoveryAudioGraph.h"
#include "WindowsTestJunction.h"
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace
{
using namespace singleeditor;
using namespace filemeta;

void require(bool ok, const juce::String& reason)
{
    if (!ok)
        throw std::runtime_error(reason.toStdString());
}
void check(const juce::Result& result) { require(result.wasOk(), result.getErrorMessage()); }

void chunk(juce::MemoryOutputStream& out, const char* tag, const juce::MemoryBlock& data, bool big)
{
    out.write(tag, 4);
    if (big)
        out.writeIntBigEndian(static_cast<int>(data.getSize()));
    else
        out.writeInt(static_cast<int>(data.getSize()));
    out.write(data.getData(), data.getSize());
    if (data.getSize() & 1)
        out.writeByte(0);
}

void fixture(const juce::File& file, bool big, bool floating = false)
{
    juce::MemoryOutputStream out, header, samples;
    constexpr int frames = 48000;
    const int bytes = floating ? 4 : 2;
    out.write(big ? "FORM" : "RIFF", 4);
    out.writeInt(0);
    out.write(big ? "AIFF" : "WAVE", 4);
    if (big)
    {
        header.writeShortBigEndian(1);
        header.writeIntBigEndian(frames);
        header.writeShortBigEndian(16);
        const uint8_t rate[]{0x40, 0x0e, 0xbb, 0x80, 0, 0, 0, 0, 0, 0};
        header.write(rate, sizeof(rate));
        samples.writeIntBigEndian(0);
        samples.writeIntBigEndian(0);
    }
    else
    {
        header.writeShort(floating ? 3 : 1);
        header.writeShort(1);
        header.writeInt(48000);
        header.writeInt(48000 * bytes);
        header.writeShort(static_cast<short>(bytes));
        header.writeShort(static_cast<short>(bytes * 8));
    }
    for (int i = 0; i < frames; ++i)
    {
        const auto amplitude = static_cast<float>(std::cos(i * 2.0 * juce::MathConstants<double>::pi * 250.0 / 48000.0));
        if (floating)
            samples.writeFloat(1.6f * amplitude);
        else if (big)
            samples.writeShortBigEndian(static_cast<short>(12000 * amplitude));
        else
            samples.writeShort(static_cast<short>(12000 * amplitude));
    }
    chunk(out, big ? "COMM" : "fmt ", header.getMemoryBlock(), big);
    chunk(out, "Xtra", juce::MemoryBlock("SE odd opaque", 13), big);
    if (!big)
    {
        constexpr char xml[] = "<BWFXML><SCENE>Original</SCENE><VENDOR keep=\"yes\">room A</VENDOR></BWFXML>";
        chunk(out, "iXML", juce::MemoryBlock(xml, sizeof(xml) - 1), false);
    }
    chunk(out, big ? "SSND" : "data", samples.getMemoryBlock(), big);
    const auto size = static_cast<int>(out.getDataSize() - 8);
    out.setPosition(4);
    if (big)
        out.writeIntBigEndian(size);
    else
        out.writeInt(size);
    require(file.replaceWithData(out.getData(), static_cast<size_t>(size) + 8), "Write fixture");
}

juce::MemoryBlock readChunk(const juce::File& file, const char* tag, bool big = false)
{
    auto in = file.createInputStream();
    require(in != nullptr, "Missing output: " + file.getFullPathName());
    in->setPosition(12);
    while (in->getPosition() + 8 <= in->getTotalLength())
    {
        char four[4];
        in->read(four, 4);
        const auto size = static_cast<uint32_t>(big ? in->readIntBigEndian() : in->readInt());
        const auto pos = in->getPosition();
        require(pos + size <= in->getTotalLength(), "Invalid output chunk size");
        if (std::memcmp(four, tag, 4) == 0)
        {
            juce::MemoryBlock bytes;
            in->readIntoMemoryBlock(bytes, size);
            return bytes;
        }
        in->setPosition(pos + size + (size & 1));
    }
    return {};
}
void persist(SingleTrackDocument& d, const juce::File& target, bool saveAs)
{
    const auto snapshot = d.createSaveSnapshot(target, saveAs ? SingleTrackDocument::SaveIntent::saveAs
                                                              : SingleTrackDocument::SaveIntent::checkpoint);
    const auto result = SingleTrackDocument::writeSaveSnapshot(snapshot);
    require(result.succeeded, "Save: " + result.errorMessage);
    require(d.markSaveSnapshotCommitted(snapshot, result), "Acknowledge save");
}
void exercise(const juce::File& folder, bool aiff, bool floating)
{
    const juce::String stem = aiff ? "instrument" : floating ? "float" : "wwise";
    const juce::String ext = aiff ? ".aiff" : ".wav";
    const auto input = folder.getChildFile(stem + "-source" + ext), output = folder.getChildFile(stem + "-edited" + ext);
    fixture(input, aiff, floating);
    SingleTrackDocument d;
    require(d.loadFile(input), "Open " + stem);
    std::shared_ptr<const Source> source;
    check(d.openEditableMetadata(source));
    auto values = fromFacts(*source, d.getState()->info.metadata);
    const auto original = values;
    const auto format = source->format;
    if (!aiff)
    {
        require(values.recording[scene] == "Original", "Read existing iXML");
        values.recording[description] = "Outdoor recording";
        values.recording[scene] = "Courtyard";
        values.recording[note] = juce::String::fromUTF8("天井 · take 2");
    }
    check(values.putCue(format, {}, 4700, "Draft", 48000));
    const auto first = values.cues.front().id;
    check(values.putCue(format, first, 4800, "Roof drip", 48000));
    check(values.putCue(format, {}, 12000, "Car pass", 48000));
    check(values.putCue(format, {}, 30000, "Remove me", 48000));
    check(values.removeCue(values.cues.back().id));
    check(values.putLoop(format, {}, 2400, 14400, 48000));
    if (aiff)
        require(values.removeCue(values.loops[0].startCue).failed(), "Protect active instrument endpoints");
    check(d.editFileMetadata(d.getState(), source, values));
    require(d.hasUnsavedChanges() && d.undo(), "Undo metadata");
    require(fromFacts(*source, d.getState()->info.metadata) == original && !d.hasUnsavedChanges(),
            "Undo restores metadata and clean state");
    require(d.redo(), "Redo metadata");
    persist(d, output, true);
    const auto data = aiff ? "SSND" : "data";
    require(readChunk(input, data, aiff) == readChunk(output, data, aiff), "Metadata changed audio bytes");
    require(readChunk(input, "Xtra", aiff) == readChunk(output, "Xtra", aiff), "Lost opaque chunk");
    SingleTrackDocument reopened;
    require(reopened.loadFile(output), "Reopen output");
    check(reopened.openEditableMetadata(source));
    require(fromFacts(*source, reopened.getState()->info.metadata) == values, "Reopened annotations differ");
    if (!aiff)
    {
        const auto xml = readChunk(output, "iXML").toString();
        require(xml.contains("room A") && xml.contains("keep=\"yes\""), "Lost unknown iXML");
        const auto smpl = readChunk(output, "smpl");
        require(smpl.getSize() >= 60 &&
                    juce::ByteOrder::littleEndianInt(static_cast<const char*>(smpl.getData()) + 48) == 14399,
                "WAV inclusive end should be 14399");
    }
    // Save over an existing source, undo past that checkpoint and save again.
    auto changed = values;
    check(changed.putCue(format, first, 4801, "Changed", 48000));
    check(changed.putLoop(format, changed.loops.front().id, 2400, 2401, 48000));
    check(reopened.editFileMetadata(reopened.getState(), source, changed));
    persist(reopened, output, false);
    require(reopened.undo(), "Undo across save");
    persist(reopened, output, false);
    require(readChunk(input, data, aiff) == readChunk(output, data, aiff), "Audio changed on subsequent saves");
    SingleTrackDocument restored;
    require(restored.loadFile(output), "Reopen after undo and save");
    check(restored.openEditableMetadata(source));
    require(fromFacts(*source, restored.getState()->info.metadata) == values,
            "Undo across a committed save changed markers or loops");
    if (!floating && !aiff)
    {
        const auto broadcast = folder.getChildFile("broadcast.bwf");
        persist(restored, broadcast, true);
        SingleTrackDocument bwf;
        require(bwf.loadFile(broadcast) && bwf.canSaveOverSourceFile(), "Open broadcast WAV by its BWF extension");
        check(bwf.openEditableMetadata(source));
        auto edit = fromFacts(*source, bwf.getState()->info.metadata);
        check(edit.putCue(source->format, first, 4802, "BWF cue", 48000));
        check(bwf.editFileMetadata(bwf.getState(), source, edit));
        persist(bwf, broadcast, false);
        require(readChunk(input, "data") == readChunk(broadcast, "data"), "BWF samples changed");
        // A trim shifts existing cues and shortens the loop in the new time base.
        SingleTrackDocument cut;
        require(cut.loadFile(output), "Open the WAV for a trim");
        check(cut.openEditableMetadata(source));
        auto beforeTrim = values;
        beforeTrim.recording[description] = "Before trim";
        check(cut.editFileMetadata(cut.getState(), source, beforeTrim));
        require(cut.deleteSelection({0, 0.05}), "Trim before cues");
        const auto trimmed = folder.getChildFile("trimmed.wav");
        persist(cut, trimmed, true);
        SingleTrackDocument shorter;
        require(shorter.loadFile(trimmed), "Open trimmed audio");
        check(shorter.openEditableMetadata(source));
        const auto timeline = fromFacts(*source, shorter.getState()->info.metadata);
        require(timeline.cues.size() == 2 && timeline.cues[0].frame == 2400 && timeline.cues[1].frame == 9600,
                "Trim did not move cue frames");
        require(timeline.loops.size() == 1 && timeline.loops[0].start == 0 && timeline.loops[0].end == 12000,
                "Trim did not move sampler loop");
    }
    if (floating)
    {
        auto combo = values;
        combo.recording[take] = "3";
        check(restored.editFileMetadata(restored.getState(), source, combo));
        require(restored.applySelectionGain({0, 1}, 0.5f), "Apply audio gain");
        const auto rendered = folder.getChildFile("gain-and-metadata.wav");
        persist(restored, rendered, true);
        const auto bytes = readChunk(rendered, "data");
        require(bytes.getSize() == 48000 * 4, "Float depth changed");
        juce::MemoryInputStream samples(bytes, false);
        require(std::abs(samples.readFloat() - 0.8f) < 1e-5f, "Audio edit lost or clipped");
        require(readChunk(rendered, "iXML").toString().contains("<TAKE>3</TAKE>"),
                "Combined audio edit lost recording fields");
    }
    std::cout << stem << ": named cues 4800 / 12000; loop [2400, 14400); audio and vendor chunks preserved\n";
}
#if JUCE_WINDOWS
void exerciseLinkedFolder(const juce::File& folder)
{
    const auto root = folder.getChildFile("linked-edit-" + juce::Uuid().toString());
    const auto first = root.getChildFile("first"), second = root.getChildFile("second");
    const auto link = root.getChildFile("library");
    require(first.createDirectory().wasOk() && second.createDirectory().wasOk(), "Create two private sample libraries");
    juce::ScopeGuard removeScratch([&]
    {
        if (root.getParentDirectory() == folder && !root.isSymbolicLink() && !link.exists() && !link.isSymbolicLink())
            root.deleteRecursively();
    });
    require(test::createOwnedJunction(link, first, root), "Link the first sample library");
    juce::ScopeGuard removeLink([&] { RemoveDirectoryW(link.getFullPathName().toWideCharPointer()); });
    exercise(link, false, false);

    const auto alias = link.getChildFile("wwise-edited.wav");
    const auto alternative = second.getChildFile(alias.getFileName());
    require(alias.copyFileTo(alternative), "Put a matching sample in the second library");
    SingleTrackDocument doc;
    require(doc.loadFile(alias), "Load WAV through library link");
    std::shared_ptr<const Source> source;
    check(doc.openEditableMetadata(source));
    auto values = fromFacts(*source, doc.getState()->info.metadata);
    check(values.putCue(source->format, {}, 20000, "Pending", 48000));
    check(doc.editFileMetadata(doc.getState(), source, values));
    {
        const auto committed = doc.captureCommittedState(doc.getMediaIdentity().document);
        recovery::CapturedAudioGraph graph;
        require(committed.has_value(), "Capture the edited document");
        const auto captured = recovery::RecoveryAudioGraph::capture(*committed, {}, graph);
        require(captured && graph.work.sourceDecodersOpened == 1, "Protect the linked audio in recovery: " + captured.code);
    }
    auto snapshot = doc.createSaveSnapshot(alias, SingleTrackDocument::SaveIntent::checkpoint);
    juce::MemoryBlock before;
    require(alternative.loadFileAsData(before), "Read the second sample before changing the link");
    require(RemoveDirectoryW(link.getFullPathName().toWideCharPointer()) && test::createOwnedJunction(link, second, root),
            "Point the library link at the second folder before saving");
    auto result = SingleTrackDocument::writeSaveSnapshot(snapshot);
    juce::MemoryBlock after;
    require(!result.succeeded && doc.hasUnsavedChanges() && alternative.loadFileAsData(after) && after == before,
            "A changed library link must not overwrite a different file");
    std::cout << "Linked sample library: metadata round trip and changed-target refusal passed\n";
}
#endif
}

int runMetadataEditTests(const juce::File& folder)
{
    try
    {
        require(folder.createDirectory().wasOk(), "Create fixture directory");
        exercise(folder, false, false);
        exercise(folder, false, true);
        exercise(folder, true, false);
#if JUCE_WINDOWS
        exerciseLinkedFolder(folder);
#endif
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << "Metadata Edit: " << e.what() << '\n';
        return 1;
    }
}
