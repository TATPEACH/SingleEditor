#include "Metadata/AudioFileMetadata.h"
#include "Core/NativeFilePath.h"
#include <algorithm>
#include <map>
#include <set>
#include <string>

namespace singleeditor::filemeta
{
namespace
{
using Bytes = juce::MemoryBlock;
using Tag = std::string;
struct Chunk
{
    Tag tag;
    int64_t offset;
    uint32_t size;
};
struct Directory
{
    bool big = false;
    int64_t end = 0;
    std::vector<Chunk> chunks;
};
using Result = juce::Result;
Result fail(const juce::String& s) { return Result::fail(s); }
Tag four(juce::InputStream& in)
{
    char v[4];
    return in.read(v, 4) == 4 ? Tag(v, 4) : Tag();
}
uint32_t size32(juce::InputStream& in, bool big)
{
    return static_cast<uint32_t>(big ? in.readIntBigEndian() : in.readInt());
}
Result scan(juce::InputStream& in, Directory& d)
{
    in.setPosition(0);
    const auto sig = four(in);
    d.big = sig == "FORM";
    if (!d.big && sig != "RIFF")
        return fail("Metadata editing supports standard RIFF WAV and AIFF.");
    d.end = 8LL + size32(in, d.big);
    if (four(in) != (d.big ? "AIFF" : "WAVE") || d.end < 12 || d.end > in.getTotalLength())
        return fail("This container cannot be edited as standard WAV or AIFF.");
    while (in.getPosition() < d.end)
    {
        const auto pos = in.getPosition();
        if (d.end - pos < 8)
            return fail("Incomplete audio chunk header.");
        const auto name = four(in);
        const auto n = size32(in, d.big);
        const int64_t next = pos + 8 + n + (n & 1u);
        if (next > d.end || !in.setPosition(next))
            return fail("Audio chunk exceeds the container.");
        d.chunks.push_back({name, pos + 8, n});
    }
    return Result::ok();
}
bool readBlock(juce::InputStream& in, const Chunk& c, Bytes& b)
{
    // Only edited metadata chunks are materialised. Audio and opaque chunks stream through.
    return c.size <= 32u * 1024u * 1024u && in.setPosition(c.offset) &&
           in.readIntoMemoryBlock(b, c.size) == static_cast<size_t>(c.size);
}
Tag group(juce::InputStream& in, const Chunk& c)
{
    if (c.tag == "LIST" && c.size >= 4 && in.setPosition(c.offset) && four(in) == "adtl")
        return "adtl";
    return c.tag;
}
Result openInput(const Source& source, std::unique_ptr<media::SourceFileLease>& guard,
                 std::unique_ptr<juce::InputStream>& input)
{
    if (source.witness)
        if (auto retained = source.witness->retainedInput())
        {
            input = media::SourceFileLease::createRetainedInputStream(retained);
            return input ? Result::ok() : fail("The previous version of this recording is unavailable.");
        }

    auto file = source.file;
#if JUCE_WINDOWS
    const auto opened = media::SourceFileLease::openDocumentFile(file, guard);
    if (opened.failed())
    {
        if (opened.getErrorMessage() == "source_lease_parent")
            return fail("The recording's folder could not be accessed. Check the drive or linked folder, then reopen the file.");
        if (opened.getErrorMessage() == "source_lease_path_changed")
            return fail("The file location changed. Reopen the recording to edit its metadata.");
        return fail("The recording could not be opened for editing. Check file access and close any app locking the file.");
    }
    if (source.witness && !source.witness->sameFileVersion(*guard->witness()))
        return fail("The original recording changed. Reopen it to edit its metadata.");
    file = guard->ioFile();
#else
    juce::ignoreUnused(guard);
#endif
    input = files::nativeFile(file).createInputStream();
    return input ? Result::ok() : fail("The recording could not be read. Check that the file is available.");
}
void store32(void* p, uint32_t value)
{
    juce::MemoryOutputStream out(p, 4);
    out.writeInt(static_cast<int>(value));
}
uint32_t get32(const Bytes& b, size_t i)
{
    return juce::ByteOrder::littleEndianInt(static_cast<const char*>(b.getData()) + i);
}
void fixedText(Bytes& b, size_t pos, size_t size, const juce::String& s)
{
    auto* data = static_cast<char*>(b.getData()) + pos;
    std::memset(data, 0, size);
    std::memcpy(data, s.toRawUTF8(), std::min(size, s.getNumBytesAsUTF8()));
}
bool copyBytes(juce::InputStream& in, int64_t from, int64_t count, juce::OutputStream& out)
{
    return in.setPosition(from) && out.writeFromInputStream(in, count) == count;
}
bool writeChunk(juce::OutputStream& out, const Tag& id, const Bytes& data, bool big)
{
    return out.write(id.data(), 4) &&
           (big ? out.writeIntBigEndian(static_cast<int>(data.getSize()))
                : out.writeInt(static_cast<int>(data.getSize()))) &&
           out.write(data.getData(), data.getSize()) && (!(data.getSize() & 1u) || out.writeByte(0));
}
bool structural(const Tag& tag)
{
    return tag == "fmt " || tag == "fact" || tag == "data" || tag == "COMM" || tag == "SSND" || tag == "FVER" ||
           tag == "PEAK";
}
using Replacements = std::map<Tag, Bytes>;
const std::array<const char*, 3> xmlKeys{"SCENE", "TAKE", "NOTE"};

Result makeEdits(const Source& src, const Values& now, const juce::StringPairArray& facts, juce::InputStream& in,
                 const Directory& dir, Replacements& edits)
{
    std::map<Tag, Chunk> chunks;
    for (const auto& c : dir.chunks)
        chunks.emplace(group(in, c), c);
    auto original = [&](const Tag& name, Bytes& b)
    {
        auto it = chunks.find(name);
        return it == chunks.end() || readBlock(in, it->second, b);
    };
    auto textChanged = [&](size_t first, size_t last)
    {
        return !std::equal(now.recording.begin() + first, now.recording.begin() + last,
                           src.original.recording.begin() + first);
    };
    if (!dir.big)
    {
        const auto timeKey = juce::WavAudioFormat::bwavTimeReference;
        const bool retime = facts.containsKey(timeKey) && facts[timeKey] != src.facts[timeKey];
        if (textChanged(0, 3) || retime)
        {
            auto& b = edits["bext"];
            if (!original("bext", b))
                return fail("Cannot read the BWF extension.");
            b.ensureSize(602, true);
            if (now.recording[0] != src.original.recording[0])
                fixedText(b, 0, 256, now.recording[0]);
            if (now.recording[1] != src.original.recording[1])
                fixedText(b, 256, 32, now.recording[1]);
            if (now.recording[2] != src.original.recording[2])
                fixedText(b, 288, 32, now.recording[2]);
            if (retime)
            {
                juce::MemoryOutputStream t(static_cast<char*>(b.getData()) + 338, 8);
                t.writeInt64(facts[timeKey].getLargeIntValue());
            }
        }
        if (textChanged(3, 6))
        {
            Bytes raw;
            if (!original("iXML", raw))
                return fail("Cannot read iXML.");
            auto xml =
                raw.isEmpty() ? std::make_unique<juce::XmlElement>("BWFXML") : juce::XmlDocument::parse(raw.toString());
            if (!xml || !xml->hasTagName("BWFXML"))
                return fail("Existing iXML is unreadable.");
            if (raw.isEmpty())
                xml->createNewChildElement("IXML_VERSION")->addTextElement("3.01");
            for (size_t i = 0; i < xmlKeys.size(); ++i)
            {
                if (now.recording[i + 3] == src.original.recording[i + 3])
                    continue;
                auto* el = xml->getChildByName(xmlKeys[i]);
                if (!el)
                    el = xml->createNewChildElement(xmlKeys[i]);
                el->deleteAllChildElements();
                el->addTextElement(now.recording[i + 3]);
            }
            const auto str = xml->toString();
            edits["iXML"] = Bytes(str.toRawUTF8(), str.getNumBytesAsUTF8());
        }
    }
    const auto regionLengths = [](const juce::StringPairArray& metadata)
    {
        std::map<uint32_t, uint32_t> lengths;
        for (int i = 0, n = metadata["NumCueRegions"].getIntValue(); i < n; ++i)
        {
            const auto prefix = "CueRegion" + juce::String(i);
            lengths[static_cast<uint32_t>(metadata[prefix + "Identifier"].getLargeIntValue())]
                = static_cast<uint32_t>(metadata[prefix + "SampleLength"].getLargeIntValue());
        }
        return lengths;
    };
    const auto regions = regionLengths(facts);
    if (now.cues != src.original.cues || regions != regionLengths(src.facts))
    {
        if (dir.big)
        {
            auto& data = edits["MARK"];
            if (!now.cues.empty())
            {
                juce::MemoryOutputStream out(data, false);
                out.writeShortBigEndian(static_cast<short>(now.cues.size()));
                for (const auto& c : now.cues)
                {
                    out.writeShortBigEndian(static_cast<short>(c.id));
                    out.writeIntBigEndian(static_cast<int>(c.frame));
                    const auto n = c.name.getNumBytesAsUTF8();
                    out.writeByte(static_cast<char>(n));
                    out.write(c.name.toRawUTF8(), n);
                    if (!(n & 1u))
                        out.writeByte(0);
                }
            }
        }
        else
        {
            auto& data = edits["cue "];
            std::set<uint32_t> ids;
            if (!now.cues.empty())
            {
                juce::MemoryOutputStream out(data, false);
                out.writeInt(static_cast<int>(now.cues.size()));
                for (size_t i = 0; i < now.cues.size(); ++i)
                {
                    const auto& c = now.cues[i];
                    ids.insert(c.id);
                    const auto prefix = "Cue" + juce::String(static_cast<int>(i));
                    out.writeInt(static_cast<int>(c.id));
                    out.writeInt(
                        static_cast<int>(facts.getValue(prefix + "Order", juce::String(c.frame)).getLargeIntValue()));
                    out.write("data", 4);
                    out.writeInt(0);
                    out.writeInt(0);
                    out.writeInt(static_cast<int>(c.frame));
                }
            }
            Bytes body;
            juce::MemoryOutputStream adtl(body, false);
            adtl.write("adtl", 4);
            std::map<uint32_t, const Cue*> current;
            for (const auto& cue : now.cues)
                current[cue.id] = &cue;
            std::set<uint32_t> labelled;
            auto label = [&](const Cue& c)
            {
                if (c.name.isEmpty())
                    return;
                Bytes b;
                {
                    juce::MemoryOutputStream o(b, false);
                    o.writeInt(static_cast<int>(c.id));
                    o.write(c.name.toRawUTF8(), c.name.getNumBytesAsUTF8() + 1);
                }
                writeChunk(adtl, "labl", b, false);
            };
            for (const auto& ch : dir.chunks)
                if (group(in, ch) == "adtl")
                {
                    const auto end = ch.offset + ch.size;
                    auto pos = ch.offset + 4;
                    while (pos < end)
                    {
                        if (end - pos < 8 || !in.setPosition(pos))
                            return fail("Incomplete WAV annotation header.");
                        const auto id = four(in);
                        const auto n = size32(in, false);
                        const auto next = pos + 8 + n + (n & 1u);
                        if (next > end)
                            return fail("Invalid WAV annotation length.");
                        const auto linked = id == "labl" || id == "note" || id == "ltxt";
                        if (linked && n < 4)
                            return fail("Invalid WAV annotation reference.");
                        const auto cueId = linked ? size32(in, false) : 0u;
                        if (id == "labl" && current.count(cueId))
                        {
                            labelled.insert(cueId);
                            const auto& c = *current.at(cueId);
                            auto orig = std::find_if(src.original.cues.begin(), src.original.cues.end(),
                                                     [cueId](const Cue& x) { return x.id == cueId; });
                            if (orig != src.original.cues.end() && orig->name == c.name)
                            {
                                if (!copyBytes(in, pos, next - pos, adtl))
                                    return fail("Cannot copy WAV label.");
                            }
                            else
                                label(c);
                        }
                        else if (id == "ltxt" && ids.count(cueId) && regions.count(cueId))
                        {
                            if (n < 8 || !copyBytes(in, pos, 12, adtl) || !adtl.writeInt(static_cast<int>(regions.at(cueId)))
                                || !copyBytes(in, pos + 16, next - pos - 16, adtl))
                                return fail("Cannot update the WAV region length.");
                        }
                        else if (!linked || ids.count(cueId))
                            if (!copyBytes(in, pos, next - pos, adtl))
                                return fail("Cannot copy WAV annotation.");
                        pos = next;
                    }
                }
            for (const auto& c : now.cues)
                if (!labelled.count(c.id))
                    label(c);
            adtl.flush();
            edits["adtl"] = body.getSize() > 4 ? body : Bytes();
        }
    }
    if (now.loops != src.original.loops)
    {
        if (dir.big)
        {
            auto& b = edits["INST"];
            if (!original("INST", b))
                return fail("Cannot read AIFF instrument.");
            if (b.isEmpty())
            {
                b.setSize(20, true);
                auto* v = static_cast<uint8_t*>(b.getData());
                v[0] = 60;
                v[3] = 127;
                v[4] = 1;
                v[5] = 127;
            }
            if (b.getSize() < 20)
                return fail("Invalid AIFF instrument.");
            std::memset(static_cast<char*>(b.getData()) + 8, 0, 12);
            for (const auto& l : now.loops)
            {
                juce::MemoryOutputStream o(static_cast<char*>(b.getData()) + 8 + 6 * l.id, 6);
                o.writeShortBigEndian(static_cast<short>(l.type));
                o.writeShortBigEndian(static_cast<short>(l.startCue));
                o.writeShortBigEndian(static_cast<short>(l.endCue));
            }
        }
        else
        {
            Bytes old;
            if (!original("smpl", old))
                return fail("Cannot read WAV sampler data.");
            auto& data = edits["smpl"];
            Bytes header(36, true);
            size_t tail = 0;
            if (!old.isEmpty())
            {
                if (old.getSize() < 36)
                    return fail("Invalid WAV sampler header.");
                std::memcpy(header.getData(), old.getData(), 36);
                const uint64_t end = 36ull + 24ull * get32(old, 28);
                if (end > old.getSize())
                    return fail("Invalid WAV sampler loops.");
                tail = static_cast<size_t>(end);
            }
            else
            {
                store32(static_cast<char*>(header.getData()) + 12, 60);
                if (src.witness && src.witness->sampleRate > 0)
                    store32(static_cast<char*>(header.getData()) + 8,
                            static_cast<uint32_t>(std::llround(1.0e9 / src.witness->sampleRate)));
            }
            store32(static_cast<char*>(header.getData()) + 28, static_cast<uint32_t>(now.loops.size()));
            juce::MemoryOutputStream out(data, false);
            out.write(header.getData(), 36);
            for (const auto& l : now.loops)
                for (auto value : {l.id, l.type, static_cast<uint32_t>(l.start), static_cast<uint32_t>(l.end - 1),
                                   l.fraction, l.plays})
                    out.writeInt(static_cast<int>(value));
            if (tail < old.getSize())
                out.write(static_cast<const char*>(old.getData()) + tail, old.getSize() - tail);
        }
    }
    return Result::ok();
}
}

Result openSource(const juce::File& file, media::SourceFileWitness::Ptr witness, std::shared_ptr<const Source>& result)
{
    if (!file.hasFileExtension("wav;wave;bwf;aif;aiff"))
        return fail("Edit WAV/BWF or AIFF metadata. Other formats can be viewed in File Information.");
    auto source = std::make_shared<Source>();
    source->file = file;
    source->witness = std::move(witness);
    std::unique_ptr<media::SourceFileLease> guard;
    std::unique_ptr<juce::InputStream> in;
    if (auto opened = openInput(*source, guard, in); opened.failed()) return opened;
    if (!source->witness && guard) source->witness = guard->witness();
    Directory dir;
    if (auto r = scan(*in, dir); r.failed())
        return r;
    source->format = dir.big ? Format::aiff : Format::wave;
    std::set<Tag> seen;
    for (const auto& c : dir.chunks)
    {
        const auto id = group(*in, c);
        if (id == "cue " || id == "smpl" || id == "MARK" || id == "INST" || id == "iXML" || id == "bext" ||
            id == "data" || id == "SSND")
            if (!seen.insert(id).second)
                return fail("Multiple " + juce::String(id) + " chunks cannot be edited unambiguously.");
        if (id == "iXML")
        {
            Bytes raw;
            if (!readBlock(*in, c, raw))
                return fail("Cannot read the iXML chunk.");
            auto xml = juce::XmlDocument::parse(raw.toString());
            if (!xml || !xml->hasTagName("BWFXML"))
                return fail("This file has unreadable iXML.");
            for (size_t i = 0; i < xmlKeys.size(); ++i)
                if (auto* el = xml->getChildByName(xmlKeys[i]))
                {
                    if (el->getNextElementWithTagName(xmlKeys[i]))
                        return fail("Multiple iXML fields with the same name are ambiguous.");
                    source->original.recording[i + 3] = el->getAllSubText();
                }
        }
    }
    in->setPosition(0);
    std::unique_ptr<juce::AudioFormatReader> reader(dir.big ? juce::AiffAudioFormat().createReaderFor(in.release(), true)
                                                            : juce::WavAudioFormat().createReaderFor(in.release(), true));
    if (!reader)
        return fail("Cannot read the recording's metadata.");
    source->facts = reader->metadataValues;
    for (int i = 0; i < source->facts["NumCuePoints"].getIntValue(); ++i)
    {
        const auto p = "Cue" + juce::String(i);
        if (source->facts[p + "BlockStart"].getLargeIntValue() || source->facts[p + "ChunkStart"].getLargeIntValue() ||
            (!dir.big && source->facts.containsKey(p + "ChunkID") &&
             static_cast<uint32_t>(source->facts[p + "ChunkID"].getLargeIntValue()) != 0x61746164u))
            return fail("This cue references a non-linear audio block and is read-only.");
    }
    source->original = fromFacts(*source, source->facts);
    if (auto r = validate(source->original, source->format, reader->lengthInSamples); r.failed())
        return r;
    result = std::move(source);
    return Result::ok();
}

Result writeContainer(const Source& src, const juce::StringPairArray& facts, const juce::File& output,
                      const juce::File& rendered)
{
    std::unique_ptr<media::SourceFileLease> guard;
    std::unique_ptr<juce::InputStream> original;
    if (auto opened = openInput(src, guard, original); opened.failed()) return opened;
    Directory dir;
    if (auto r = scan(*original, dir); r.failed())
        return r;
    Replacements edits;
    if (auto r = makeEdits(src, fromFacts(src, facts), facts, *original, dir, edits); r.failed())
        return r;
    auto out = files::nativeFile(output).createOutputStream();
    if (!out || !out->setPosition(0) || out->truncate().failed())
        return fail("Cannot create metadata output.");
    if (!copyBytes(*original, 0, 12, *out))
        return fail("Cannot copy the container header.");
    std::set<Tag> handled, existing;
    for (const auto& c : dir.chunks)
        existing.insert(group(*original, c));
    const auto emit = [&](const Tag& id)
    {
        if (!handled.insert(id).second || edits.at(id).isEmpty())
            return true;
        return writeChunk(*out, id == "adtl" ? "LIST" : id, edits.at(id), dir.big);
    };
    const auto additions = [&]()
    {
        for (const auto& [id, b] : edits)
            if (!existing.count(id) && !emit(id))
                return false;
        return true;
    };
    const auto raw = [&](juce::InputStream& input, const Chunk& c)
    { return copyBytes(input, c.offset - 8, 8LL + c.size + (c.size & 1u), *out); };
    std::unique_ptr<juce::InputStream> audio;
    Directory audioDir;
    if (rendered != juce::File())
    {
        audio = files::nativeFile(rendered).createInputStream();
        if (!audio)
            return fail("Cannot read rendered audio.");
        if (auto r = scan(*audio, audioDir); r.failed() || dir.big != audioDir.big)
            return fail("Rendered container format changed.");
        for (const auto& c : audioDir.chunks)
            if (structural(c.tag) && c.tag != "data" && c.tag != "SSND" && !raw(*audio, c))
                return fail("Cannot copy rendered format.");
    }
    for (const auto& c : dir.chunks)
    {
        if (audio && structural(c.tag))
            continue;
        if ((c.tag == "data" || c.tag == "SSND") && !additions())
            return fail("Cannot insert metadata.");
        const auto id = group(*original, c);
        const bool ok = edits.count(id) ? emit(id) : raw(*original, c);
        if (!ok)
            return fail("Cannot copy a container chunk.");
    }
    if (!additions())
        return fail("Cannot write additional metadata.");
    if (audio)
        for (const auto& c : audioDir.chunks)
            if ((c.tag == "data" || c.tag == "SSND") && !raw(*audio, c))
                return fail("Cannot copy rendered samples.");
    const auto end = out->getPosition();
    if (end - 8 > UINT32_MAX)
        return fail("Edited container exceeds the 32-bit size limit.");
    if (!copyBytes(*original, dir.end, original->getTotalLength() - dir.end, *out) || !out->setPosition(4))
        return fail("Cannot finish metadata output.");
    const auto size = static_cast<int>(end - 8);
    if (!(dir.big ? out->writeIntBigEndian(size) : out->writeInt(size)))
        return fail("Cannot update container size.");
    out->flush();
    return out->getStatus();
}
}
