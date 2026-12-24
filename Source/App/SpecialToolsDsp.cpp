#include "SpecialToolsDsp.h"
#include "SessionController.h"
#include "AudioHelpers.h"
#include "PitchEngine.h"
#include "../Kord/KordPlugin.h"
#include "../Kord/KordHelpers.h"

namespace mixchive::specialtools
{
    using namespace juce;

    int firstSound (const AudioBuffer<float>& a, double sr)
    {
        auto mono = audiohelp::toMono (a);
        auto rms = audiohelp::frameRms (mono, sr, 0.01);
        auto loud = audiohelp::percentile (rms, 0.95f);
        if (loud < 1.0e-5f) return 0;
        auto gate = jmax (loud * 0.1f, 1.0e-4f);
        for (size_t i = 0; i < rms.size(); ++i)
            if (rms[i] > gate)
                return jmax (0, (int) ((double) i * 0.01 * sr) - (int) (0.005 * sr));
        return 0;
    }

    static float sampleAt (const AudioBuffer<float>& a, int ch, int i)
    {
        return i >= 0 && i < a.getNumSamples() ? a.getSample (jmin (ch, a.getNumChannels() - 1), i) : 0.0f;
    }

    AudioBuffer<float> reverseReverb (const AudioBuffer<float>& vocal, double sr, int start, double seconds, const ReverseSettings& s)
    {
        auto swell = jmax (1, roundToInt (seconds * sr));
        auto word = jmax (64, roundToInt (s.word * 0.001 * sr));
        AudioBuffer<float> out (2, swell);
        out.clear();
        if (vocal.getNumSamples() == 0 || sr <= 0) return out;

        // The first word, backwards. Its own end (now the beginning) fades so it doesn't click.
        AudioBuffer<float> work (2, word + swell);
        work.clear();
        auto fade = jmin (word / 3, (int) (0.03 * sr));
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < word; ++i)
                work.setSample (c, i, sampleAt (vocal, c, start + word - 1 - i) * jmin (1.0f, (float) i / (float) jmax (1, fade)));
        AudioBuffer<float> voice;
        voice.makeCopyOf (work);
        auto wordPeak = work.getMagnitude (0, word);

        if (auto verb = kord::createInstance ("reverb"))
        {
            if (auto* k = dynamic_cast<kord::KordProcessor*> (verb.get()))
            {
                using kord::dyn::put;
                put (*k, "size", s.size); put (*k, "decay", s.decay); put (*k, "predelay", 0.0f); put (*k, "damp", 25.0f);
                put (*k, "width", s.width); put (*k, "lowcut", s.lowCut); put (*k, "highcut", s.tone); put (*k, "mod", 20.0f); put (*k, "mix", 100.0f);
            }
            constexpr int block = 512;
            verb->setPlayConfigDetails (2, 2, sr, block);
            verb->prepareToPlay (sr, block);
            MidiBuffer midi;
            AudioBuffer<float> b (2, block);
            for (int at = 0; at < work.getNumSamples(); at += block)
            {
                auto n = jmin (block, work.getNumSamples() - at);
                b.clear();
                for (int c = 0; c < 2; ++c) b.copyFrom (c, 0, work, c, at, n);
                verb->processBlock (b, midi);
                for (int c = 0; c < 2; ++c) work.copyFrom (c, at, b, c, 0, n);
            }
            verb->releaseResources();
        }

