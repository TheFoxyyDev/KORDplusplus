#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

namespace mixchive::beat
{
    // What a beat's file name says, e.g. "[FREE] Drake Type Beat - 'Night' (prod. X) 142bpm F#m":
    // title "Night", 142 BPM, F# minor. Producers almost always write these, and they are more
    // reliable than detecting them from the audio.
    struct NameInfo
    {
        juce::String title;          // cleaned up; the file name itself if nothing better was found
        double bpm = 0.0;            // 0 = not in the name
        int keyRoot = -1;            // 0 = C ... 11 = B, -1 = not in the name
        bool minor = false;
    };
    NameInfo parseName (const juce::String& fileNameWithoutExtension);

    // Silence before the first sound (above -50 dBFS), looking at most 3 seconds in; 0 if none.
    double leadingSilenceSeconds (const juce::File&);
}
