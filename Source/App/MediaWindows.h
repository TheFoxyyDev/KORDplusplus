#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

namespace mixchive
{
    // Windows can't read .m4a through JUCE, so KORD asks Windows' own Media Foundation.
    // macOS reads and makes them itself: there the first does nothing and the second says no.
    void installMediaFormats();   // from then on every AudioFormatManager in the app knows .m4a, .mp4 and .aac
    juce::AudioFormat* createMediaFormat();   // null outside Windows

    // AAC starts with a little silence of its own (about 48 ms) and ends with some; the file says how much.
    // In samples at 'rate', the file's own. length 0: it doesn't say.
    struct MediaTrim { juce::int64 start = 0, length = 0, whole = 0; double rate = 0; };
    MediaTrim readMediaTrim (const juce::File&);

    // A WAV as .m4a (AAC, 192 kbps: the most Windows' encoder does).
    bool encodeM4a (const juce::File& wav, const juce::File& m4a, juce::String& error);
}
