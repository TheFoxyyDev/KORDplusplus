#pragma once

#include "KordPlugin.h"

namespace kord
{
    // Offline test of KRD - Autotune on a vocal file: writes the result, returns a measurement report.
    juce::String autotuneFileReport (const juce::File& in, const juce::File& out, int key, int scale, float speedMs);

    // Settings in the Analog Pack's presets that the devices can't read (none, or a test fails).
    juce::StringArray analogPresetProblems();

    // Put one of these at file scope in each plugin's .cpp:
    //   static kord::Registration reg ({ "ekualizer", "KRD - Ekualizer", "EQ",
    //                                    [] { return std::make_unique<Ekualizer>(); } });
    struct Registration
    {
        explicit Registration (PluginInfo);
    };

    std::vector<PluginInfo>& registry();
}
