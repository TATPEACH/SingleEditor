#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include "Audio/SourceFileLease.h"
#include <array>
#include <optional>
#include <vector>

namespace singleeditor::filemeta
{
enum class Format
{
    wave,
    aiff
};
enum RecordingIndex
{
    description,
    originator,
    reference,
    scene,
    take,
    note,
    recordingCount
};
struct Cue
{
    uint32_t id = 0;
    int64_t frame = 0;
    juce::String name;
    bool operator==(const Cue&) const = default;
};
struct Loop
{
    uint32_t id = 0, type = 0, fraction = 0, plays = 0;
    int64_t start = 0, end = 0;        // End is exclusive in the document and selection UI.
    uint32_t startCue = 0, endCue = 0; // AIFF INST endpoints.
    bool operator==(const Loop&) const = default;
};
struct Values
{
    std::array<juce::String, recordingCount> recording;
    std::vector<Cue> cues;
    std::vector<Loop> loops;
    bool operator==(const Values&) const = default;
    juce::Result putCue(Format, std::optional<uint32_t> id, int64_t frame, const juce::String& name, int64_t frames);
    juce::Result removeCue(uint32_t id);
    juce::Result putLoop(Format, std::optional<uint32_t> id, int64_t start, int64_t end, int64_t frames);
};

struct Source
{
    juce::File file;
    media::SourceFileWitness::Ptr witness;
    Format format = Format::wave;
    juce::StringPairArray facts;
    Values original;
};

// Source chunks and iXML are inspected only on an explicit metadata operation.
juce::Result openSource(const juce::File&, media::SourceFileWitness::Ptr, std::shared_ptr<const Source>&);
Values fromFacts(const Source&, const juce::StringPairArray&);
juce::Result validate(const Values&, Format, int64_t frames);
void updateFacts(const Source&, const Values&, juce::StringPairArray&);
bool sameContainer(Format, const juce::File& target);
juce::Result writeContainer(const Source&, const juce::StringPairArray&, const juce::File& output,
                            const juce::File& renderedAudio = {});
}
