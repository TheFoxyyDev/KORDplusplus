#include "FLPresetImport.h"

namespace mixchive::flstudio
{
    using namespace juce;

    namespace
    {
        struct Reader
        {
            const uint8_t* data;
            size_t size, pos = 0;

            bool canRead (size_t n) const   { return pos + n <= size; }
            uint8_t  u8()                   { return data[pos++]; }
            uint16_t u16()                  { auto v = (uint16_t) ByteOrder::littleEndianShort (data + pos); pos += 2; return v; }
            uint32_t u32()                  { auto v = ByteOrder::littleEndianInt (data + pos); pos += 4; return v; }
            uint64_t u64()                  { auto v = ByteOrder::littleEndianInt64 (data + pos); pos += 8; return v; }
        };

        struct Event
        {
            int id = 0;
            uint32_t value = 0;
            MemoryBlock blob;
        };

        String utf16 (const MemoryBlock& b)
        {
            std::vector<juce_wchar> chars;
            auto* bytes = (const uint8_t*) b.getData();
            for (size_t i = 0; i + 1 < b.getSize(); i += 2)
            {
                auto c = (juce_wchar) (bytes[i] | (bytes[i + 1] << 8));
                if (c == 0) break;
                chars.push_back (c);
            }
            chars.push_back (0);
            return String (CharPointer_UTF32 (chars.data())).trim();   // FL names are plain BMP text
        }

        String utf8 (const MemoryBlock& b)
        {
            auto* text = (const char*) b.getData();
            auto length = (int) strnlen (text, b.getSize());
            return String::fromUTF8 (text, length).trim();
        }

        // FL's event stream: id < 64 byte, < 128 word, < 192 dword, otherwise a blob with a varint length.
        bool readEvents (const MemoryBlock& file, std::vector<Event>& out, String& error)
        {
            Reader r { (const uint8_t*) file.getData(), file.getSize() };

            if (! r.canRead (8) || memcmp (r.data, "FLhd", 4) != 0)
            {
                error = "This isn't an FL Studio preset (no FLhd header).";
                return false;
            }
            r.pos = 4;
            auto headerSize = r.u32();
            r.pos += headerSize;
            if (! r.canRead (8) || memcmp (r.data + r.pos, "FLdt", 4) != 0)
            {
                error = "This FL Studio file has no data chunk.";
                return false;
            }
            r.pos += 8;

            while (r.pos < r.size)
            {
                Event e;
                e.id = r.u8();

                if (e.id < 64)        { if (! r.canRead (1)) break; e.value = r.u8(); }
                else if (e.id < 128)  { if (! r.canRead (2)) break; e.value = r.u16(); }
                else if (e.id < 192)  { if (! r.canRead (4)) break; e.value = r.u32(); }
                else
                {
                    size_t length = 0;
                    for (int shift = 0; r.canRead (1) && shift < 35; shift += 7)
                    {
                        auto c = r.u8();
                        length |= (size_t) (c & 0x7f) << shift;
                        if ((c & 0x80) == 0)
                            break;
                    }
                    if (! r.canRead (length))
                    {
                        error = "The preset file is cut off or damaged.";
                        return false;
                    }
                    e.blob.append (r.data + r.pos, length);
                    r.pos += length;
                }
                out.push_back (std::move (e));
            }
            return true;
        }

        // Records of (u32 id, u64 size, data) from `start`.
        std::vector<std::pair<uint32_t, MemoryBlock>> records (const MemoryBlock& b, size_t start)
        {
            std::vector<std::pair<uint32_t, MemoryBlock>> out;
            Reader r { (const uint8_t*) b.getData(), b.getSize(), start };

            while (r.canRead (12))
            {
                auto id = r.u32();
                auto size = r.u64();
                if (! r.canRead ((size_t) size))
                    break;
                out.emplace_back (id, MemoryBlock (r.data + r.pos, (size_t) size));
                r.pos += (size_t) size;
            }
            return out;
        }

