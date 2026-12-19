#include "MidiFile.h"

#include <algorithm>
#include <cstring>
#include <map>

namespace divisi::midi
{
namespace
{
struct Reader
{
    const juce::uint8* data = nullptr;
    size_t size = 0;
    size_t pos = 0;
    bool error = false;

    bool atEnd() const { return pos >= size; }

    int byte()
    {
        if (pos >= size) { error = true; return 0; }
        return (int) data[pos++];
    }

    juce::uint32 u16()
    {
        const int a = byte(), b = byte();
        return ((juce::uint32) a << 8) | (juce::uint32) b;
    }

    juce::uint32 u32()
    {
        const juce::uint32 hi = u16();
        const juce::uint32 lo = u16();
        return (hi << 16) | lo;
    }

    juce::uint32 vlq()
    {
        juce::uint32 value = 0;
        for (int i = 0; i < 4; ++i)
        {
            const int c = byte();
            value = (value << 7) | (juce::uint32) (c & 0x7f);
            if ((c & 0x80) == 0)
                break;
        }
        return value;
    }

    juce::String text (int length)
    {
        juce::String s;
        for (int i = 0; i < length && ! error; ++i)
            s += juce::String::charToString ((juce::juce_wchar) (juce::uint8) byte());
        return s;
    }
};

bool readTrack (Reader& r, const size_t trackEnd, TrackData& track, double& tempoOut)
{
    int tick = 0;
    int runningStatus = 0;

    struct OpenNote { int tick = 0; int velocity = 90; int channel = 1; };
    std::map<int, std::vector<OpenNote>> open;

    while (! r.error && r.pos < trackEnd)
    {
        tick += (int) r.vlq();
        if (r.error)
            break;

        int status = (int) (juce::uint8) r.data[r.pos];

        if (status < 0x80)
        {
            if (runningStatus == 0) { r.error = true; break; }
            status = runningStatus;
        }
        else
        {
            ++r.pos;
            if (status < 0xf0)
                runningStatus = status;
        }

        const int type = status & 0xf0;
        const int channel = (status & 0x0f) + 1;

        if (status == 0xff)
        {
            const int metaType = r.byte();
            const int length = (int) r.vlq();
            const size_t start = r.pos;

            if (metaType == 0x51 && length >= 3)
            {
                const juce::uint32 micros = ((juce::uint32) r.byte() << 16)
                                          | ((juce::uint32) r.byte() << 8)
                                          |  (juce::uint32) r.byte();
                if (micros > 0)
                {
                    // the first tempo event wins for the whole file
                    const double bpm = 60000000.0 / (double) micros;
                    if (bpm > 0.0)
                        tempoOut = bpm;
                }
            }
            else if (metaType == 0x03)
            {
                track.name = r.text (length);
            }
            else if (metaType == 0x04)
            {
                track.instrument = r.text (length);
            }

            r.pos = start;
            for (int i = 0; i < length && ! r.error; ++i)
                r.byte();
        }
        else if (status == 0xf0 || status == 0xf7)
        {
            const int length = (int) r.vlq();
            for (int i = 0; i < length && ! r.error; ++i)
                r.byte();
        }
        else if (type == 0x90)
        {
            const int pitch = r.byte();
            const int velocity = r.byte();

            if (velocity == 0)
            {
                auto& list = open[(channel << 8) | pitch];
                if (! list.empty())
                {
                    const auto first = list.front();
                    list.erase (list.begin());
                    track.notes.push_back ({ first.tick, juce::jmax (1, tick - first.tick), pitch, first.velocity, channel });
                }
            }
            else
            {
                open[(channel << 8) | pitch].push_back ({ tick, velocity, channel });
            }
        }
        else if (type == 0x80)
        {
            const int pitch = r.byte();
            r.byte();
            auto& list = open[(channel << 8) | pitch];
            if (! list.empty())
            {
                const auto first = list.front();
                list.erase (list.begin());
                track.notes.push_back ({ first.tick, juce::jmax (1, tick - first.tick), pitch, first.velocity, channel });
            }
        }
        else if (type == 0xb0)
        {
            const int controller = r.byte();
            const int value = r.byte();
            track.controllers.push_back ({ tick, controller, value, channel });
        }
        else if (type == 0xc0 || type == 0xd0)
        {
            r.byte();
        }
        else if (type == 0xa0 || type == 0xe0)
        {
            r.byte();
            r.byte();
        }
        else
        {
            r.error = true;
        }
    }

    const int endTick = tick;
    for (auto& entry : open)
        for (auto& n : entry.second)
        {
            const int pitch = entry.first & 0xff;
            track.notes.push_back ({ n.tick, juce::jmax (1, endTick - n.tick), pitch, n.velocity, n.channel });
        }

    std::sort (track.notes.begin(), track.notes.end(),
               [] (const Note& a, const Note& b) { return a.start < b.start; });
    std::sort (track.controllers.begin(), track.controllers.end(),
               [] (const Controller& a, const Controller& b) { return a.ticks < b.ticks; });

    return ! r.error;
}

struct Writer
{
    juce::MemoryBlock block;

