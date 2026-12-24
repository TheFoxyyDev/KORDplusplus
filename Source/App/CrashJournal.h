#pragma once

#include "Common.h"

namespace mixchive
{
    // Records what Mixchive was doing with a plugin (loading it, opening its UI)
    // just before it happens. If Mixchive crashes, the entry survives, and on the
    // next launch we can name the plugin and offer to block it.
    class CrashJournal
    {
    public:
        struct Entry { juce::String pluginUid, pluginName, action; };

        class Scope
        {
        public:
            Scope (const juce::String& uid, const juce::String& name, const juce::String& action);
            ~Scope();
        };

        static void mark (const juce::String& uid, const juce::String& name, const juce::String& action);
        static void clear();
        static std::optional<Entry> takeLeftoverEntry();   // reads and clears
    };
}
