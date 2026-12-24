#pragma once

#include "Views.h"

namespace mixchive
{
    // Mix Time Machine: every version of the mix (saves, 10-minute snapshots, branches) on one list,
    // with what changed in plain words. Hear any version against now (A/B), restore all of it or only
    // some channels (say, just the vocal processing), branch the mix, and compare the low end of
    // several versions side by side.
    void showTimeMachine (AppContext&);
    void closeTimeMachine();   // puts the current mix back first if an older one is being auditioned
    juce::Image renderTimeMachinePreview (AppContext&, int width, int height);   // diagnostics: the window as an image
}