    void u8 (int v) { const juce::uint8 b = (juce::uint8) (v & 0xff); block.append (&b, 1); }
    void u16 (int v) { u8 (v >> 8); u8 (v); }
    void u32 (juce::uint32 v) { u16 ((int) (v >> 16)); u16 ((int) (v & 0xffff)); }
    void raw (const char* text) { block.append (text, std::strlen (text)); }

    void vlq (juce::uint32 value)
    {
        juce::uint8 buffer[4];
        int count = 0;
        buffer[count++] = (juce::uint8) (value & 0x7f);
        while ((value >>= 7) != 0)
            buffer[count++] = (juce::uint8) ((value & 0x7f) | 0x80);

        while (count > 0)
            u8 (buffer[--count]);
    }
};

struct Event
{
    int tick = 0;
    int priority = 0;
    std::vector<juce::uint8> bytes;
};

bool writeTrack (const TrackData& track, const File& file, juce::MemoryBlock& out, juce::String& error)
{
    std::vector<Event> events;

    auto push = [&events] (int tick, int priority, std::vector<juce::uint8> bytes)
    {
        events.push_back ({ tick, priority, std::move (bytes) });
    };

    for (const auto& n : track.notes)
    {
        const int channel = juce::jlimit (1, 16, n.channel) - 1;
        push (juce::jmax (0, n.start), 1, { (juce::uint8) (0x90 | channel),
                                            (juce::uint8) juce::jlimit (0, 127, n.pitch),
                                            (juce::uint8) juce::jlimit (1, 127, n.velocity) });
        push (juce::jmax (0, n.start) + juce::jmax (1, n.length), 0, { (juce::uint8) (0x80 | channel),
                                                                      (juce::uint8) juce::jlimit (0, 127, n.pitch),
                                                                      (juce::uint8) 64 });
    }

    for (const auto& c : track.controllers)
    {
        if (c.controller < 0 || c.controller > 127)
            continue;

        const int channel = juce::jlimit (1, 16, c.channel) - 1;
        push (juce::jmax (0, c.ticks), 2, { (juce::uint8) (0xb0 | channel),
                                            (juce::uint8) c.controller,
                                            (juce::uint8) juce::jlimit (0, 127, c.value) });
    }

    std::stable_sort (events.begin(), events.end(),
                      [] (const Event& a, const Event& b)
                      {
                          if (a.tick != b.tick) return a.tick < b.tick;
                          return a.priority < b.priority;
                      });

    Writer w;
    w.raw ("MTrk");

    juce::MemoryBlock body;
    int lastTick = 0;

    auto writeEvent = [&body, &lastTick] (int tick, const std::vector<juce::uint8>& bytes)
    {
        Writer delta;
        delta.vlq ((juce::uint32) juce::jmax (0, tick - lastTick));
        lastTick = tick;
        body.append (delta.block.getData(), delta.block.getSize());
        body.append (bytes.data(), bytes.size());
    };

    if (track.name.isNotEmpty())
    {
        const auto utf8 = track.name.toUTF8();
        std::vector<juce::uint8> meta { (juce::uint8) 0xff, (juce::uint8) 0x03 };
        Writer length;
        length.vlq ((juce::uint32) (int) std::strlen (utf8.getAddress()));
        meta.insert (meta.end(), (const juce::uint8*) length.block.getData(), (const juce::uint8*) length.block.getData() + length.block.getSize());
        const auto* p = (const juce::uint8*) utf8.getAddress();
        meta.insert (meta.end(), p, p + std::strlen (utf8.getAddress()));
        writeEvent (0, meta);
    }

    if (track.instrument.isNotEmpty())
    {
        const auto utf8 = track.instrument.toUTF8();
        std::vector<juce::uint8> meta { (juce::uint8) 0xff, (juce::uint8) 0x04 };
        Writer length;
        length.vlq ((juce::uint32) (int) std::strlen (utf8.getAddress()));
        meta.insert (meta.end(), (const juce::uint8*) length.block.getData(), (const juce::uint8*) length.block.getData() + length.block.getSize());
        const auto* p = (const juce::uint8*) utf8.getAddress();
        meta.insert (meta.end(), p, p + std::strlen (utf8.getAddress()));
        writeEvent (0, meta);
    }

    for (const auto& e : events)
        writeEvent (e.tick, e.bytes);

    writeEvent (lastTick, { (juce::uint8) 0xff, (juce::uint8) 0x2f, (juce::uint8) 0x00 });

    w.u32 ((juce::uint32) body.getSize());
    w.block.append (body.getData(), body.getSize());
    out = w.block;

    juce::ignoreUnused (file, error);
    return true;
}
} // namespace

bool readFile (const juce::File& source, File& result, juce::String& error)
{
    error.clear();
    result = File();

    if (! source.existsAsFile())
    {
        error = "fichier introuvable";
        return false;
    }

    juce::MemoryBlock data;
    if (! source.loadFileAsData (data))
    {
        error = "lecture impossible";
        return false;
    }

    Reader r { (const juce::uint8*) data.getData(), data.getSize(), 0, false };

    if (data.getSize() < 14 || std::memcmp (data.getData(), "MThd", 4) != 0)
    {
        error = "ce n'est pas un fichier MIDI";
        return false;
    }

    r.pos = 4;
    const auto headerLength = r.u32();
    r.u32(); // format
    const auto trackCount = (int) r.u16();
    const auto division = (int) r.u16();

    result.ticksPerQuarter = (division & 0x8000) ? 480 : juce::jmax (1, division);
    r.pos = 8 + (size_t) headerLength;

    for (int i = 0; i < trackCount && ! r.error && r.pos + 8 <= data.getSize(); ++i)
    {
        if (std::memcmp ((const juce::uint8*) data.getData() + r.pos, "MTrk", 4) != 0)
            break;

        r.pos += 4;
        const auto length = (size_t) r.u32();
        const size_t trackEnd = juce::jmin (data.getSize(), r.pos + length);

        TrackData track;
        if (! readTrack (r, trackEnd, track, result.tempo))
        {
            error = "evenement MIDI illisible dans la piste " + juce::String (i + 1);
            return false;
        }

        r.pos = trackEnd;

        if (! track.notes.empty() || track.name.isNotEmpty() || ! track.controllers.empty())
            result.tracks.push_back (std::move (track));
    }

    if (result.tracks.empty())
    {
        error = "aucune note dans ce fichier";
        return false;
    }

    return true;
}

bool writeFile (const juce::File& destination, const File& source, juce::String& error)
{
    error.clear();

    if (source.tracks.empty())
    {
        error = "aucune piste a exporter";
        return false;
    }

    Writer header;
    header.raw ("MThd");
    header.u32 (6);
    header.u16 (1);
    header.u16 (1 + (int) source.tracks.size());
    header.u16 (juce::jlimit (1, 32767, source.ticksPerQuarter));

    juce::MemoryBlock output = header.block;

    // conductor track: tempo and a 4/4 signature, so other software opens it cleanly
    {
        Writer w;
        w.raw ("MTrk");

        juce::MemoryBlock body;
        const auto micros = (juce::uint32) juce::jmax (1, (int) juce::roundToInt (60000000.0 / juce::jmax (1.0, source.tempo)));

        const juce::uint8 tempoEvent[] = { 0x00, 0xff, 0x51, 0x03,
                                           (juce::uint8) (micros >> 16),
                                           (juce::uint8) ((micros >> 8) & 0xff),
                                           (juce::uint8) (micros & 0xff) };
        body.append (tempoEvent, sizeof (tempoEvent));

        const juce::uint8 signature[] = { 0x00, 0xff, 0x58, 0x04, 0x04, 0x02, 0x18, 0x08 };
        body.append (signature, sizeof (signature));

        const juce::uint8 end[] = { 0x00, 0xff, 0x2f, 0x00 };
        body.append (end, sizeof (end));

        w.u32 ((juce::uint32) body.getSize());
        w.block.append (body.getData(), body.getSize());
        output.append (w.block.getData(), w.block.getSize());
    }

    for (const auto& track : source.tracks)
    {
        juce::MemoryBlock chunk;
        if (! writeTrack (track, source, chunk, error))
            return false;

        output.append (chunk.getData(), chunk.getSize());
    }

    if (! destination.replaceWithData (output.getData(), output.getSize()))
    {
        error = "ecriture impossible dans " + destination.getFullPathName();
        return false;
    }

    return true;
}

juce::var toVar (const File& file)
{
    auto root = std::make_unique<juce::DynamicObject>();
    root->setProperty ("ticksPerQuarter", file.ticksPerQuarter);
    root->setProperty ("tempo", file.tempo);

    juce::Array<juce::var> tracks;

    for (const auto& track : file.tracks)
    {
        auto t = std::make_unique<juce::DynamicObject>();
        t->setProperty ("name", track.name);
        t->setProperty ("instrument", track.instrument);

        juce::Array<juce::var> notes;
        for (const auto& n : track.notes)
        {
            auto o = std::make_unique<juce::DynamicObject>();
            o->setProperty ("start", n.start);
            o->setProperty ("length", n.length);
            o->setProperty ("pitch", n.pitch);
            o->setProperty ("velocity", n.velocity);
            o->setProperty ("channel", n.channel);
            notes.add (juce::var (o.release()));
        }
        t->setProperty ("notes", notes);

        juce::Array<juce::var> ccs;
        for (const auto& c : track.controllers)
        {
            auto o = std::make_unique<juce::DynamicObject>();
            o->setProperty ("ticks", c.ticks);
            o->setProperty ("controller", c.controller);
            o->setProperty ("value", c.value);
            o->setProperty ("channel", c.channel);
            ccs.add (juce::var (o.release()));
        }
        t->setProperty ("controllers", ccs);

        tracks.add (juce::var (t.release()));
    }

    root->setProperty ("tracks", tracks);
    return juce::var (root.release());
}

bool fromVar (const juce::var& data, File& result, juce::String& error)
{
    error.clear();
    result = File();

    auto* root = data.getDynamicObject();
    if (root == nullptr)
    {
        error = "objet JSON attendu";
        return false;
    }

    result.ticksPerQuarter = juce::jlimit (24, 9600, (int) root->getProperty ("ticksPerQuarter"));
    if (result.ticksPerQuarter == 0)
        result.ticksPerQuarter = 480;

    const double tempo = (double) root->getProperty ("tempo");
    result.tempo = tempo > 1.0 ? juce::jlimit (20.0, 400.0, tempo) : 120.0;

    const auto* list = root->getProperty ("tracks").getArray();
    if (list == nullptr)
    {
        error = "aucune piste dans les donnees";
        return false;
    }

    for (const auto& item : *list)
    {
        auto* t = item.getDynamicObject();
        if (t == nullptr)
            continue;

        TrackData track;
        track.name = t->getProperty ("name").toString();
        track.instrument = t->getProperty ("instrument").toString();

        if (const auto* notes = t->getProperty ("notes").getArray())
            for (const auto& n : *notes)
            {
                auto* o = n.getDynamicObject();
                if (o == nullptr)
                    continue;

                Note note;
                note.start = (int) o->getProperty ("start");
                note.length = juce::jmax (1, (int) o->getProperty ("length"));
                note.pitch = juce::jlimit (0, 127, (int) o->getProperty ("pitch"));
                note.velocity = juce::jlimit (1, 127, (int) o->getProperty ("velocity"));
                note.channel = juce::jlimit (1, 16, (int) o->getProperty ("channel"));
                track.notes.push_back (note);
            }

        if (track.notes.empty())
            continue;

        result.tracks.push_back (std::move (track));
    }

    if (result.tracks.empty())
    {
        error = "aucune note a exporter";
        return false;
    }

    return true;
}
}
