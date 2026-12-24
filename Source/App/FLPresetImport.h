#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <optional>
#include <vector>

// Reads FL Studio mixer presets (.fst) so a chain can be rebuilt in Mixchive with the
// same third-party plugins and settings. FL's file format isn't documented; this follows
// the event layout FL 20-24 writes (header "FLhd", events in "FLdt"):
//   201/203  plugin type ("Fruity Wrapper") and display name
//   213      wrapper data: records (u32 id, u64 size, data); 50 = format (7 VST3, 9 AU),
//            52 = VST3 class ID, 54 = plugin name, 55 = path, 56 = vendor, 53 = state
//   98       mixer slot index (follows the slot's plugin)
//   225      mixer parameters (12-byte records): per slot "enabled" (0) and "mix" (1)
// FL's own plugins (Fruity *) can't run outside FL and are listed as skipped.
namespace mixchive::flstudio
{
    struct Plugin
    {
        enum class Format { vst3, audioUnit, other };

        juce::String displayName;        // as FL showed it, e.g. "API-2500 Stereo"
        juce::String pluginName;         // the plugin/bundle name FL stored
        juce::String vendor;
        Format format = Format::other;
        int slot = -1;
        bool isFLNative = false;         // a Fruity plugin: can't be hosted outside FL
        bool enabled = true;
        float mix = 1.0f;                // FL's per-slot mix knob

        std::optional<std::array<uint8_t, 16>> vst3ClassID;
        juce::MemoryBlock componentState, controllerState;   // VST3: IComponent / IEditController
        juce::MemoryBlock auClassInfo;                         // AU: the ClassInfo property list

        bool hasState() const   { return componentState.getSize() > 0 || auClassInfo.getSize() > 0; }

        // The plugin's settings in the format JUCE's own plugin hosting reads
        // (AudioPluginInstance::setStateInformation). Empty if FL didn't store any.
        juce::MemoryBlock juceState() const;

        // How JUCE identifies this VST3 class (PluginDescription::uniqueId / deprecatedUid).
        int vst3UniqueId() const;
        int vst3DeprecatedUid() const;
    };

    struct Preset
    {
        juce::String name;               // the mixer track name saved in the preset
        juce::String flVersion;
        std::vector<Plugin> plugins;     // in slot order
    };

    std::optional<Preset> readPreset (const juce::File&, juce::String& error);

    // Best match among the catalog's plugins (same format, then class ID, then name).
    std::optional<juce::PluginDescription> findInstalled (const Plugin&, const juce::Array<juce::PluginDescription>& all);

    juce::File defaultPresetFolder();    // ~/Documents/Image-Line/FL Studio/Presets/Mixer presets
}
