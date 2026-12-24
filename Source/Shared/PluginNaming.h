#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

// Pure helpers shared by Mixchive and MixchiveScanner. No engine, no state.
namespace mixchive::naming
{
    // The last part of a path, with either kind of slash (Windows paths use \, Mac paths and
    // plugin identifiers use /), so the same names work on both systems.
    inline juce::String lastPathPart (const juce::String& path)
    {
        auto p = path.trimCharactersAtEnd ("/\\");
        auto cut = juce::jmax (p.lastIndexOfChar ('/'), p.lastIndexOfChar ('\\'));
        return cut >= 0 ? p.substring (cut + 1) : p;
    }

    // "/Library/Audio/Plug-Ins/VST3/WaveShell1-VST3 16.1.vst3" -> "16.1"
    // "WaveShell1-VST3-ARA 16.0.vst3" -> "16.0". Empty if not a WaveShell.
    inline juce::String waveShellVersion (const juce::String& fileOrIdentifier)
    {
        auto name = lastPathPart (fileOrIdentifier).upToLastOccurrenceOf (".", false, false);
        if (name.isEmpty()) name = lastPathPart (fileOrIdentifier);

        if (! name.startsWithIgnoreCase ("WaveShell"))
            return {};

        auto last = name.fromLastOccurrenceOf (" ", false, false).trim();
        return last.containsOnly ("0123456789.") ? last : juce::String();
    }

    inline bool isWaveShellFile (const juce::String& fileOrIdentifier)
    {
        return lastPathPart (fileOrIdentifier).startsWithIgnoreCase ("WaveShell");
    }

    inline bool isWaves (const juce::PluginDescription& d)
    {
        return isWaveShellFile (d.fileOrIdentifier)
            || d.manufacturerName.trim().equalsIgnoreCase ("Waves")
            || d.manufacturerName.startsWithIgnoreCase ("Waves ");
    }

    // Compares dotted versions numerically: "16.1" > "15.2" > "14.12" > "14.9"
    inline int compareVersions (const juce::String& a, const juce::String& b)
    {
        auto pa = juce::StringArray::fromTokens (a, ".", {});
        auto pb = juce::StringArray::fromTokens (b, ".", {});

        for (int i = 0; i < juce::jmax (pa.size(), pb.size()); ++i)
        {
            auto va = pa[i].getIntValue(), vb = pb[i].getIntValue();
            if (va != vb)
                return va < vb ? -1 : 1;
        }

        return 0;
    }

    // Version used to rank duplicates. For Waves this is the shell version,
    // because the plugin's own version string is often the same across shells.
    inline juce::String rankingVersion (const juce::PluginDescription& d)
    {
        auto shell = waveShellVersion (d.fileOrIdentifier);
        return shell.isNotEmpty() ? shell : d.version;
    }

    // Waves names end in their channel variant: "C1 comp Stereo", "H-Delay Mono/Stereo".
    struct Variant { juce::String base, variant; };

    inline Variant splitWavesVariant (const juce::String& name)
    {
        static const char* suffixes[] = { "Mono/Stereo", "Stereo/5.1", "Mono/5.1", "5.1/5.1",
                                          "Stereo", "Mono", "M/S", "Sur", "5.0", "5.1", "7.1" };

        for (auto* s : suffixes)
            if (name.endsWithIgnoreCase (juce::String (" ") + s))
                return { name.dropLastCharacters ((int) strlen (s) + 1).trim(), s };

        return { name, {} };
    }

    // Two descriptions are "the same plugin" if vendor and name match (format ignored).
    inline juce::String dedupeKey (const juce::PluginDescription& d)
    {
        auto vendor = isWaves (d) ? juce::String ("waves") : d.manufacturerName.trim().toLowerCase();
        return vendor + "|" + d.name.trim().toLowerCase();
    }

    // True if `a` should be shown instead of `b`: VST3 beats AU, then newer version wins.
    inline bool isPreferredOver (const juce::PluginDescription& a, const juce::PluginDescription& b)
    {
        auto formatRank = [] (const juce::PluginDescription& d)
        {
            return d.pluginFormatName == "VST3" ? 2 : (d.pluginFormatName == "AudioUnit" ? 1 : 0);
        };

        if (formatRank (a) != formatRank (b))
            return formatRank (a) > formatRank (b);

        auto c = compareVersions (rankingVersion (a), rankingVersion (b));
        if (c != 0)
            return c > 0;

        // Plain shells beat the ARA shell for the same version.
        return ! a.fileOrIdentifier.containsIgnoreCase ("-ARA") && b.fileOrIdentifier.containsIgnoreCase ("-ARA");
    }

    inline juce::String displayVendor (const juce::PluginDescription& d)
    {
        if (isWaves (d))
            return "Waves";

        return d.manufacturerName.isNotEmpty() ? d.manufacturerName : juce::String ("Unknown vendor");
    }

    inline juce::String formatLabel (const juce::String& pluginFormatName)
    {
        return pluginFormatName == "AudioUnit" ? juce::String ("AU") : pluginFormatName;
    }
}
