#pragma once

#include "KordPlugin.h"
#include "Biquad.h"

// Small helpers the KORD plugins share: parameter makers, smoothing, a compressor core,
// a Linkwitz-Riley crossover, and the host tempo.
namespace kord
{
    using namespace juce;
    using kord::dsp::Shape;

    //==========================================================================
    // Helpers shared by the plugins.
    namespace dyn
    {
        inline void addFloat (KordProcessor::Layout& l, const char* id, const char* name, float lo, float hi, float def,
                              const char* unit, float centre = 0.0f, float step = 0.01f)
        {
            NormalisableRange<float> r (lo, hi, step);
            if (centre > lo && centre < hi) r.setSkewForCentre (centre);
            l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, r, def, AudioParameterFloatAttributes().withLabel (unit)));
        }
        inline void addChoice (KordProcessor::Layout& l, const char* id, const char* name, StringArray items, int def)
        {
            l.add (std::make_unique<AudioParameterChoice> (ParameterID { id, 1 }, name, items, def));
        }
        inline void addBool (KordProcessor::Layout& l, const char* id, const char* name, bool def)
        {
            l.add (std::make_unique<AudioParameterBool> (ParameterID { id, 1 }, name, def));
        }
        inline void put (KordProcessor& p, const char* id, float v)
        {
            if (auto* x = p.param (id)) x->setValueNotifyingHost (x->convertTo0to1 (v));
        }

        // Gain reduction (dB, >= 0) of a soft-knee compressor for an input level in dB.
        inline float reduction (float x, float thr, float ratio, float knee)
        {
            auto over = x - thr;
            if (knee > 0.01f && 2.0f * std::abs (over) <= knee)
            {
                auto t = over + knee * 0.5f;
                return (1.0f - 1.0f / ratio) * t * t / (2.0f * knee);
            }
            return over > 0 ? over * (1.0f - 1.0f / ratio) : 0.0f;
        }

        inline float coef (double ms, double sr)   { return (float) (1.0 - std::exp (-1.0 / (jmax (0.01, ms) * 0.001 * sr))); }

        // A linked-stereo feed-forward compressor in the dB domain, with three characters.
        struct Compressor
        {
            enum Character { clean, punch, smooth };
            double sr = 48000;
            float g = 0;        // smoothed gain reduction, dB
            float slow = 0;     // second envelope for auto release
            float rms = 0;
            dsp::Biquad scL, scR;
            float scHz = 0;

            void reset()        { g = slow = rms = 0; scL.reset(); scR.reset(); }

            void setSidechainHpf (float hz)
            {
                if (std::abs (hz - scHz) < 0.5f) return;
                scHz = hz;
                if (hz > 10.0f) scL.c = scR.c = dsp::make (Shape::lowCut, hz, 0, 0.707, sr);
            }

            // Returns the gain (linear) to apply to this sample.
            inline float process (float l, float r, float thr, float ratio, float knee, float attMs, float relMs, int character, bool autoRelease)
            {
                if (scHz > 10.0f) { l = scL.process (l); r = scR.process (r); }
                auto peak = jmax (std::abs (l), std::abs (r));
                float level;
                if (character == smooth)
                {
                    rms += coef (10.0, sr) * (peak * peak - rms);
                    level = Decibels::gainToDecibels (std::sqrt (jmax (0.0f, rms)), -120.0f) + 3.0f;
                }
                else
                    level = Decibels::gainToDecibels (peak, -120.0f);

                auto target = reduction (level, thr, ratio, knee);
                auto att = attMs * (character == punch ? 1.6f : 1.0f);
                auto rel = relMs * (character == punch ? 0.6f : 1.0f);
                if (character == smooth)
                    rel *= 1.0f + g / 8.0f;   // program dependent: deeper compression lets go more slowly, like an opto

                if (autoRelease)
                {
                    // Two releases: fast for transients, slow for sustained compression; the larger wins.
                    auto fast = target > g ? g + coef (att, sr) * (target - g) : g + coef (100.0, sr) * (target - g);
                    slow = target > slow ? slow + coef (att * 4.0f, sr) * (target - slow) : slow + coef (1400.0, sr) * (target - slow);
                    g = jmax (fast, slow * 0.9f);
                }
                else
                    g += (target > g ? coef (att, sr) : coef (rel, sr)) * (target - g);

                return Decibels::decibelsToGain (-g);
            }
        };

        // Linkwitz-Riley 4th order crossover: low + high sums back to flat.
        struct Crossover
        {
            dsp::Biquad lp[2][2], hp[2][2];
            float hz = 0;
            void set (float f, double sr)
            {
                if (std::abs (f - hz) < 0.5f) return;
                hz = f;
                for (int c = 0; c < 2; ++c)
                    for (int s = 0; s < 2; ++s)
                    {
                        lp[c][s].c = dsp::make (Shape::highCut, f, 0, 0.70710678, sr);
                        hp[c][s].c = dsp::make (Shape::lowCut, f, 0, 0.70710678, sr);
                    }
            }
            void reset()   { for (auto& c : lp) for (auto& f : c) f.reset(); for (auto& c : hp) for (auto& f : c) f.reset(); }
            inline void split (int ch, float x, float& low, float& high)
            {
                low = lp[ch][1].process (lp[ch][0].process (x));
                high = hp[ch][1].process (hp[ch][0].process (x));
            }
        };
    }


    namespace dyn
    {
        // The host's tempo, or 120 when there's no playhead (previews, tests).
        inline double hostBpm (AudioProcessor& p)
        {
            if (auto* ph = p.getPlayHead())
                if (auto pos = ph->getPosition())
                    if (auto bpm = pos->getBpm()) return jlimit (20.0, 400.0, *bpm);
            return 120.0;
        }

        // A one-pole smoother for a parameter inside the sample loop.
        struct Smooth
        {
            float v = 0, c = 0.002f;
            void reset (float x, double sr, double ms = 20.0)   { v = x; c = coef (ms, sr); }
            inline float next (float target)                    { v += c * (target - v); return v; }
        };
    }
}
