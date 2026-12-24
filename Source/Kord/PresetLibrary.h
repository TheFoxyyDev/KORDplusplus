#pragma once

#include "KordPlugin.h"

// The KRD preset library: starting points modelled on common studio practice, grouped by
// "Category: name". Each preset is a short list of parameter=value pairs; everything else stays
// at its default. Some parameters (the song's key in Autotune, for example) are kept as they are.
namespace kord::presets
{
    struct Entry
    {
        juce::String name;   // "Vocal: plate (classic)"
        juce::String spec;   // "size=55 decay=1.8 mix=18"; Ekualizer bands: "b3=Bell,300,-3,1.2"
    };

    const std::vector<Entry>& library (const juce::String& pluginId);
    juce::StringArray keptParameters (const juce::String& pluginId);   // not reset by a preset

    // Resets to defaults (except the kept parameters), then applies the spec. Returns any problems
    // (unknown parameter, value out of range), empty when it all applied.
    juce::StringArray apply (KordProcessor&, const juce::String& spec);
    void resetToDefaults (KordProcessor&);

    // Finds a preset by its full name ("Vocal: plate (classic)") among the plugin's own presets
    // and the library, and applies it. False if there's no such preset.
    bool applyByName (KordProcessor&, const juce::String& presetName);

    // Mixer track templates: a full vocal chain from KRD plugins only, per role.
    struct ChainStep { juce::String pluginId, preset; };
    struct VocalChain
    {
        juce::String name, description;
        std::vector<ChainStep> steps;
        float reverbSendDb = -100.0f, delaySendDb = -100.0f;   // -100: no send
        float faderDb = 0.0f;
    };
    const std::vector<VocalChain>& vocalChains();
}
