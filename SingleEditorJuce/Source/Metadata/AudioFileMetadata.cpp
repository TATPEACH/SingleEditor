#include "Metadata/AudioFileMetadata.h"
#include <algorithm>
#include <map>
#include <set>
#include <limits>

namespace singleeditor::filemeta
{
namespace
{
using Facts = juce::StringPairArray;
const std::array<juce::String, recordingCount>& keys()
{
    static const std::array<juce::String, recordingCount> result{juce::WavAudioFormat::bwavDescription,
                                                                 juce::WavAudioFormat::bwavOriginator,
                                                                 juce::WavAudioFormat::bwavOriginatorRef,
                                                                 "iXML:SCENE",
                                                                 "iXML:TAKE",
                                                                 "iXML:NOTE"};
    return result;
}
juce::String key(const char* group, int index) { return juce::String(group) + juce::String(index); }
uint32_t number(const Facts& f, const juce::String& k) { return static_cast<uint32_t>(f[k].getLargeIntValue()); }
template <class T> auto byId(T& items, uint32_t id)
{
    return std::find_if(items.begin(), items.end(), [id](const auto& e) { return e.id == id; });
}
template <class T> uint32_t nextId(const T& items)
{
    std::set<uint32_t> used;
    for (const auto& item : items)
        used.insert(item.id);
    uint32_t id = 1;
    while (used.count(id))
        ++id;
    return id;
}
void clearIndexed(Facts& f, const juce::String& prefix)
{
    for (int i = f.size(); --i >= 0;)
    {
        const auto& k = f.getAllKeys()[i];
        if (k.length() > prefix.length() && k.startsWith(prefix) && juce::CharacterFunctions::isDigit(k[prefix.length()]))
            f.remove(i);
    }
}
}

Values fromFacts(const Source& source, const Facts& f)
{
    Values out;
    for (size_t i = 0; i < out.recording.size(); ++i)
        out.recording[i] = f.getValue(keys()[i], source.original.recording[i]);
    std::map<uint32_t, juce::String> labels;
    for (int i = 0, n = f["NumCueLabels"].getIntValue(); i < n; ++i)
    {
        const auto p = key("CueLabel", i);
        labels[number(f, p + "Identifier")] = f[p + "Text"];
    }
    for (int i = 0, n = f["NumCuePoints"].getIntValue(); i < n; ++i)
    {
        const auto p = key("Cue", i);
        const auto id = number(f, p + "Identifier");
        out.cues.push_back({id, number(f, p + "Offset"), labels[id]});
    }
    const bool aiff = source.format == Format::aiff;
    for (int i = 0, n = aiff ? 2 : f["NumSampleLoops"].getIntValue(); i < n; ++i)
    {
        const auto p = key("Loop", i);
        Loop l;
        l.type = number(f, p + "Type");
        if (aiff)
        {
            if (!l.type)
                continue;
            l.id = static_cast<uint32_t>(i);
            l.startCue = number(f, p + "StartIdentifier");
            l.endCue = number(f, p + "EndIdentifier");
            const auto a = byId(out.cues, l.startCue), b = byId(out.cues, l.endCue);
            l.start = a == out.cues.end() ? -1 : a->frame;
            l.end = b == out.cues.end() ? -1 : b->frame + 1;
        }
        else
        {
            l.id = number(f, p + "Identifier");
            l.start = number(f, p + "Start");
            l.end = static_cast<int64_t>(number(f, p + "End")) + 1;
            l.fraction = number(f, p + "Fraction");
            l.plays = number(f, p + "PlayCount");
        }
        out.loops.push_back(l);
    }
    return out;
}

juce::Result validate(const Values& v, Format format, int64_t frames)
{
    const auto fail = [](const char* s) { return juce::Result::fail(s); };
    if (format == Format::wave)
        for (size_t i = 0; i < 3; ++i)
        {
            const auto& s = v.recording[i];
            if (s.length() > (i == 0 ? 256 : 32))
                return fail("BWF text exceeds the field's byte limit.");
            for (auto p = s.getCharPointer(); !p.isEmpty(); ++p)
                if (*p > 127)
                    return fail("BWF uses ASCII. Use the iXML Note for Unicode text.");
        }
    std::set<uint32_t> ids;
    for (const auto& c : v.cues)
    {
        if (c.frame < 0 || c.frame >= frames || c.frame > UINT32_MAX)
            return fail("Cue must point to a sample inside the recording.");
        if (!ids.insert(c.id).second)
            return fail("Duplicate cue identifiers cannot be edited safely.");
        if (format == Format::aiff && (!c.id || c.id > 65535 || c.name.getNumBytesAsUTF8() > 255))
            return fail("AIFF marker ID or name exceeds its file-format limit.");
    }
    if (format == Format::aiff && v.cues.size() > 65535)
        return fail("AIFF marker count exceeds its file-format limit.");
    ids.clear();
    for (const auto& l : v.loops)
    {
        if (l.start < 0 || l.end <= l.start || l.end > frames || l.end - 1 > UINT32_MAX)
            return fail("Loop end must follow its start and lie within the recording.");
        if (!ids.insert(l.id).second)
            return fail("Duplicate loop identifiers cannot be edited safely.");
        if (format == Format::aiff)
        {
            const auto a = byId(v.cues, l.startCue), b = byId(v.cues, l.endCue);
            if (l.id > 1 || a == v.cues.end() || b == v.cues.end() || a->frame != l.start || b->frame + 1 != l.end)
                return fail("AIFF sustain and release loops need valid endpoint markers.");
        }
    }
    return juce::Result::ok();
}

juce::Result Values::putCue(Format format, std::optional<uint32_t> id, int64_t frame, const juce::String& name,
                            int64_t frames)
{
    auto next = *this;
    const auto newId = id.value_or(nextId(cues));
    if (!id)
        next.cues.push_back({newId, frame, name});
    else if (auto i = byId(next.cues, *id); i != next.cues.end())
    {
        i->frame = frame;
        i->name = name;
    }
    else
        return juce::Result::fail("The selected cue is no longer present.");
    if (format == Format::aiff)
        for (auto& l : next.loops)
        {
            if (l.startCue == newId)
                l.start = frame;
            if (l.endCue == newId)
                l.end = frame + 1;
        }
    auto result = validate(next, format, frames);
    if (result.wasOk())
        *this = std::move(next);
    return result;
}
juce::Result Values::removeCue(uint32_t id)
{
    if (std::any_of(loops.begin(), loops.end(), [id](const Loop& l) { return l.startCue == id || l.endCue == id; }) &&
        id != 0)
        return juce::Result::fail("This marker is a loop endpoint. Move or remove the loop first.");
    auto i = byId(cues, id);
    if (i == cues.end())
        return juce::Result::fail("The selected cue is no longer present.");
    cues.erase(i);
    return juce::Result::ok();
}
juce::Result Values::putLoop(Format format, std::optional<uint32_t> id, int64_t start, int64_t end, int64_t frames)
{
    auto next = *this;
    uint32_t newId = id.value_or(nextId(loops));
    if (format == Format::aiff && !id)
    {
        newId = byId(loops, 0) == loops.end() ? 0 : 1;
        if (byId(loops, newId) != loops.end())
            return juce::Result::fail("AIFF already has both a sustain and a release loop.");
    }
    auto i = byId(next.loops, newId);
    if (id && i == next.loops.end())
        return juce::Result::fail("The selected loop is no longer present.");
    if (i == next.loops.end())
    {
        next.loops.push_back({});
        i = std::prev(next.loops.end());
        i->id = newId;
        i->type = format == Format::aiff ? 1 : 0;
    }
    if (format == Format::aiff)
    {
        const auto endpoint = [&](uint32_t old, int64_t frame, const juce::String& label)
        {
            auto oldCue = byId(next.cues, old);
            if (oldCue != next.cues.end() && oldCue->frame == frame)
                return old;
            for (const auto& c : next.cues)
                if (c.frame == frame)
                    return c.id;
            const auto fresh = nextId(next.cues);
            next.cues.push_back({fresh, frame, label});
            return fresh;
        };
        const juce::String label = newId == 0 ? "Sustain" : "Release";
        i->startCue = endpoint(i->startCue, start, label + " start");
        i->endCue = endpoint(i->endCue, end - 1, label + " end");
    }
    i->start = start;
    i->end = end;
    auto result = validate(next, format, frames);
    if (result.wasOk())
        *this = std::move(next);
    return result;
}

void updateFacts(const Source& source, const Values& v, Facts& f)
{
    const auto prev = fromFacts(source, f);
    for (size_t i = 0; i < v.recording.size(); ++i)
        if (v.recording[i] != prev.recording[i])
            f.set(keys()[i], v.recording[i]);
    if (v.cues != prev.cues)
    {
        const auto before = f;
        clearIndexed(f, "Cue");
        clearIndexed(f, "CueLabel");
        std::map<uint32_t, int> old;
        for (int i = 0; i < static_cast<int>(prev.cues.size()); ++i)
            old[prev.cues[static_cast<size_t>(i)].id] = i;
        int index = 0, labels = 0;
        for (const auto& c : v.cues)
        {
            const auto p = key("Cue", index++);
            const auto found = old.find(c.id);
            if (found != old.end())
                for (const auto* suffix : {"Order", "ChunkID", "ChunkStart", "BlockStart"})
                {
                    auto k = key("Cue", found->second) + suffix;
                    if (before.containsKey(k))
                        f.set(p + suffix, before[k]);
                }
            f.set(p + "Identifier", juce::String(c.id));
            f.set(p + "Offset", juce::String(c.frame));
            if (source.format == Format::wave &&
                (found == old.end() || prev.cues[static_cast<size_t>(found->second)].frame != c.frame))
                f.set(p + "Order", juce::String(c.frame));
            if (c.name.isNotEmpty() || source.format == Format::aiff)
            {
                auto l = key("CueLabel", labels++);
                f.set(l + "Identifier", juce::String(c.id));
                f.set(l + "Text", c.name);
            }
        }
        f.set("NumCuePoints", juce::String(index));
        f.set("NumCueLabels", juce::String(labels));
    }
    if (v.loops != prev.loops)
    {
        clearIndexed(f, "Loop");
        if (source.format == Format::wave)
            f.set("NumSampleLoops", juce::String(static_cast<int>(v.loops.size())));
        else if (!f.containsKey("MidiUnityNote"))
            f.set("MidiUnityNote", "60");
        int index = 0;
        for (const auto& l : v.loops)
        {
            auto p = key("Loop", source.format == Format::aiff ? static_cast<int>(l.id) : index++);
            f.set(p + "Type", juce::String(l.type));
            if (source.format == Format::aiff)
            {
                f.set(p + "StartIdentifier", juce::String(l.startCue));
                f.set(p + "EndIdentifier", juce::String(l.endCue));
            }
            else
            {
                f.set(p + "Identifier", juce::String(l.id));
                f.set(p + "Start", juce::String(l.start));
                f.set(p + "End", juce::String(l.end - 1));
                f.set(p + "Fraction", juce::String(l.fraction));
                f.set(p + "PlayCount", juce::String(l.plays));
            }
        }
    }
}
bool sameContainer(Format format, const juce::File& f)
{
    return format == Format::wave ? f.hasFileExtension("wav;wave;bwf") : f.hasFileExtension("aiff;aif");
}
}
