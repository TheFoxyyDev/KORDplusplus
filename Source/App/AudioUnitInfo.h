#pragma once

#include "Common.h"

namespace mixchive::au
{
    struct ComponentInfo
    {
        juce::String identifier;     // JUCE-style "AudioUnit:Effects/aufx,XXXX,YYYY"
        juce::String name, manufacturer, version;
        bool isWaves = false;
    };

    // Lists installed AU effects (aufx + aumf) without loading any plugin code.
    // Instruments, generators and MIDI effects are skipped: Mixchive has no instruments.
    std::vector<ComponentInfo> listEffects();
}