        void readWrapper (const MemoryBlock& wrapper, Plugin& p)
        {
            MemoryBlock state;
            for (auto& [id, data] : records (wrapper, 4))   // skips the wrapper's version number
            {
                if (id == 50 && data.getSize() >= 4)
                {
                    auto kind = ByteOrder::littleEndianInt (data.getData());
                    p.format = kind == 7 ? Plugin::Format::vst3 : kind == 9 ? Plugin::Format::audioUnit : Plugin::Format::other;
                }
                else if (id == 52 && data.getSize() == 16)
                {
                    // FL stores the class ID as a Windows GUID (first three fields little-endian);
                    // VST3 on the Mac uses plain byte order, so swap those back.
                    auto* g = (const uint8_t*) data.getData();
                    std::array<uint8_t, 16> cid { g[3], g[2], g[1], g[0], g[5], g[4], g[7], g[6],
                                                  g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15] };
                    p.vst3ClassID = cid;
                }
                else if (id == 54) p.pluginName = utf8 (data);
                else if (id == 56) p.vendor = utf8 (data);
                else if (id == 53) state = data;
            }

            if (state.isEmpty())
                return;

            if (p.format == Plugin::Format::vst3 && state.getSize() >= 16)
            {
                // u32, u32, u64 header size, header, then records: 3 = component, 2 = controller, 4 = FL's parameter map
                auto headerSize = ByteOrder::littleEndianInt64 ((const char*) state.getData() + 8);
                for (auto& [id, data] : records (state, 16 + (size_t) headerSize))
                {
                    if (id == 3) p.componentState = data;
                    if (id == 2) p.controllerState = data;
                }
            }
            else if (p.format == Plugin::Format::audioUnit)
            {
                for (auto& [id, data] : records (state, 0))
                    if (data.getSize() > 8 && (memcmp (data.getData(), "bplist", 6) == 0 || memcmp (data.getData(), "<?xml", 5) == 0))
                        p.auClassInfo = data;
            }
        }

