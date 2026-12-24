#pragma once

#include "Views.h"

namespace mixchive
{
    // Input level check: sing your loudest part for 8 seconds; Mixchive measures the peaks and the
    // typical level and tells you which way (and roughly how far) to turn the Gain knob on your
    // interface. Mixchive can't turn a Scarlett's analogue knob itself, so it guides you.
    namespace levelcheck
    {
        struct Verdict
        {
            enum class Level { noSignal, veryQuiet, quiet, good, hot, clipping } level = Level::noSignal;
            juce::String headline, advice;
        };
        // peakDb: loudest moment; typicalDb: the level most of the singing sits at (median of 50 ms peaks).
        Verdict judge (float peakDb, float typicalDb);

        void show (AppContext&);   // opens the window for the REC track's input (or the selected armed track)
    }
}
