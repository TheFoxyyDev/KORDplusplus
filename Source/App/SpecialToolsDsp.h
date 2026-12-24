#pragma once

#include "Common.h"
#include <map>

// The Special tools' sound: plain offline audio code (any thread), and what each tool's window shows.
namespace mixchive
{
    enum class SpecialTool { reverseReverb, stutter, tapeStop, delayThrow, riser, impact, chops, formant, freeze, lofi };

    namespace specialtools
    {
        using Audio = juce::AudioBuffer<float>;
        using Values = std::map<juce::String, double>;   // knobs and choices by id

        enum class Unit { percent, signedPercent, db, hz, ms, seconds, semitones, steps, count, factor };
        juce::String format (Unit, double);

        struct Param  { juce::String id, name; double lo, hi, mid, def; Unit unit; juce::String tip; double diceLo, diceHi; };
        struct Choice { juce::String id, label; juce::StringArray items; int def; juce::String tip; bool dice = true; };
        struct Preset { juce::String name; Values values; };

        struct Tool
        {
            SpecialTool kind;
            juce::String id, name, what;
            juce::Colour colour;
            std::vector<Param> params;
            std::vector<Choice> choices;
            std::vector<Preset> presets;   // built in
        };
        const std::vector<Tool>& tools();
        const Tool& toolFor (SpecialTool);
        Values defaults (const Tool&);
        Values dice (const Tool&, juce::Random&);          // random, inside ranges that still sound good
        double beatsOf (const juce::String& label);         // "1/8T", "2 beats", "1 bar"...
        juce::String chosen (const Tool&, const Values&, const juce::String& choiceId);

        struct Input { const Audio& vocal; double sr; int start; double bpm; int keyRoot = -1; bool minor = false; };
        struct Result
        {
            Audio audio;
            double offset = 0;       // seconds from the line's start to the effect's
            bool instead = false;    // it plays in place of the vocal there
        };
        Result render (SpecialTool, const Input&, const Values&);
        double sourceSeconds (SpecialTool, const Values&, double bpm);   // how much of the clip it uses, for the picture

        // Where a tool starts in a fresh clip (sample): the first word, or the last one for tape stops and throws.
        int defaultStart (SpecialTool, const Audio&, double sr, double bpm);
        int firstSound (const Audio&, double sr);
        int lastWord (const Audio&, double sr);

        //== Presets of your own: one small file each ==
        bool savePreset (const juce::File& folder, const juce::String& name, const Tool&, const Values&);
        std::optional<Values> loadPreset (const juce::File&, const Tool&);   // missing values get their default

        //== Vocal chops ==
        constexpr int numPads = 8;
        std::vector<juce::Range<int>> chopSlices (const Input&, const Values&);                 // always 8
        std::vector<Audio> chopVoices (const Input&, const Values&);                            // each pad, tuned and shaped
        Audio chopPattern (const std::vector<Audio>& pads, const Values&, double sr, double bpm);
        inline juce::String rowId (int pad)     { return "row" + juce::String (pad); }           // steps as bits
        inline juce::String padPitchId (int pad) { return "pitch" + juce::String (pad); }
        int chopSteps (const Values&);                                                          // 16 or 32
        inline bool stepOn (const Values& v, int pad, int step)
        {
            auto it = v.find (rowId (pad));
            return it != v.end() && ((juce::uint32) it->second >> step & 1u) != 0;
        }
        void setStep (Values&, int pad, int step, bool on);

        //== The first two tools' own functions ==
        struct ReverseSettings { float decay = 3.5f, size = 70, tone = 9000, lowCut = 250, width = 100, word = 450, voice = 0, level = -3; };
        Audio reverseReverb (const Audio& vocal, double sr, int start, double seconds, const ReverseSettings&);
        struct StutterSettings { double beatsPerSlice = 0.25; int speedUp = 0; float gate = 85, pitch = 0, build = 40, sweep = 0; bool flip = false; float level = 0; };
        Audio stutter (const Audio& vocal, double sr, int start, double seconds, double bpm, const StutterSettings&);
    }
}