        int hashOf (const uint32_t* values, int n)
        {
            uint32_t v = 0;
            for (int i = 0; i < n; ++i)
                v = v * 31 + values[i];
            return (int) v;
        }
    }

    //==========================================================================
    MemoryBlock Plugin::juceState() const
    {
        MemoryBlock out;

        if (format == Format::vst3 && ! componentState.isEmpty())
        {
            XmlElement xml ("VST3PluginState");
            xml.createNewChildElement ("IComponent")->addTextElement (componentState.toBase64Encoding());
            if (! controllerState.isEmpty())
                xml.createNewChildElement ("IEditController")->addTextElement (controllerState.toBase64Encoding());
            AudioProcessor::copyXmlToBinary (xml, out);
        }
        else if (format == Format::audioUnit)
        {
            out = auClassInfo;
        }
        return out;
    }

    int Plugin::vst3UniqueId() const
    {
        if (! vst3ClassID) return 0;
        auto& c = *vst3ClassID;
        uint32_t longs[4];
        for (int i = 0; i < 4; ++i)   // FUID::getLong1..4 on macOS: big-endian words
            longs[i] = ((uint32_t) c[(size_t) i * 4] << 24) | ((uint32_t) c[(size_t) i * 4 + 1] << 16)
                     | ((uint32_t) c[(size_t) i * 4 + 2] << 8) | (uint32_t) c[(size_t) i * 4 + 3];
        return hashOf (longs, 4);
    }

    int Plugin::vst3DeprecatedUid() const
    {
        if (! vst3ClassID) return 0;
        uint32_t chars[16];
        for (size_t i = 0; i < 16; ++i)
            chars[i] = (uint32_t) (int) (int8_t) (*vst3ClassID)[i];   // TUID is a (signed) char array
        return hashOf (chars, 16);
    }

    //==========================================================================
    std::optional<Preset> readPreset (const File& file, String& error)
    {
        MemoryBlock bytes;
        if (! file.loadFileAsData (bytes))
        {
            error = "Couldn't read " + file.getFullPathName();
            return std::nullopt;
        }

        std::vector<Event> events;
        if (! readEvents (bytes, events, error))
            return std::nullopt;

        Preset preset;
        preset.name = file.getFileNameWithoutExtension();
        std::vector<Plugin> pending;     // plugins seen since the last slot marker
        Plugin current;
        bool inPlugin = false;
        struct SlotParams { bool enabled = true; float mix = 1.0f; };
        std::map<int, SlotParams> slotParams;

        auto finishPlugin = [&]
        {
            if (inPlugin)
                pending.push_back (current);
            current = {};
            inPlugin = false;
        };

        for (auto& e : events)
        {
            switch (e.id)
            {
                case 199: preset.flVersion = utf8 (e.blob); break;
                case 204: preset.name = utf16 (e.blob).isNotEmpty() ? utf16 (e.blob) : preset.name; break;

                case 201:   // a new plugin starts with its type name
                    finishPlugin();
                    inPlugin = true;
                    current.isFLNative = ! utf16 (e.blob).equalsIgnoreCase ("Fruity Wrapper");
                    if (current.isFLNative)
                        current.displayName = utf16 (e.blob);
                    break;

                case 203: if (inPlugin) current.displayName = utf16 (e.blob); break;
                case 213: if (inPlugin && ! current.isFLNative) readWrapper (e.blob, current); break;

                case 98:    // slot marker: the plugin(s) just read belong to this slot
                    finishPlugin();
                    for (auto& p : pending)
                    {
                        p.slot = (int) e.value;
                        preset.plugins.push_back (p);
                    }
                    pending.clear();
                    break;

                case 225:   // mixer parameters
                {
                    Reader r { (const uint8_t*) e.blob.getData(), e.blob.getSize() };
                    while (r.canRead (12))
                    {
                        r.u32();
                        auto id = r.u8();
                        r.u8();
                        auto where = r.u16();
                        auto value = (int32_t) r.u32();
                        auto slot = where & 0x3f;
                        if (id == 0) slotParams[slot].enabled = value != 0;
                        if (id == 1) slotParams[slot].mix = jlimit (0.0f, 1.0f, (float) value / 12800.0f);
                    }
                    break;
                }
                default: break;
            }
        }

        finishPlugin();
        for (auto& p : pending)   // no slot marker after them: put them at the end
        {
            p.slot = preset.plugins.empty() ? 0 : preset.plugins.back().slot + 1;
            preset.plugins.push_back (p);
        }

        for (auto& p : preset.plugins)
            if (auto it = slotParams.find (p.slot); it != slotParams.end())
            {
                p.enabled = it->second.enabled;
                p.mix = it->second.mix;
            }

        std::stable_sort (preset.plugins.begin(), preset.plugins.end(), [] (auto& a, auto& b) { return a.slot < b.slot; });

        if (preset.plugins.empty())
        {
            error = "There are no plugins in " + file.getFileName() + ".";
            return std::nullopt;
        }
        return preset;
    }

    std::optional<PluginDescription> findInstalled (const Plugin& p, const Array<PluginDescription>& all)
    {
        if (p.isFLNative)
            return std::nullopt;

        auto formatName = p.format == Plugin::Format::audioUnit ? "AudioUnit" : "VST3";
        auto sameFormat = [&] (const PluginDescription& d) { return d.pluginFormatName == formatName; };

        if (p.vst3ClassID)
            for (auto& d : all)
                if (sameFormat (d) && (d.uniqueId == p.vst3UniqueId() || d.deprecatedUid == p.vst3DeprecatedUid()))
                    return d;

        for (auto& name : { p.displayName, p.pluginName })
            for (auto& d : all)
                if (sameFormat (d) && name.isNotEmpty() && d.name.equalsIgnoreCase (name))
                    return d;

        // Last resort: the same plugin in another format (its settings may not carry over).
        for (auto& d : all)
            if (d.name.equalsIgnoreCase (p.displayName))
                return d;

        return std::nullopt;
    }

    File defaultPresetFolder()
    {
        return File::getSpecialLocation (File::userDocumentsDirectory)
                   .getChildFile ("Image-Line/FL Studio/Presets/Mixer presets");
    }
}