        // Played backwards: the tail grows, and ends exactly where the line starts.
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < swell; ++i)
                out.setSample (c, i, work.getSample (c, word + swell - 1 - i));
        auto peak = out.getMagnitude (0, swell);
        if (peak > 1.0e-6f && wordPeak > 1.0e-6f) out.applyGain (wordPeak * 0.7f / peak);

        if (s.voice > 0.0f)
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < jmin (word, swell); ++i)
                    out.addSample (c, swell - 1 - i, voice.getSample (c, word - 1 - i) * s.voice * 0.01f * 0.8f);

        auto rise = jmax (1, swell / 3), end = jmin (swell / 4, (int) (0.006 * sr));
        for (int i = 0; i < rise; ++i)
            for (int c = 0; c < 2; ++c) { auto g = (float) i / (float) rise; out.setSample (c, i, out.getSample (c, i) * g * g); }
        if (end > 0) out.applyGainRamp (swell - end, end, 1.0f, 0.0f);
        out.applyGain (Decibels::decibelsToGain (s.level));
        return out;
    }

    AudioBuffer<float> stutter (const AudioBuffer<float>& vocal, double sr, int start, double seconds, double bpm, const StutterSettings& s)
    {
        auto total = jmax (1, roundToInt (seconds * sr));
        AudioBuffer<float> out (2, total);
        out.clear();
        if (vocal.getNumSamples() == 0 || sr <= 0 || bpm <= 0) return out;

        auto slice = s.beatsPerSlice * 60.0 / bpm * sr;
        auto edge = (float) (0.003 * sr);
        double pos = 0;
        for (int k = 0; pos < total - 1; ++k)
        {
            auto p = pos / total;
            auto halvings = s.speedUp > 0 ? jmin (s.speedUp, (int) (p * (s.speedUp + 1))) : 0;
            auto len = jmax (0.008 * sr, slice / (double) (1 << halvings));
            auto from = roundToInt (pos), to = jmin (total, roundToInt (pos + len));
            auto sounding = jmax (8, roundToInt ((to - from) * jlimit (5.0f, 100.0f, s.gate) * 0.01f));
            auto rate = std::pow (2.0, s.pitch * p / 12.0);
            auto b = s.build * 0.01f;
            auto shape = b >= 0 ? 1.0f - b * (1.0f - (float) p) : 1.0f + b * (float) p;
            for (int i = 0; i < sounding && from + i < total; ++i)
            {
                auto src = (s.flip && k % 2 == 1 ? (sounding - 1 - i) : i) * rate;
                auto i0 = (int) src; auto f = (float) (src - i0);
                auto env = jmin (1.0f, (float) (i + 1) / edge, (float) (sounding - i) / edge) * shape;
                for (int c = 0; c < 2; ++c)
                {
                    auto a = sampleAt (vocal, c, start + i0), z = sampleAt (vocal, c, start + i0 + 1);
                    out.setSample (c, from + i, (a + f * (z - a)) * env);
                }
            }
            pos += len;
        }

        if (s.sweep > 0.0f)
        {
            dsp::StateVariableTPTFilter<float> lp;
            lp.prepare ({ sr, 512, 2 });
            lp.setType (dsp::StateVariableTPTFilterType::lowpass);
            auto top = (float) jmin (18000.0, sr * 0.45);
            for (int i = 0; i < total; ++i)
            {
                if (i % 32 == 0)
                    lp.setCutoffFrequency (top * std::pow (300.0f / top, s.sweep * 0.01f * (1.0f - (float) i / (float) total)));
                for (int c = 0; c < 2; ++c) out.setSample (c, i, lp.processSample (c, out.getSample (c, i)));
            }
        }
        out.applyGain (Decibels::decibelsToGain (s.level));
        return out;
    }


    //==============================================================================
    // Descriptions
    String format (Unit u, double v)
    {
        auto sign = [] (double x, double eps) { return x > eps ? String ("+") : String(); };
        switch (u)
        {
            case Unit::percent:       return String (roundToInt (v)) + "%";
            case Unit::signedPercent: return v > 1 ? "up " + String (roundToInt (v)) : v < -1 ? "out " + String (roundToInt (-v)) : String ("flat");
            case Unit::db:            return sign (v, 0.05) + String (v, 1) + " dB";
            case Unit::hz:            return v >= 1000 ? String (v / 1000.0, 1) + " kHz" : String (roundToInt (v)) + " Hz";
            case Unit::ms:            return String (roundToInt (v)) + " ms";
            case Unit::seconds:       return String (v, 1) + " s";
            case Unit::semitones:     return sign (v, 0.05) + String (v, 1) + " st";
            case Unit::steps:         return String (v, 1) + " st";
            case Unit::factor:        return "x" + String (v, 1);
            case Unit::count:         return String (roundToInt (v));
        }
        return {};
    }

    double beatsOf (const String& s)
    {
        if (s.endsWith ("bars") || s.endsWith ("bar"))   return s.getDoubleValue() * 4.0;
        if (s == "1/2 beat")                             return 0.5;
        if (s.endsWith ("beats") || s.endsWith ("beat")) return s.getDoubleValue();
        if (s.startsWith ("1/"))
        {
            auto beats = 4.0 / jmax (1, s.substring (2).getIntValue());
            return s.endsWith ("T") ? beats * 2.0 / 3.0 : s.endsWith ("D") ? beats * 1.5 : beats;
        }
        return 0;   // "To the end"
    }

    const std::vector<Tool>& tools()
    {
        static const std::vector<Tool> all = []
        {
            using U = Unit;
            auto level = [] (double def) { return Param { "level", "Level", -24, 6, -6, def, U::db, "Loudness", def, def }; };
            auto word = [] (double def) { return Param { "word", "Word", 60, 1500, 400, def, U::ms, "How much of the vocal it uses: usually one word", def * 0.7, def * 1.3 }; };
            auto space = [] (double def) { return Param { "space", "Space", 0, 100, 50, def, U::percent, "Reverb around it", 0, 70 }; };
            const Choice layer { "where", "Where", { "On top of the vocal", "Instead of the vocal" }, 0, "On top: a layer next to your vocal. Instead: it takes over that part of the vocal.", false };
            auto part = [] (int def) { return Choice { "part", "Part", { "2 beats", "1 bar", "2 bars", "4 bars", "To the end" }, def, "How much of the clip, from the white line", false }; };
            std::vector<Tool> t;

            t.push_back ({ SpecialTool::reverseReverb, "reverse", "Reverse reverb", "The first word, reversed through a reverb: it swells up into the line.", Colour (0xff4fe3c1),
                { { "decay", "Decay", 0.5, 10, 3, 3.5, U::seconds, "Longer: the swell is full from the start. Shorter: it rushes in at the end.", 1.5, 8 },
                  { "size", "Size", 0, 100, 50, 70, U::percent, "Size of the room", 30, 100 },
                  { "tone", "Tone", 1500, 18000, 6000, 9000, U::hz, "High cut: darker or brighter", 3500, 15000 },
                  { "lowCut", "Low cut", 40, 1000, 250, 250, U::hz, "Takes the mud out of the swell", 150, 500 },
                  { "width", "Width", 0, 100, 50, 100, U::percent, "Mono to wide", 50, 100 },
                  word (450), { "voice", "Voice", 0, 100, 50, 0, U::percent, "Adds the reversed voice itself, not just its reverb", 0, 80 }, level (-3) },
                { { "len", "Length", { "1/2 beat", "1 beat", "2 beats", "1 bar", "2 bars" }, 2, "How long the swell lasts before the line" } },
                { { "Quick breath", { { "len", 1 }, { "decay", 1.6 }, { "size", 40 } } },
                  { "Ghost voice", { { "len", 2 }, { "voice", 80 }, { "tone", 6000 } } },
                  { "Long dark swell", { { "len", 4 }, { "decay", 8 }, { "size", 100 }, { "tone", 4200 } } } } });

            t.push_back ({ SpecialTool::stutter, "stutter", "Stutter", "Repeats a slice of the vocal in time with the beat.", Colour (0xffffa14d),
                { { "gate", "Gate", 10, 100, 55, 85, U::percent, "How much of each slice sounds: lower is choppier", 40, 100 },
                  { "pitch", "Pitch", -12, 12, 0, 0, U::semitones, "Glides up or down over the stutter", -12, 12 },
                  { "build", "Build", -100, 100, 0, 40, U::signedPercent, "Right: gets louder. Left: fades out.", -60, 100 },
                  { "sweep", "Sweep", 0, 100, 50, 0, U::percent, "A filter that opens towards the end", 0, 90 }, level (0) },
                { { "slice", "Slice", { "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" }, 3, "Length of each repeat" },
                  { "len", "Length", { "1/2 beat", "1 beat", "2 beats", "1 bar" }, 1, "How long the stutter lasts" },
                  { "speed", "Speed up", { "Off", "x2", "x4" }, 0, "The slices get shorter on the way, like a drum roll" },
                  { "flip", "Flip", { "Off", "Every other slice backwards" }, 0, "Backwards slices in between" },
                  { "where", "Where", { "Before the line", "Instead of the start of the line" }, 0, "Before: a run into the line. Instead: it takes over the start of the line.", false } },
                { { "Drum roll", { { "slice", 1 }, { "len", 3 }, { "speed", 2 }, { "build", 80 }, { "sweep", 60 } } },
                  { "Triplet hop", { { "slice", 2 }, { "len", 2 }, { "gate", 70 } } },
                  { "Glitch up", { { "slice", 5 }, { "len", 1 }, { "pitch", 12 }, { "flip", 1 } } } } });

            t.push_back ({ SpecialTool::tapeStop, "tape", "Tape stop", "The vocal slows down and drops in pitch, like a record switched off. Or it spins up.", Colour (0xffff6b6b),
                { { "curve", "Curve", 0.3, 4, 1.2, 1.0, U::factor, "Low: holds on, then falls. High: drops right away.", 0.6, 2.2 },
                  { "tone", "Dull", 0, 100, 50, 50, U::percent, "Gets duller as it slows down, like real tape", 0, 90 },
                  { "wow", "Wow", 0, 100, 50, 0, U::percent, "An unsteady motor", 0, 50 },
                  { "grit", "Grit", 0, 100, 50, 0, U::percent, "Tape saturation", 0, 50 }, level (0) },
                { { "mode", "Motor", { "Stop", "Spin up" }, 0, "Stop: slows down to nothing. Spin up: starts slow and is at full speed when the vocal takes over.", false },
                  { "len", "Length", { "1/2 beat", "1 beat", "2 beats", "1 bar" }, 1, "How long it takes" } },
                { { "Quick stop", { { "len", 0 } } }, { "Long wobbly stop", { { "len", 3 }, { "wow", 45 }, { "grit", 40 } } }, { "Spin up", { { "mode", 1 }, { "len", 1 } } } } });

            t.push_back ({ SpecialTool::delayThrow, "throw", "Delay throw", "One word echoes out in time with the beat, fading as it goes.", Colour (0xff5ab4ff),
                { word (380), { "repeats", "Repeats", 1, 12, 5, 5, U::count, "How many echoes", 3, 9 },
                  { "fade", "Fade", 5, 80, 35, 30, U::percent, "How much quieter each echo gets", 15, 45 },
                  { "dark", "Darker", 0, 100, 50, 40, U::percent, "Each echo loses some top", 0, 80 },
                  { "thin", "Thinner", 0, 100, 50, 25, U::percent, "Each echo loses some bottom", 0, 80 },
                  { "width", "Ping-pong", 0, 100, 50, 60, U::percent, "Echoes jump left and right", 0, 100 }, space (25), level (-4) },
                { { "time", "Time", { "1/16", "1/8", "1/8D", "1/4", "1/4D", "1/2" }, 3, "Time between echoes" } },
                { { "Dotted bounce", { { "time", 2 }, { "repeats", 7 }, { "width", 100 } } },
                  { "Dub", { { "time", 4 }, { "repeats", 8 }, { "fade", 18 }, { "dark", 80 }, { "space", 45 } } },
                  { "Phone echo", { { "time", 3 }, { "thin", 100 }, { "dark", 60 } } } } });

            t.push_back ({ SpecialTool::riser, "riser", "Vocal riser", "A word becomes a long rising sound that builds into the line.", Colour (0xffb98cff),
                { word (350), { "rise", "Rise", 0, 24, 10, 12, U::semitones, "How far the pitch climbs", 5, 24 },
                  { "sweep", "Sweep", 0, 100, 50, 70, U::percent, "A filter that opens on the way up", 30, 100 },
                  { "grain", "Texture", 30, 250, 100, 110, U::ms, "Short: buzzing. Long: smooth.", 50, 220 },
                  { "air", "Air", 0, 100, 50, 20, U::percent, "Rising noise mixed in", 0, 60 }, space (45), level (-4) },
                { { "len", "Length", { "2 beats", "1 bar", "2 bars", "4 bars" }, 1, "How long it builds before the line" } },
                { { "Big hook lift", { { "len", 2 }, { "rise", 24 }, { "air", 45 }, { "space", 60 } } },
                  { "Subtle lift", { { "len", 0 }, { "rise", 5 }, { "air", 5 } } },
                  { "Buzz", { { "grain", 40 }, { "rise", 12 }, { "sweep", 95 } } } } });

            t.push_back ({ SpecialTool::impact, "impact", "Impact", "A word becomes a deep, falling boom that lands on the line.", Colour (0xffe6b23a),
                { word (350), { "fall", "Fall", 0, 36, 14, 24, U::steps, "How far the pitch drops", 12, 36 },
                  { "boom", "Boom", 0, 100, 50, 60, U::percent, "A sub hit under it", 20, 90 },
                  { "sweep", "Close", 0, 100, 50, 65, U::percent, "A filter that closes on the way down", 30, 100 },
                  { "grain", "Texture", 30, 250, 100, 120, U::ms, "Short: rough. Long: smooth.", 50, 220 }, space (50), level (-3) },
                { { "len", "Length", { "2 beats", "1 bar", "2 bars", "4 bars" }, 1, "How long it falls" } },
                { { "Sub drop", { { "boom", 100 }, { "fall", 36 }, { "len", 1 } } },
                  { "Voice falling", { { "boom", 0 }, { "fall", 24 }, { "len", 2 }, { "space", 65 } } } } });

            t.push_back ({ SpecialTool::chops, "chops", "Vocal chops", "Cuts the line into 8 pads. Play them with A S D F G H J K, or click the grid.", Colour (0xffff7ad1),
                { { "gate", "Hold", 10, 100, 55, 100, U::percent, "How much of each chop sounds", 40, 100 },
                  { "pitch", "Pitch", -12, 12, 0, 0, U::semitones, "Tunes all the pads", -5, 7 },
                  { "swing", "Swing", 0, 100, 50, 0, U::percent, "Late off-beats", 0, 60 }, space (15), level (-2) },
                { { "cut", "Cut", { "At the syllables", "Even pieces" }, 0, "Where the slices start" },
                  { "part", "From", { "2 beats", "1 bar", "2 bars", "4 bars" }, 2, "How much of the vocal the pads are cut from", false },
                  { "len", "Pattern", { "1 bar", "2 bars" }, 0, "Length of the pattern", false },
                  { "key", "Tune", { "As sung", "In the song's key" }, 1, "Moves each chop to the nearest note in the song's key (or the nearest semitone if the key isn't set)" } }, {} });

            t.push_back ({ SpecialTool::formant, "formant", "Formant shift", "A deeper or smaller voice, on the same notes.", Colour (0xff7ddc5a),
                { { "voice", "Voice", -12, 12, 0, -4, U::semitones, "Left: bigger and darker. Right: smaller and brighter.", -8, 8 },
                  { "pitch", "Pitch", -12, 12, 0, 0, U::semitones, "Moves the notes too", 0, 0 },
                  { "width", "Width", 0, 100, 50, 0, U::percent, "Spreads it left and right", 0, 80 }, level (-3) },
                { part (2), layer },
                { { "Dark adlib", { { "voice", -6 }, { "pitch", 0 } } }, { "Monster (octave down)", { { "voice", -5 }, { "pitch", -12 } } },
                  { "Chipmunk layer", { { "voice", 6 }, { "pitch", 12 }, { "width", 60 } } }, { "Whisper-thin", { { "voice", 4 } } } } });

            t.push_back ({ SpecialTool::freeze, "freeze", "Freeze pad", "Holds one vowel and turns it into a soft pad in the song's key.", Colour (0xff6fd6ff),
                { { "attack", "Fade in", 0, 100, 40, 25, U::percent, "How slowly it comes in", 5, 60 },
                  { "tone", "Tone", 400, 14000, 3000, 4500, U::hz, "Darker or brighter", 1200, 9000 },
                  { "grain", "Focus", 40, 300, 120, 160, U::ms, "Low: breathy and blurred. High: a clear note.", 80, 280 },
                  { "width", "Width", 0, 100, 50, 90, U::percent, "Mono to wide", 50, 100 }, space (40), level (-10) },
                { { "len", "Length", { "1 bar", "2 bars", "4 bars", "8 bars" }, 1, "How long it holds", false },
                  { "chord", "Notes", { "Note", "Octaves", "Fifth", "Chord" }, 3, "Built from the sung note, in the song's key" } },
                { { "Dark bed", { { "tone", 1400 }, { "chord", 1 }, { "len", 2 } } }, { "Glass choir", { { "tone", 9000 }, { "chord", 3 }, { "space", 70 } } } } });

            t.push_back ({ SpecialTool::lofi, "lofi", "Telephone", "Phone, old radio, megaphone, through a wall or under water.", Colour (0xffd0d4da),
                { { "amount", "Amount", 0, 100, 50, 100, U::percent, "Blend with the clean vocal", 70, 100 },
                  { "drive", "Drive", 0, 100, 50, 35, U::percent, "Overload", 10, 80 },
                  { "noise", "Noise", 0, 100, 50, 15, U::percent, "Hiss and crackle", 0, 45 }, level (0) },
                { { "style", "Style", { "Phone", "Radio", "Megaphone", "Wall", "Under water" }, 0, "What it plays through" },
                  part (1), { "where", "Where", { "On top of the vocal", "Instead of the vocal" }, 1, layer.tip, false } }, {} });
            return t;
        }();
        return all;
    }

    const Tool& toolFor (SpecialTool k)
    {
        for (auto& t : tools()) if (t.kind == k) return t;
        return tools().front();
    }

    static double get (const Values& v, const char* id, double other = 0)
    {
        auto it = v.find (id);
        return it != v.end() ? it->second : other;
    }

    void setStep (Values& v, int pad, int step, bool on)
    {
        auto bits = (uint32) get (v, rowId (pad).toRawUTF8());
        v[rowId (pad)] = (double) (on ? bits | (1u << step) : bits & ~(1u << step));
    }

    int chopSteps (const Values& v)   { return get (v, "len") > 0.5 ? 32 : 16; }

    Values defaults (const Tool& t)
    {
        Values v;
        for (auto& p : t.params) v[p.id] = p.def;
        for (auto& c : t.choices) v[c.id] = c.def;
        if (t.kind == SpecialTool::chops)
        {
            for (int i = 0; i < numPads; ++i) { v[rowId (i)] = 0; v[padPitchId (i)] = 0; }
            int pad = 0;
            for (auto step : { 0, 3, 6, 8, 11, 14, 16, 19, 22, 24, 26, 28 }) setStep (v, pad++ % numPads, step, true);
        }
        return v;
    }

    Values dice (const Tool& t, Random& r)
    {
        auto v = defaults (t);
        for (auto& p : t.params) v[p.id] = p.diceLo + (p.diceHi - p.diceLo) * r.nextDouble();
        for (auto& c : t.choices) if (c.dice) v[c.id] = r.nextInt (c.items.size());
        if (t.kind == SpecialTool::chops)
        {
            for (int i = 0; i < numPads; ++i) v[rowId (i)] = 0;
            int pad = r.nextInt (numPads);
            for (int s = 0; s < 32; ++s)
                if (s == 0 || r.nextFloat() < (s % 4 == 0 ? 0.75f : s % 2 == 0 ? 0.5f : 0.22f))
                {
                    setStep (v, pad, s, true);
                    if (r.nextFloat() < 0.7f) pad = (pad + (r.nextFloat() < 0.6f ? 1 : r.nextInt (numPads))) % numPads;
                }
        }
        return v;
    }

    String chosen (const Tool& t, const Values& v, const String& id)
    {
        for (auto& c : t.choices)
            if (c.id == id) return c.items[jlimit (0, c.items.size() - 1, roundToInt (get (v, id.toRawUTF8(), c.def)))];
        return {};
    }

    bool savePreset (const File& folder, const String& name, const Tool& t, const Values& v)
    {
        auto file = folder.getChildFile (File::createLegalFileName (name.trim()) + ".xml");
        if (name.trim().isEmpty() || ! folder.createDirectory()) return false;
        XmlElement xml ("KORDSPECIAL");
        xml.setAttribute ("tool", t.id);
        for (auto& [id, x] : v) xml.setAttribute (id, x);
        return xml.writeTo (file);
    }

    std::optional<Values> loadPreset (const File& f, const Tool& t)
    {
        auto xml = XmlDocument::parse (f);
        if (xml == nullptr || ! xml->hasTagName ("KORDSPECIAL") || xml->getStringAttribute ("tool") != t.id) return {};
        auto v = defaults (t);
        for (auto& [id, x] : v)
        {
            x = xml->getDoubleAttribute (id, x);
            if (! std::isfinite (x)) x = 0;
        }
        for (auto& p : t.params) v[p.id] = jlimit (p.lo, p.hi, v[p.id]);
        for (auto& c : t.choices) v[c.id] = jlimit (0, c.items.size() - 1, roundToInt (v[c.id]));
        for (int i = 0; i < numPads; ++i)
            if (v.count (rowId (i)) > 0) { v[rowId (i)] = jlimit (0.0, 4294967295.0, std::floor (v[rowId (i)])); v[padPitchId (i)] = jlimit (-24.0, 24.0, v[padPitchId (i)]); }
        return v;
    }

    //==============================================================================
    // Building blocks
    static float cubicAt (const Audio& a, int ch, double pos)
    {
        auto i = (int) std::floor (pos); auto f = (float) (pos - i);
        auto y0 = sampleAt (a, ch, i - 1), y1 = sampleAt (a, ch, i), y2 = sampleAt (a, ch, i + 1), y3 = sampleAt (a, ch, i + 2);
        auto c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * f + c2) * f + c1) * f + y1;
    }

    static Audio cut (const Audio& a, int start, int length)
    {
        Audio out (2, jmax (1, length));
        for (int c = 0; c < 2; ++c) for (int i = 0; i < out.getNumSamples(); ++i) out.setSample (c, i, sampleAt (a, c, start + i));
        return out;
    }

    static void fadeEnds (Audio& a, int in, int out)
    {
        auto n = a.getNumSamples();
        in = jlimit (0, n / 2, in); out = jlimit (0, n / 2, out);
        if (in > 0)  a.applyGainRamp (0, in, 0.0f, 1.0f);
        if (out > 0) a.applyGainRamp (n - out, out, 1.0f, 0.0f);
    }

    static void peakTo (Audio& a, float target)
    {
        auto p = a.getMagnitude (0, a.getNumSamples());
        if (p > 1.0e-6f) a.applyGain (target / p);
    }

    // A filter that moves: type and cutoff per 32 samples.
    template <typename Fn>
    static void movingFilter (Audio& a, double sr, dsp::StateVariableTPTFilterType type, Fn&& cutoffAt)
    {
        dsp::StateVariableTPTFilter<float> f;
        f.prepare ({ sr, 512, 2 });
        f.setType (type);
        auto n = a.getNumSamples();
        for (int i = 0; i < n; ++i)
        {
            if (i % 32 == 0) f.setCutoffFrequency (jlimit (20.0f, (float) (sr * 0.45), (float) cutoffAt ((double) i / n)));
            for (int c = 0; c < 2; ++c) a.setSample (c, i, f.processSample (c, a.getSample (c, i)));
        }
    }
    static void lowPass (Audio& a, double sr, float hz)  { movingFilter (a, sr, dsp::StateVariableTPTFilterType::lowpass, [hz] (double) { return hz; }); }
    static void highPass (Audio& a, double sr, float hz) { movingFilter (a, sr, dsp::StateVariableTPTFilterType::highpass, [hz] (double) { return hz; }); }

    // Adds reverb (0..100) in place.
    static void addSpace (Audio& a, double sr, double amount, float decay)
    {
        if (amount <= 0.5) return;
        auto verb = kord::createInstance ("reverb");
        auto* k = dynamic_cast<kord::KordProcessor*> (verb.get());
        if (k == nullptr) return;
        using kord::dyn::put;
        put (*k, "size", 65); put (*k, "decay", decay); put (*k, "predelay", 8); put (*k, "damp", 35); put (*k, "width", 100);
        put (*k, "lowcut", 220); put (*k, "highcut", 9000); put (*k, "mod", 20); put (*k, "mix", 100);
        verb->setPlayConfigDetails (2, 2, sr, 512);
        verb->prepareToPlay (sr, 512);
        MidiBuffer midi;
        Audio b (2, 512);
        auto dryPeak = a.getMagnitude (0, a.getNumSamples());
        Audio wet; wet.makeCopyOf (a);
        for (int at = 0; at < wet.getNumSamples(); at += 512)
        {
            auto n = jmin (512, wet.getNumSamples() - at);
            b.clear();
            for (int c = 0; c < 2; ++c) b.copyFrom (c, 0, wet, c, at, n);
            verb->processBlock (b, midi);
            for (int c = 0; c < 2; ++c) wet.copyFrom (c, at, b, c, 0, n);
        }
        verb->releaseResources();
        peakTo (wet, dryPeak);
        auto m = (float) amount * 0.01f;
        a.applyGain (1.0f - 0.5f * m);
        for (int c = 0; c < 2; ++c) a.addFrom (c, 0, wet, c, 0, a.getNumSamples(), m * 0.8f);
    }

    // A cloud of overlapping grains: holds a word for any length, at any speed.
    template <typename Rate>
    static Audio grainCloud (const Audio& vocal, double sr, int start, int length, int total, double grainMs, Rate&& rateAt, int64 seed)
    {
        Audio out (2, total);
        out.clear();
        Random r (seed);
        auto grain = jmax (64, (int) (grainMs * 0.001 * sr)), hop = jmax (16, grain / 4);
        for (int at = -grain; at < total; at += hop)
        {
            auto p = jlimit (0.0, 1.0, (double) at / total);
            auto rate = rateAt (p);
            for (int c = 0; c < 2; ++c)
            {
                auto room = jmax (0.0, length - grain * rate);
                auto from = start + jlimit (0.0, room, room * (0.35 + 0.3 * p) + (r.nextDouble() - 0.5) * 0.35 * grain);
                auto shift = r.nextInt (jmax (1, hop / 2));
                for (int i = 0; i < grain; ++i)
                {
                    auto n = at + shift + i;
                    if (n < 0 || n >= total) continue;
                    auto w = 0.5f - 0.5f * std::cos (MathConstants<float>::twoPi * (float) i / (float) grain);
                    out.addSample (c, n, cubicAt (vocal, c, from + i * rate) * w * 0.5f);
                }
            }
        }
        return out;
    }

    static int nearestInKey (float midi, int root, bool minor)
    {
        if (root < 0) return roundToInt (midi);
        static const bool major[] = { true, false, true, false, true, true, false, true, false, true, false, true },
                          minr[]  = { true, false, true, true, false, true, false, true, true, false, true, false };
        int best = roundToInt (midi); float dist = 99;
        for (int n = (int) midi - 3; n <= (int) midi + 4; ++n)
            if ((minor ? minr : major)[((n - root) % 12 + 12) % 12])
                if (auto d = std::abs ((float) n - midi); d < dist) { dist = d; best = n; }
        return best;
    }

    static float medianPitch (const Audio& a, double sr)
    {
        if (a.getNumSamples() < (int) (0.05 * sr)) return 0;
        auto an = pitch::analyse (audiohelp::toMono (a), sr);
        std::vector<float> v;
        for (auto m : an.midi) if (m > 0) v.push_back (m);
        return v.size() < 3 ? 0.0f : audiohelp::percentile (v, 0.5f);
    }

    static double secondsFor (const Tool& t, const Values& v, const char* id, const Input& in)
    {
        auto beats = beatsOf (chosen (t, v, id));
        auto left = (in.vocal.getNumSamples() - in.start) / in.sr;
        return String (id) == "part" ? (beats > 0 ? jmin (left, beats * 60.0 / in.bpm) : left) : beats * 60.0 / in.bpm;
    }

    //==============================================================================
    int lastWord (const Audio& a, double sr)
    {
        auto rms = audiohelp::frameRms (audiohelp::toMono (a), sr, 0.01);
        auto loud = audiohelp::percentile (rms, 0.95f);
        if (loud < 1.0e-5f) return 0;
        auto gate = jmax (loud * 0.1f, 1.0e-4f);
        auto i = (int) rms.size() - 1;
        while (i > 0 && rms[(size_t) i] <= gate) --i;          // the end of the last word
        int quiet = 0, first = i;
        for (; i >= 0 && quiet < 6; --i)                       // back to a 60 ms gap
        {
            if (rms[(size_t) i] > gate) { first = i; quiet = 0; } else ++quiet;
            if (first < (int) rms.size() && ((int) rms.size() - first) > 120 && quiet == 0 && i > 0 && rms[(size_t) i] < loud * 0.25f) break;   // no clear gap: a dip will do
        }
        return jmax (0, (int) ((first * 0.01 - 0.005) * sr));
    }

    int defaultStart (SpecialTool k, const Audio& a, double sr, double bpm)
    {
        if (k == SpecialTool::delayThrow) return lastWord (a, sr);
        if (k == SpecialTool::tapeStop)
        {
            // Slowing down needs sound to slow down: end with the last word.
            auto rms = audiohelp::frameRms (audiohelp::toMono (a), sr, 0.01);
            auto gate = jmax (audiohelp::percentile (rms, 0.95f) * 0.1f, 1.0e-4f);
            auto i = (int) rms.size() - 1;
            while (i > 0 && rms[(size_t) i] <= gate) --i;
            return jmax (0, (int) ((i * 0.01 - 0.55 * 60.0 / bpm) * sr));
        }
        return firstSound (a, sr);
    }

    double sourceSeconds (SpecialTool k, const Values& v, double bpm)
    {
        auto& t = toolFor (k);
        auto beat = 60.0 / bpm;
        switch (k)
        {
            case SpecialTool::stutter:  return beatsOf (chosen (t, v, "slice")) * beat;
            case SpecialTool::tapeStop: return beatsOf (chosen (t, v, "len")) * beat;
            case SpecialTool::freeze:   return 0.4;
            case SpecialTool::chops: case SpecialTool::formant: case SpecialTool::lofi:
            {
                auto b = beatsOf (chosen (t, v, "part"));
                return b > 0 ? b * beat : 1.0e6;
            }
            default: return get (v, "word", 400) * 0.001;
        }
    }

    //==============================================================================
    static Audio tapeStop (const Input& in, const Values& v, double seconds)
    {
        auto total = jmax (64, roundToInt (seconds * in.sr));
        Audio out (2, total);
        auto c = jlimit (0.3, 4.0, get (v, "curve", 1));
        auto up = get (v, "mode") > 0.5;
        auto wow = get (v, "wow") * 0.01, len = (double) total;
        for (int i = 0; i < total; ++i)
        {
            auto x = i / len;
            // Position is the speed added up, so a stop starts, and a spin-up ends, exactly where the vocal is.
            auto pos = up ? len - len / (c + 1) * (1.0 - std::pow (x, c + 1)) : len / (c + 1) * (1.0 - std::pow (1.0 - x, c + 1));
            pos += wow * 0.0016 * in.sr * std::sin (MathConstants<double>::twoPi * 5.5 * i / in.sr) * std::sin (MathConstants<double>::pi * x);
            auto speed = up ? std::pow (x, c) : std::pow (1.0 - x, c);
            auto g = (float) jmin (1.0, speed * 7.0);
            for (int ch = 0; ch < 2; ++ch) out.setSample (ch, i, cubicAt (in.vocal, ch, in.start + pos) * g);
        }
        if (auto dull = get (v, "tone") * 0.01; dull > 0.01)
            movingFilter (out, in.sr, dsp::StateVariableTPTFilterType::lowpass, [&] (double x)
            { auto s = up ? std::pow (x, c) : std::pow (1.0 - x, c); return 19000.0 * std::pow (400.0 / 19000.0, dull * (1.0 - s)); });
        if (auto grit = (float) get (v, "grit") * 0.01f; grit > 0.01f)
        {
            auto d = 1.0f + grit * 7.0f;
            for (int ch = 0; ch < 2; ++ch) for (int i = 0; i < total; ++i) out.setSample (ch, i, std::tanh (out.getSample (ch, i) * d) / std::pow (d, 0.75f));
        }
        fadeEnds (out, up ? (int) (0.005 * in.sr) : 24, up ? 24 : (int) (0.01 * in.sr));
        return out;
    }

    static Audio delayThrow (const Input& in, const Values& v, double gap)
    {
        auto word = cut (in.vocal, in.start, (int) (get (v, "word", 380) * 0.001 * in.sr));
        fadeEnds (word, (int) (0.004 * in.sr), (int) (0.04 * in.sr));
        auto n = jlimit (1, 12, roundToInt (get (v, "repeats", 5)));
        auto space = get (v, "space");
        Audio out (2, roundToInt (gap * (n - 1) * in.sr) + word.getNumSamples() + (int) ((space > 0.5 ? 2.0 : 0.05) * in.sr));
        out.clear();
        auto keep = 1.0f - (float) get (v, "fade", 30) * 0.01f, pan = (float) get (v, "width") * 0.01f;
        auto dark = get (v, "dark") * 0.01, thin = get (v, "thin") * 0.01;
        float g = 1;
        for (int k = 0; k < n; ++k)
        {
            if (dark > 0.01) lowPass (word, in.sr, (float) (18000.0 * std::pow (1800.0 / 18000.0, dark * jmin (1.0, (k + 1) / 5.0))));
            if (thin > 0.01) highPass (word, in.sr, (float) (60.0 * std::pow (900.0 / 60.0, thin * jmin (1.0, (k + 1) / 5.0))));
            auto at = roundToInt (gap * k * in.sr);
            auto side = k % 2 == 0 ? -pan : pan;
            for (int c = 0; c < 2; ++c)
                out.addFrom (c, at, word, c, 0, jmin (word.getNumSamples(), out.getNumSamples() - at), g * (c == 0 ? jmin (1.0f, 1.0f - side) : jmin (1.0f, 1.0f + side)));
            g *= keep;
        }
        addSpace (out, in.sr, space, 2.2f);
        fadeEnds (out, 0, (int) (0.04 * in.sr));
        return out;
    }

    static Audio rise (const Input& in, const Values& v, double seconds, bool down)
    {
        auto total = jmax (256, roundToInt (seconds * in.sr));
        auto length = (int) (get (v, "word", 350) * 0.001 * in.sr);
        auto st = get (v, down ? "fall" : "rise", 12);
        auto out = grainCloud (in.vocal, in.sr, in.start, length, total, get (v, "grain", 110),
                               [&] (double p) { return std::pow (2.0, (down ? -st * std::pow (p, 0.55) : st * std::pow (p, 1.3)) / 12.0); }, 11);
        peakTo (out, 0.6f);
        Random r (5);
        if (! down)
            if (auto air = (float) get (v, "air") * 0.01f; air > 0.01f)
            {
                Audio noise (2, total);
                for (int c = 0; c < 2; ++c) for (int i = 0; i < total; ++i) noise.setSample (c, i, (r.nextFloat() * 2 - 1) * 0.35f * air);
                movingFilter (noise, in.sr, dsp::StateVariableTPTFilterType::bandpass, [] (double p) { return 600.0 * std::pow (12.0, p); });
                for (int c = 0; c < 2; ++c) out.addFrom (c, 0, noise, c, 0, total);
            }
        if (auto sweep = get (v, "sweep") * 0.01; sweep > 0.01)
            movingFilter (out, in.sr, dsp::StateVariableTPTFilterType::lowpass, [&] (double p) { return 18000.0 * std::pow (220.0 / 18000.0, sweep * (down ? std::pow (p, 0.6) : 1.0 - p)); });
        for (int i = 0; i < total; ++i)
        {
            auto p = (float) i / (float) total;
            auto g = down ? std::exp (-2.6f * p) * (1.0f - p) : 0.06f + 0.94f * std::pow (p, 1.6f);
            for (int c = 0; c < 2; ++c) out.setSample (c, i, out.getSample (c, i) * g);
        }
        if (down)
            if (auto boom = (float) get (v, "boom") * 0.01f; boom > 0.01f)
            {
                double phase = 0;
                for (int i = 0; i < total; ++i)
                {
                    auto t = i / in.sr;
                    phase += (40.0 + 95.0 * std::exp (-t * 14.0)) / in.sr;
                    auto s = (float) (std::sin (MathConstants<double>::twoPi * phase) * std::exp (-t * 2.4) * jmin (1.0, t * 400.0)) * 0.75f * boom;
                    out.addSample (0, i, s); out.addSample (1, i, s);
                }
            }
        addSpace (out, in.sr, get (v, "space"), down ? 3.5f : 2.5f);
        peakTo (out, 0.8f);
        fadeEnds (out, down ? 32 : (int) (0.02 * in.sr), down ? (int) (0.15 * in.sr) : (int) (0.006 * in.sr));
        return out;
    }

    // Moves the voice's resonances without the notes: each spectrum's smooth outline is stretched, its partials stay.
    static void warpFormants (Audio& a, double sr, double semitones)
    {
        if (std::abs (semitones) < 0.05) return;
        const int order = sr > 60000 ? 12 : 11, size = 1 << order, hop = size / 4;
        dsp::FFT fft (order);
        auto ratio = std::pow (2.0, semitones / 12.0);
        auto lifter = jlimit (8, size / 4, (int) (0.0021 * sr));
        std::vector<float> window ((size_t) size);
        for (int i = 0; i < size; ++i) window[(size_t) i] = std::sqrt (0.5f - 0.5f * std::cos (MathConstants<float>::twoPi * (float) i / (float) size));
        using Cx = dsp::Complex<float>;
        std::vector<Cx> time ((size_t) size), spec ((size_t) size), logs ((size_t) size), cep ((size_t) size);
        std::vector<float> env ((size_t) size / 2 + 1);
        for (int c = 0; c < a.getNumChannels(); ++c)
        {
            std::vector<float> out ((size_t) (a.getNumSamples() + size * 2), 0.0f);
            for (int at = -size + hop; at < a.getNumSamples(); at += hop)
            {
                for (int i = 0; i < size; ++i) time[(size_t) i] = { sampleAt (a, c, at + i) * window[(size_t) i], 0.0f };
                fft.perform (time.data(), spec.data(), false);
                for (int i = 0; i < size; ++i) logs[(size_t) i] = { std::log (std::abs (spec[(size_t) i]) + 1.0e-6f), 0.0f };
                fft.perform (logs.data(), cep.data(), true);
                for (int i = 0; i < size; ++i)
                {
                    auto q = jmin (i, size - i);
                    cep[(size_t) i] = { q < lifter ? cep[(size_t) i].real() * (0.5f + 0.5f * std::cos (MathConstants<float>::pi * (float) q / (float) lifter)) : 0.0f, 0.0f };
                }
                fft.perform (cep.data(), logs.data(), false);
                for (int i = 0; i <= size / 2; ++i) env[(size_t) i] = logs[(size_t) i].real();
                for (int i = 0; i <= size / 2; ++i)
                {
                    auto src = jmin ((double) size / 2, i / ratio);
                    auto i0 = (int) src; auto f = (float) (src - i0);
                    auto wanted = env[(size_t) i0] + f * (env[(size_t) jmin (size / 2, i0 + 1)] - env[(size_t) i0]);
                    auto g = std::exp (jlimit (-4.0f, 3.0f, wanted - env[(size_t) i]));
                    spec[(size_t) i] *= g;
                    if (i > 0 && i < size / 2) spec[(size_t) (size - i)] = std::conj (spec[(size_t) i]);
                }
                fft.perform (spec.data(), time.data(), true);
                for (int i = 0; i < size; ++i)
                    if (auto n = at + i; n >= 0) out[(size_t) n] += time[(size_t) i].real() * window[(size_t) i] * 0.5f;
            }
            for (int i = 0; i < a.getNumSamples(); ++i) a.setSample (c, i, out[(size_t) i]);
        }
    }

    static Audio formant (const Input& in, const Values& v, double seconds)
    {
        auto src = cut (in.vocal, in.start, roundToInt (seconds * in.sr));
        auto before = src.getRMSLevel (0, 0, src.getNumSamples());
        auto mono = audiohelp::toMono (src);
        if (auto st = (float) get (v, "pitch"); std::abs (st) > 0.05f)
        {
            auto an = pitch::analyse (mono, in.sr);
            auto notes = pitch::segment (an);
            for (auto& n : notes) n.shift = st;
            mono = pitch::render (mono, an, pitch::targetCurve (an, notes));
        }
        warpFormants (mono, in.sr, get (v, "voice"));
        Audio out (2, src.getNumSamples());
        // Width: the sides hear it a few milliseconds apart
        auto late = (int) (get (v, "width") * 0.01 * 0.014 * in.sr);
        for (int i = 0; i < out.getNumSamples(); ++i) { out.setSample (0, i, sampleAt (mono, 0, i)); out.setSample (1, i, sampleAt (mono, 0, i - late)); }
        if (auto now = out.getRMSLevel (0, 0, out.getNumSamples()); now > 1.0e-6f) out.applyGain (jlimit (0.2f, 5.0f, before / now));
        if (auto p = out.getMagnitude (0, out.getNumSamples()); p > 0.98f) out.applyGain (0.98f / p);
        fadeEnds (out, (int) (0.003 * in.sr), (int) (0.006 * in.sr));
        return out;
    }

    static Audio freeze (const Input& in, const Values& v, double seconds)
    {
        auto& t = toolFor (SpecialTool::freeze);
        auto total = jmax (4096, roundToInt (seconds * in.sr));
        // The steadiest loud moment near the mark: the vowel, not the consonant in front of it
        auto search = cut (in.vocal, in.start, (int) (0.45 * in.sr));
        auto rms = audiohelp::frameRms (audiohelp::toMono (search), in.sr, 0.02);
        size_t best = 0; float top = 0;
        for (size_t i = 0; i + 2 < rms.size(); ++i) if (auto e = rms[i] + rms[i + 1] + rms[i + 2]; e > top) { top = e; best = i; }
        auto centre = in.start + (int) (((double) best + 1.5) * 0.02 * in.sr);
        auto sung = medianPitch (cut (in.vocal, centre - (int) (0.12 * in.sr), (int) (0.24 * in.sr)), in.sr);

        auto root = sung > 0 ? (float) nearestInKey (sung, in.keyRoot, in.minor) : 60.0f;
        auto tune = sung > 0 ? root - sung : 0.0f;
        std::vector<std::pair<float, float>> notes { { tune, 1.0f } };   // semitones, gain
        auto step = [&] (int s) { return SessionController::diatonicShift (root, in.keyRoot, in.minor, s); };
        switch (roundToInt (get (v, "chord", 3)))
        {
            case 1: notes.push_back ({ tune - 12, 0.7f }); notes.push_back ({ tune + 12, 0.45f }); break;
            case 2: notes.push_back ({ tune + step (4), 0.7f }); notes.push_back ({ tune - 12, 0.5f }); break;
            case 3: notes.push_back ({ tune + step (2), 0.7f }); notes.push_back ({ tune + step (4), 0.7f }); notes.push_back ({ tune - 12, 0.5f }); break;
            default: break;
        }
        ignoreUnused (t);

        // One frozen spectrum per note, played with ever-changing phases: smooth, without a loop you can hear.
        constexpr int order = 14, size = 1 << order, hop = size / 4;
        dsp::FFT fft (order);
        using Cx = dsp::Complex<float>;
        std::vector<Cx> a ((size_t) size), b ((size_t) size);
        std::vector<float> mag ((size_t) size / 2 + 1, 0.0f);
        auto grain = jlimit (256, size, (int) (get (v, "grain", 160) * 0.001 * in.sr));
        for (auto& [st, gain] : notes)
        {
            auto rate = std::pow (2.0, st / 12.0);
            for (int i = 0; i < size; ++i)
            {
                auto w = i < grain ? 0.5f - 0.5f * std::cos (MathConstants<float>::twoPi * (float) i / (float) grain) : 0.0f;
                a[(size_t) i] = { w > 0 ? 0.5f * (cubicAt (in.vocal, 0, centre + (i - grain / 2) * rate) + cubicAt (in.vocal, 1, centre + (i - grain / 2) * rate)) * w : 0.0f, 0.0f };
            }
            fft.perform (a.data(), b.data(), false);
            for (int i = 0; i <= size / 2; ++i) mag[(size_t) i] += std::abs (b[(size_t) i]) * gain;
        }
        Audio out (2, total);
        out.clear();
        Random r (21);
        auto width = (float) get (v, "width", 90) * 0.01f;
        std::vector<float> phase ((size_t) size / 2 + 1);
        for (int at = -size; at < total; at += hop)
        {
            for (auto& p : phase) p = r.nextFloat() * MathConstants<float>::twoPi;
            for (int c = 0; c < 2; ++c)
            {
                std::fill (a.begin(), a.end(), Cx());
                for (int i = 1; i < size / 2; ++i)
                {
                    auto p = phase[(size_t) i] + (c == 1 ? width * r.nextFloat() * MathConstants<float>::twoPi : 0.0f);
                    a[(size_t) i] = std::polar (mag[(size_t) i], p);
                    a[(size_t) (size - i)] = std::conj (a[(size_t) i]);
                }
                fft.perform (a.data(), b.data(), true);
                for (int i = 0; i < size; ++i)
                    if (auto n = at + i; n >= 0 && n < total)
                        out.addSample (c, n, b[(size_t) i].real() * (0.5f - 0.5f * std::cos (MathConstants<float>::twoPi * (float) i / (float) size)));
            }
        }
        peakTo (out, 0.8f);
        highPass (out, in.sr, 90.0f);
        lowPass (out, in.sr, (float) get (v, "tone", 4500));
        addSpace (out, in.sr, get (v, "space"), 4.0f);
        peakTo (out, 0.8f);
        fadeEnds (out, (int) (total * jlimit (0.005, 0.5, get (v, "attack", 25) * 0.01)), (int) (total * 0.22));
        return out;
    }

    static Audio lofi (const Input& in, const Values& v, double seconds)
    {
        auto dry = cut (in.vocal, in.start, roundToInt (seconds * in.sr));
        auto n = dry.getNumSamples();
        auto before = dry.getRMSLevel (0, 0, n);
        Audio wet; wet.makeCopyOf (dry);
        for (int i = 0; i < n; ++i) { auto m = 0.5f * (wet.getSample (0, i) + wet.getSample (1, i)); wet.setSample (0, i, m); wet.setSample (1, i, m); }
        auto style = roundToInt (get (v, "style"));
        auto twice = [&] (float lo, float hi) { for (int k = 0; k < 2; ++k) { highPass (wet, in.sr, lo); lowPass (wet, in.sr, hi); } };
        auto drive = (float) get (v, "drive", 35) * 0.01f;
        auto overload = [&] (float amount)
        {
            peakTo (wet, 0.8f);
            auto d = 1.0f + amount * 14.0f;
            for (int c = 0; c < 2; ++c) for (int i = 0; i < n; ++i) wet.setSample (c, i, std::tanh (wet.getSample (c, i) * d + 0.12f * amount) - std::tanh (0.12f * amount));
        };
        auto bend = [&] (double depthMs, double rate)   // slow vibrato
        {
            Audio from; from.makeCopyOf (wet);
            for (int i = 0; i < n; ++i)
            {
                auto late = depthMs * 0.001 * in.sr * (1.0 + std::sin (MathConstants<double>::twoPi * rate * i / in.sr));
                for (int c = 0; c < 2; ++c) wet.setSample (c, i, cubicAt (from, c, i - late));
            }
        };
        switch (style)
        {
            case 1:  twice (220, 4200); overload (drive * 0.7f); bend (0.35, 0.7); lowPass (wet, in.sr, 5200); break;                                   // radio
            case 2:  twice (550, 3800); overload (0.25f + drive); movingFilter (wet, in.sr, dsp::StateVariableTPTFilterType::highpass, [] (double) { return 480.0; });
                     for (int c = 0; c < 2; ++c) for (int i = n; --i >= 0;) wet.addSample (c, i, 0.3f * sampleAt (wet, c, i - (int) (0.085 * in.sr))); break;     // megaphone, off a building
            case 3:  overload (drive * 0.3f); twice (60, 480); addSpace (wet, in.sr, 45, 0.7f); break;                                                   // wall
            case 4:  overload (drive * 0.3f); highPass (wet, in.sr, 90); for (int k = 0; k < 2; ++k)
                         movingFilter (wet, in.sr, dsp::StateVariableTPTFilterType::lowpass, [&] (double p) { return 620.0 + 260.0 * std::sin (p * seconds * 4.3); });
                     bend (1.6, 1.1); addSpace (wet, in.sr, 35, 1.8f); break;                                                                            // under water
            default: twice (330, 3300); overload (drive); lowPass (wet, in.sr, 3600); break;                                                             // phone
        }
        if (auto now = wet.getRMSLevel (0, 0, n); now > 1.0e-6f) wet.applyGain (jlimit (0.05f, 8.0f, before / now));
        if (auto noise = (float) get (v, "noise") * 0.01f; noise > 0.01f && before > 1.0e-5f)
        {
            Random r (3);
            Audio hiss (2, n);
            float crack = 0;
            for (int i = 0; i < n; ++i)
            {
                if (style <= 1 && r.nextFloat() < 0.0006f * noise) crack = (r.nextFloat() - 0.5f) * 6.0f;
                crack *= 0.86f;
                auto s = (r.nextFloat() * 2 - 1) + crack;
                hiss.setSample (0, i, s); hiss.setSample (1, i, s);
            }
            if (style == 3 || style == 4) lowPass (hiss, in.sr, 700); else { highPass (hiss, in.sr, 500); lowPass (hiss, in.sr, 4500); }
            for (int c = 0; c < 2; ++c) wet.addFrom (c, 0, hiss, c, 0, n, before * noise * 0.5f);
        }
        auto m = (float) get (v, "amount", 100) * 0.01f;
        dry.applyGain (1.0f - m);
        for (int c = 0; c < 2; ++c) dry.addFrom (c, 0, wet, c, 0, n, m);
        if (auto p = dry.getMagnitude (0, n); p > 0.98f) dry.applyGain (0.98f / p);
        fadeEnds (dry, (int) (0.003 * in.sr), (int) (0.006 * in.sr));
        return dry;
    }

    //==============================================================================
    std::vector<Range<int>> chopSlices (const Input& in, const Values& v)
    {
        auto& t = toolFor (SpecialTool::chops);
        auto length = jmax (numPads * 64, roundToInt (secondsFor (t, v, "part", in) * in.sr));
        std::vector<int> cuts;
        if (get (v, "cut") < 0.5)
        {
            auto rms = audiohelp::frameRms (audiohelp::toMono (cut (in.vocal, in.start, length)), in.sr, 0.01);
            auto loud = jmax (1.0e-5f, audiohelp::percentile (rms, 0.95f));
            // How much louder than the 60 ms before: a syllable starting. The strongest eight, at least 90 ms apart.
            std::vector<std::pair<float, int>> onsets;
            for (int i = 0; i < (int) rms.size(); ++i)
            {
                float before = i == 0 ? 0.0f : 1.0e9f;
                for (int k = jmax (0, i - 6); k < i; ++k) before = jmin (before, rms[(size_t) k]);
                if (auto jump = rms[(size_t) i] - before; jump > loud * 0.18f) onsets.push_back ({ jump, i });
            }
            std::sort (onsets.begin(), onsets.end(), [] (auto& a, auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
            std::vector<int> frames;
            for (auto& [jump, i] : onsets)
            {
                if ((int) frames.size() == numPads) break;
                if (std::none_of (frames.begin(), frames.end(), [i = i] (int f) { return std::abs (f - i) < 9; })) frames.push_back (i);
            }
            std::sort (frames.begin(), frames.end());
            for (auto f : frames) cuts.push_back (jmax (0, (int) ((f * 0.01 - 0.02) * in.sr)));
        }
        if (cuts.empty()) for (int i = 0; i < numPads; ++i) cuts.push_back ((int) ((int64) length * i / numPads));
        std::vector<Range<int>> out;
        for (size_t i = 0; i < cuts.size(); ++i) out.push_back ({ cuts[i], i + 1 < cuts.size() ? cuts[i + 1] : length });
        while ((int) out.size() < numPads)   // fewer syllables than pads: halve the longest
        {
            auto longest = std::max_element (out.begin(), out.end(), [] (auto& a, auto& b) { return a.getLength() < b.getLength(); });
            auto r = *longest; auto mid = r.getStart() + r.getLength() / 2;
            *longest = { r.getStart(), mid };
            out.insert (std::next (longest), { mid, r.getEnd() });
        }
        for (auto& r : out) r += in.start;
        return out;
    }

    std::vector<Audio> chopVoices (const Input& in, const Values& v)
    {
        std::vector<Audio> pads;
        int i = 0;
        for (auto& r : chopSlices (in, v))
        {
            auto length = jmin (r.getLength(), (int) (1.5 * in.sr));
            auto st = (float) (get (v, "pitch") + get (v, padPitchId (i).toRawUTF8()));
            if (get (v, "key", 1) > 0.5)
                if (auto sung = medianPitch (cut (in.vocal, r.getStart(), length), in.sr); sung > 0)
                    st = (float) nearestInKey (sung + st, in.keyRoot, in.minor) - sung;
            auto rate = std::pow (2.0, st / 12.0);
            Audio pad (2, jmax (64, (int) (length / rate * jlimit (0.1, 1.0, get (v, "gate", 100) * 0.01))));
            for (int c = 0; c < 2; ++c) for (int k = 0; k < pad.getNumSamples(); ++k) pad.setSample (c, k, cubicAt (in.vocal, c, r.getStart() + k * rate));
            fadeEnds (pad, (int) (0.002 * in.sr), (int) (0.012 * in.sr));
            pads.push_back (std::move (pad));
            ++i;
        }
        return pads;
    }

    Audio chopPattern (const std::vector<Audio>& pads, const Values& v, double sr, double bpm)
    {
        auto steps = chopSteps (v);
        auto step = 60.0 / bpm / 4.0 * sr;
        Audio out (2, jmax (1, roundToInt (step * steps)));
        out.clear();
        auto swing = get (v, "swing") * 0.01 * 0.33;
        auto when = [&] (int s) { return roundToInt ((s + (s % 2 == 1 ? swing : 0.0)) * step); };
        auto any = [&] (int s) { for (int p = 0; p < (int) pads.size(); ++p) if (stepOn (v, p, s)) return true; return false; };
        for (int s = 0; s < steps; ++s)
        {
            if (! any (s)) continue;
            auto at = when (s), until = out.getNumSamples();
            for (int n = s + 1; n < steps; ++n) if (any (n)) { until = when (n); break; }   // the next chop cuts this one off
            for (int p = 0; p < (int) pads.size(); ++p)
            {
                if (! stepOn (v, p, s)) continue;
                auto& pad = pads[(size_t) p];
                auto n = jmin (pad.getNumSamples(), until - at), fade = jmin (n / 2, (int) (0.005 * sr));
                for (int c = 0; c < 2 && n > 0; ++c)
                {
                    out.addFrom (c, at, pad, c, 0, n - fade);
                    out.addFromWithRamp (c, at + n - fade, pad.getReadPointer (c, n - fade), fade, 1.0f, 0.0f);
                }
            }
        }
        addSpace (out, sr, get (v, "space"), 1.6f);
        out.applyGain (Decibels::decibelsToGain ((float) get (v, "level")));
        return out;
    }

    //==============================================================================
    Result render (SpecialTool k, const Input& given, const Values& v)
    {
        auto& t = toolFor (k);
        auto in = given;
        in.bpm = jlimit (20.0, 400.0, in.bpm);
        in.start = jlimit (0, jmax (0, in.vocal.getNumSamples() - 1), in.start);
        auto f = [&] (const char* id) { return (float) get (v, id); };
        Result r;
        if (in.vocal.getNumSamples() == 0 || in.sr <= 0) { r.audio.setSize (2, 1); r.audio.clear(); return r; }
        auto len = secondsFor (t, v, "len", in);
        auto levelled = false;
        switch (k)
        {
            case SpecialTool::reverseReverb:
                r.audio = reverseReverb (in.vocal, in.sr, in.start, len, { f ("decay"), f ("size"), f ("tone"), f ("lowCut"), f ("width"), f ("word"), f ("voice"), f ("level") });
                r.offset = -len; levelled = true; break;
            case SpecialTool::stutter:
                r.audio = stutter (in.vocal, in.sr, in.start, len, in.bpm,
                                   { beatsOf (chosen (t, v, "slice")), roundToInt (get (v, "speed")), f ("gate"), f ("pitch"), f ("build"), f ("sweep"), get (v, "flip") > 0.5, f ("level") });
                r.instead = get (v, "where") > 0.5; r.offset = r.instead ? 0 : -len; levelled = true; break;
            case SpecialTool::tapeStop:   r.audio = tapeStop (in, v, len); r.instead = true; break;
            case SpecialTool::delayThrow: { auto gap = beatsOf (chosen (t, v, "time")) * 60.0 / in.bpm; r.audio = delayThrow (in, v, gap); r.offset = gap; break; }
            case SpecialTool::riser:      r.audio = rise (in, v, len, false); r.offset = -len; break;
            case SpecialTool::impact:     r.audio = rise (in, v, len, true); break;
            case SpecialTool::chops:      r.audio = chopPattern (chopVoices (in, v), v, in.sr, in.bpm); levelled = true; break;
            case SpecialTool::formant:    r.audio = formant (in, v, secondsFor (t, v, "part", in)); r.instead = get (v, "where") > 0.5; break;
            case SpecialTool::freeze:     r.audio = freeze (in, v, len); break;
            case SpecialTool::lofi:       r.audio = lofi (in, v, secondsFor (t, v, "part", in)); r.instead = get (v, "where", 1) > 0.5; break;
        }
        if (! levelled) r.audio.applyGain (Decibels::decibelsToGain (f ("level")));
        return r;
    }
}
