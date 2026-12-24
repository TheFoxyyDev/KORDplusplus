#pragma once

#include "Views.h"

namespace mixchive
{
    // Version history: every save, a snapshot every 10 minutes of work, and the last autosave,
    // listed by time ("1 h ago"). Restore one (what's there now is kept first) or open it as a copy
    // to listen next to the current version.
    void showVersionHistory (AppContext&);

    juce::String describeAge (juce::Time then, juce::Time now);   // "just now", "12 min ago", "yesterday 14:32"
}
