#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>

// Mixchive's manual pitch editor engine (offline; never runs on the audio thread).
//  1. analyse(): YIN pitch tracking on a 16 kHz mono copy -> f0 per 8 ms frame
//  2. segment(): voiced frames grouped into notes (split on silence or a held pitch change)
//  3. targetCurve(): per-frame target pitch from each note's shift / centre / variation
//  4. render(): TD-PSOLA resynthesis at the original sample rate. Formants stay put for
//     normal corrections; frames you didn't change are copied untouched.
namespace mixchive::pitch
{
    struct Analysis
    {
        double sampleRate = 0;           // of the source audio
        double frameSeconds = 0.008;     // hop
        std::vector<float> f0;           // Hz, 0 = unvoiced
        std::vector<float> midi;         // MIDI note (float), 0 = unvoiced

        int numFrames() const            { return (int) f0.size(); }
        double frameTime (int i) const   { return i * frameSeconds; }
        int frameAt (double t) const     { return juce::jlimit (0, juce::jmax (0, numFrames() - 1), (int) (t / frameSeconds)); }
    };

    struct Note
    {
        int startFrame = 0, endFrame = 0;   // [start, end)
        float pitch = 0;                    // median MIDI pitch as sung
        float shift = 0;                    // semitones you moved it
        float centre = 0;                   // 0..1: pull the note's average onto the nearest semitone
        float variation = 0;                // 0..1: flatten drift and vibrato around the average
        float gainDb = 0;                   // note volume (-24..+12 dB)
        float glide = 0;                    // 0..1: slide in from the previous note (up to 150 ms)

        // variation: -1..1. Positive flattens drift and vibrato; negative exaggerates them.
        bool pitchEdited() const
        {
            return std::abs (shift) > 1.0e-4f || centre > 1.0e-4f || std::abs (variation) > 1.0e-4f || glide > 1.0e-4f;
        }
        bool isEdited() const   { return pitchEdited() || std::abs (gainDb) > 0.01f; }

        float targetCentre() const
        {
            auto moved = pitch + shift;
            return moved + centre * ((float) std::round (moved) - moved);
        }
    };

    Analysis analyse (const juce::AudioBuffer<float>& audio, double sampleRate);
    std::vector<Note> segment (const Analysis&);
    std::vector<float> targetCurve (const Analysis&, const std::vector<Note>&);   // MIDI per frame, 0 = untouched
    juce::AudioBuffer<float> render (const juce::AudioBuffer<float>& audio, const Analysis&, const std::vector<float>& target);
    void applyNoteGains (juce::AudioBuffer<float>&, const Analysis&, const std::vector<Note>&);   // 10 ms ramps

    juce::String noteName (int midiNote);   // "A3", "C#4"

    // Split a note in two at a frame (both halves keep its edits), or merge notes into one.
    bool splitNote (const Analysis&, std::vector<Note>&, int noteIndex, int atFrame);
    int mergeNotes (const Analysis&, std::vector<Note>&, std::vector<int> indices);   // returns the merged index
}
