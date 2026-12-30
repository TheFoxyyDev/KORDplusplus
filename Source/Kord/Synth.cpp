#include "KordRegistry.h"
#include "KordUI.h"
#include "KordHelpers.h"
#include <array>
#include <atomic>
#include <cmath>

// KRD - Synth: KORD's built-in polyphonic Piano Mode & multi-mode synthesizer.
// Modes: Grand Piano, Electric Piano, Virtual Analog Synth, Ensemble Pad, FM Pluck/Bell, 808 Bass.
// Audio thread: zero heap allocations, zero locks (uses a lock-free FIFO for UI / Piano Roll audition).
namespace kord
{
    using namespace juce;
    using Presets = Array<std::pair<String, std::function<void (KordProcessor&)>>>;

    namespace
    {
        void addPreset (Presets& list, const char* name, std::function<void (KordProcessor&)> f)
        {
            list.add ({ String (name), std::move (f) });
        }

        // PolyBLEP residual for anti-aliased saw & square oscillators.
        inline float polyBlep (double t, double dt) noexcept
        {
            if (dt <= 0.0) return 0.0f;
            if (t < dt)
            {
                const double x = t / dt;
                return (float) (x + x - x * x - 1.0);
            }
            if (t > 1.0 - dt)
            {
                const double x = (t - 1.0) / dt;
                return (float) (x * x + x + x + 1.0);
            }
            return 0.0f;
        }

        // Evaluate oscillator waveform at phase p in [0, 1) with phase increment dt.
        inline float evalWave (int wave, double p, double dt) noexcept
        {
            switch (wave)
            {
                case 0: // Sine
                    return std::sin ((float) (p * MathConstants<double>::twoPi));
                case 1: // Triangle
                {
                    const float tri = (float) (p < 0.5 ? (4.0 * p - 1.0) : (3.0 - 4.0 * p));
                    return tri;
                }
                case 2: // PolyBLEP Saw
                {
                    float s = (float) (2.0 * p - 1.0);
                    s -= polyBlep (p, dt);
                    return s;
                }
                default: // PolyBLEP Square
                {
                    float s = p < 0.5 ? 1.0f : -1.0f;
                    s += polyBlep (p, dt);
                    const double p2 = p + 0.5 >= 1.0 ? p - 0.5 : p + 0.5;
                    s -= polyBlep (p2, dt);
                    return s;
                }
            }
        }

        // Cytomic TPT trapezoidal 2-pole SVF (unconditionally stable across audio range).
        struct SvfFilter
        {
            float ic1eq = 0.0f, ic2eq = 0.0f;
            void reset() noexcept { ic1eq = ic2eq = 0.0f; }

            inline float processLP (float v0, float cutoffHz, float res01, double sr) noexcept
            {
                const float fc = jlimit (25.0f, (float) (sr * 0.44), cutoffHz);
                const float g = std::tan (MathConstants<float>::pi * fc / (float) sr);
                const float k = 2.0f - 1.88f * jlimit (0.0f, 0.96f, res01);
                const float a1 = 1.0f / (1.0f + g * (g + k));
                const float a2 = g * a1;
                const float a3 = g * a2;
                const float v3 = v0 - ic2eq;
                const float v1 = a1 * ic1eq + a2 * v3;
                const float v2 = ic2eq + a2 * ic1eq + a3 * v3;
                ic1eq = 2.0f * v1 - ic1eq;
                ic2eq = 2.0f * v2 - ic2eq;
                return v2;
            }
        };

        // Compact stereo chorus (2 modulated fractional delay lines, preallocated in prepare).
        struct StereoChorus
        {
            std::vector<float> bufL, bufR;
            int mask = 0, w = 0;
            double lfoPhase = 0.0;

            void prepare (double sr)
            {
                const int sz = nextPowerOfTwo ((int) (sr * 0.06) + 16);
                bufL.assign ((size_t) sz, 0.0f);
                bufR.assign ((size_t) sz, 0.0f);
                mask = sz - 1;
                w = 0;
                lfoPhase = 0.0;
            }

            void clear() noexcept
            {
                std::fill (bufL.begin(), bufL.end(), 0.0f);
                std::fill (bufR.begin(), bufR.end(), 0.0f);
            }

            inline float read (const std::vector<float>& b, float delaySamples) const noexcept
            {
                const float pos = (float) w - 1.0f - delaySamples;
                const int i0 = (int) std::floor (pos);
                const float frac = pos - (float) i0;
                const float a = b[(size_t) (i0 & mask)];
                const float c = b[(size_t) ((i0 + 1) & mask)];
                return a + frac * (c - a);
            }

            inline void process (float& l, float& r, float amount01, double sr) noexcept
            {
                if (mask == 0) return;
                bufL[(size_t) w] = l;
                bufR[(size_t) w] = r;
                w = (w + 1) & mask;

                lfoPhase += 0.65 / sr;
                if (lfoPhase >= 1.0) lfoPhase -= 1.0;

                if (amount01 <= 0.001f) return;

                const float sL = std::sin ((float) (lfoPhase * MathConstants<double>::twoPi));
                const float sR = std::cos ((float) (lfoPhase * MathConstants<double>::twoPi));
                const float dL = (0.009f + 0.0038f * sL) * (float) sr;
                const float dR = (0.011f + 0.0038f * sR) * (float) sr;
                const float wetL = read (bufL, dL);
                const float wetR = read (bufR, dR);
                const float mix = amount01 * 0.5f;
                l = l * (1.0f - mix * 0.35f) + wetL * mix;
                r = r * (1.0f - mix * 0.35f) + wetR * mix;
            }
        };

        // Compact stereo algorithmic space reverb (4 damped comb filters + 2 allpass diffusers per channel).
        struct SpaceReverb
        {
            struct Comb
            {
                std::vector<float> buf;
                int idx = 0;
                float lp = 0.0f;
                void resize (int n) { buf.assign ((size_t) jmax (8, n), 0.0f); idx = 0; lp = 0.0f; }
                void clear() noexcept { std::fill (buf.begin(), buf.end(), 0.0f); lp = 0.0f; }
                inline float process (float x, float fb, float damp) noexcept
                {
                    const float y = buf[(size_t) idx];
                    lp = y * (1.0f - damp) + lp * damp;
                    buf[(size_t) idx] = x + lp * fb;
                    if (++idx >= (int) buf.size()) idx = 0;
                    return y;
                }
            };

            struct Allpass
            {
                std::vector<float> buf;
                int idx = 0;
                void resize (int n) { buf.assign ((size_t) jmax (8, n), 0.0f); idx = 0; }
                void clear() noexcept { std::fill (buf.begin(), buf.end(), 0.0f); }
                inline float process (float x) noexcept
                {
                    const float b = buf[(size_t) idx];
                    const float y = -x + b;
                    buf[(size_t) idx] = x + b * 0.5f;
                    if (++idx >= (int) buf.size()) idx = 0;
                    return y;
                }
            };

            Comb combL[4], combR[4];
            Allpass apL[2], apR[2];

            void prepare (double sr)
            {
                static constexpr float cMs[4] = { 29.7f, 37.1f, 41.1f, 43.7f };
                static constexpr float aMs[2] = { 5.1f, 12.6f };
                const float scale = (float) sr * 0.001f;
                for (int i = 0; i < 4; ++i)
                {
                    combL[i].resize ((int) (cMs[i] * scale));
                    combR[i].resize ((int) ((cMs[i] + 1.3f) * scale));
                }
                for (int i = 0; i < 2; ++i)
                {
                    apL[i].resize ((int) (aMs[i] * scale));
                    apR[i].resize ((int) ((aMs[i] + 0.7f) * scale));
                }
            }

            void clear() noexcept
            {
                for (int i = 0; i < 4; ++i) { combL[i].clear(); combR[i].clear(); }
                for (int i = 0; i < 2; ++i) { apL[i].clear(); apR[i].clear(); }
            }

            inline void process (float& l, float& r, float amount01) noexcept
            {
                if (amount01 <= 0.001f) return;
                const float monoIn = (l + r) * 0.35f;
                const float fb = 0.70f + 0.19f * amount01;
                const float damp = 0.32f;
                float wL = 0.0f, wR = 0.0f;
                for (int i = 0; i < 4; ++i)
                {
                    wL += combL[i].process (monoIn, fb, damp);
                    wR += combR[i].process (monoIn, fb, damp);
                }
                wL = apL[1].process (apL[0].process (wL * 0.25f));
                wR = apR[1].process (apR[0].process (wR * 0.25f));
                const float wet = amount01 * 0.45f;
                l += wL * wet;
                r += wR * wet;
            }
        };

        // Fast deterministic xorshift for piano hammer transient (zero locks, audio-thread safe).
        struct FastNoise
        {
            uint32_t s = 0x12345678u;
            inline float next() noexcept
            {
                s ^= s << 13;
                s ^= s >> 17;
                s ^= s << 5;
                return ((float) (s & 0xffffu) / 32768.0f) - 1.0f;
            }
        };

        inline float midiNoteToHz (float note) noexcept
        {
            return 440.0f * std::pow (2.0f, (note - 69.0f) / 12.0f);
        }

        bool isBlackMidiKey (int note) noexcept
        {
            switch (note % 12)
            {
                case 1: case 3: case 6: case 8: case 10: return true;
                default: return false;
            }
        }
    }

    //==========================================================================
    // KRD - Synth
    class KordSynth final : public KordProcessor
    {
    public:
        enum Mode { grand = 0, epiano = 1, synth = 2, pad = 3, pluck = 4, bass808 = 5 };

        KordSynth()
            : KordProcessor ("KRD - Synth", { false, true, false, 100.0f, false, true })
        {
            for (auto& a : noteActive) a.store (false, std::memory_order_relaxed);
        }

        String tagline() const override   { return "Polyphonic piano & synth"; }
        Colour accent() const override    { return Colour (0xff7c8cff); }
        double tailSeconds() const override { return jmax (0.6, (double) value ("release") * 0.001 + (double) value ("space") * 0.025); }
        AudioProcessorEditor* createEditor() override;

        // UI / Piano Roll live audition (lock-free, zero allocation).
        void auditionNoteOn (int midiNote, float velocity = 0.8f) noexcept override
        {
            pushAudition ({ AuditionEvent::Kind::noteOn, jlimit (0, 127, midiNote), jlimit (0.05f, 1.0f, velocity) });
        }

        void auditionNoteOff (int midiNote) noexcept override
        {
            pushAudition ({ AuditionEvent::Kind::noteOff, jlimit (0, 127, midiNote), 0.0f });
        }

        void auditionAllOff() noexcept override
        {
            pushAudition ({ AuditionEvent::Kind::allOff, 0, 0.0f });
        }

        // Read by editor at 30 Hz for visual feedback.
        int getActiveVoiceCount() const noexcept { return activeVoicesCount.load (std::memory_order_relaxed); }
        bool isNoteActive (int note) const noexcept
        {
            return isPositiveAndBelow (note, 128) && noteActive[(size_t) note].load (std::memory_order_relaxed);
        }

        Presets factoryPresets() override
        {
            Presets l;
            addPreset (l, "Piano: Concert Grand", [] (KordProcessor& p) {
                dyn::put (p, "mode", 0); dyn::put (p, "tone", 58); dyn::put (p, "detune", 22); dyn::put (p, "sub", 24);
                dyn::put (p, "cutoff", 11500); dyn::put (p, "res", 5); dyn::put (p, "fenv", 30);
                dyn::put (p, "attack", 2); dyn::put (p, "decay", 1100); dyn::put (p, "sustain", 35); dyn::put (p, "release", 420);
                dyn::put (p, "drive", 8); dyn::put (p, "chorus", 12); dyn::put (p, "space", 28); dyn::put (p, "mono", 0);
            });
            addPreset (l, "Piano: Felt Upright", [] (KordProcessor& p) {
                dyn::put (p, "mode", 0); dyn::put (p, "tone", 26); dyn::put (p, "detune", 30); dyn::put (p, "sub", 36);
                dyn::put (p, "cutoff", 3600); dyn::put (p, "res", 4); dyn::put (p, "fenv", 18);
                dyn::put (p, "attack", 6); dyn::put (p, "decay", 950); dyn::put (p, "sustain", 25); dyn::put (p, "release", 520);
                dyn::put (p, "drive", 14); dyn::put (p, "chorus", 18); dyn::put (p, "space", 38); dyn::put (p, "mono", 0);
            });
            addPreset (l, "Piano: Bright Pop Piano", [] (KordProcessor& p) {
                dyn::put (p, "mode", 0); dyn::put (p, "tone", 82); dyn::put (p, "detune", 26); dyn::put (p, "sub", 18);
                dyn::put (p, "cutoff", 15500); dyn::put (p, "res", 8); dyn::put (p, "fenv", 35);
                dyn::put (p, "attack", 1); dyn::put (p, "decay", 850); dyn::put (p, "sustain", 40); dyn::put (p, "release", 320);
                dyn::put (p, "drive", 12); dyn::put (p, "chorus", 15); dyn::put (p, "space", 22); dyn::put (p, "mono", 0);
            });
            addPreset (l, "Keys: Warm Rhodes", [] (KordProcessor& p) {
                dyn::put (p, "mode", 1); dyn::put (p, "tone", 48); dyn::put (p, "detune", 20); dyn::put (p, "sub", 15);
                dyn::put (p, "cutoff", 7200); dyn::put (p, "res", 10); dyn::put (p, "fenv", 24);
                dyn::put (p, "attack", 3); dyn::put (p, "decay", 1400); dyn::put (p, "sustain", 38); dyn::put (p, "release", 360);
                dyn::put (p, "drive", 16); dyn::put (p, "chorus", 36); dyn::put (p, "space", 26); dyn::put (p, "mono", 0);
            });
            addPreset (l, "Keys: Glassy FM Tines", [] (KordProcessor& p) {
                dyn::put (p, "mode", 1); dyn::put (p, "tone", 86); dyn::put (p, "detune", 28); dyn::put (p, "sub", 8);
                dyn::put (p, "cutoff", 14000); dyn::put (p, "res", 14); dyn::put (p, "fenv", 40);
                dyn::put (p, "attack", 2); dyn::put (p, "decay", 1200); dyn::put (p, "sustain", 30); dyn::put (p, "release", 480);
                dyn::put (p, "drive", 6); dyn::put (p, "chorus", 48); dyn::put (p, "space", 42); dyn::put (p, "mono", 0);
            });
            addPreset (l, "Synth: Supersaw Lead", [] (KordProcessor& p) {
                dyn::put (p, "mode", 2); dyn::put (p, "wave", 2); dyn::put (p, "tone", 72); dyn::put (p, "detune", 62); dyn::put (p, "sub", 35);
                dyn::put (p, "cutoff", 6200); dyn::put (p, "res", 24); dyn::put (p, "fenv", 48);
                dyn::put (p, "attack", 8); dyn::put (p, "decay", 340); dyn::put (p, "sustain", 78); dyn::put (p, "release", 220);
                dyn::put (p, "drive", 22); dyn::put (p, "chorus", 45); dyn::put (p, "space", 24); dyn::put (p, "glide", 25); dyn::put (p, "mono", 0);
            });
            addPreset (l, "Synth: Analog Poly", [] (KordProcessor& p) {
                dyn::put (p, "mode", 2); dyn::put (p, "wave", 2); dyn::put (p, "tone", 45); dyn::put (p, "detune", 34); dyn::put (p, "sub", 22);
                dyn::put (p, "cutoff", 2600); dyn::put (p, "res", 28); dyn::put (p, "fenv", 55);
                dyn::put (p, "attack", 14); dyn::put (p, "decay", 420); dyn::put (p, "sustain", 62); dyn::put (p, "release", 380);
                dyn::put (p, "drive", 18); dyn::put (p, "chorus", 34); dyn::put (p, "space", 28); dyn::put (p, "mono", 0);
            });
            addPreset (l, "Synth: Retro Square", [] (KordProcessor& p) {
                dyn::put (p, "mode", 2); dyn::put (p, "wave", 3); dyn::put (p, "tone", 55); dyn::put (p, "detune", 26); dyn::put (p, "sub", 40);
                dyn::put (p, "cutoff", 3400); dyn::put (p, "res", 32); dyn::put (p, "fenv", 40);
                dyn::put (p, "attack", 4); dyn::put (p, "decay", 260); dyn::put (p, "sustain", 72); dyn::put (p, "release", 160);
                dyn::put (p, "drive", 20); dyn::put (p, "chorus", 22); dyn::put (p, "space", 18); dyn::put (p, "mono", 0);
            });
            addPreset (l, "Pad: Lush Warm Pad", [] (KordProcessor& p) {
                dyn::put (p, "mode", 3); dyn::put (p, "wave", 2); dyn::put (p, "tone", 44); dyn::put (p, "detune", 68); dyn::put (p, "sub", 42);
                dyn::put (p, "cutoff", 2400); dyn::put (p, "res", 18); dyn::put (p, "fenv", 32);
                dyn::put (p, "attack", 420); dyn::put (p, "decay", 1200); dyn::put (p, "sustain", 84); dyn::put (p, "release", 1400);
                dyn::put (p, "drive", 12); dyn::put (p, "chorus", 65); dyn::put (p, "space", 56); dyn::put (p, "mono", 0);
            });
            addPreset (l, "Pad: Dreamy Cloud", [] (KordProcessor& p) {
                dyn::put (p, "mode", 3); dyn::put (p, "wave", 1); dyn::put (p, "tone", 62); dyn::put (p, "detune", 55); dyn::put (p, "sub", 28);
                dyn::put (p, "cutoff", 4800); dyn::put (p, "res", 12); dyn::put (p, "fenv", 20);
                dyn::put (p, "attack", 650); dyn::put (p, "decay", 1500); dyn::put (p, "sustain", 88); dyn::put (p, "release", 1800);
                dyn::put (p, "drive", 6); dyn::put (p, "chorus", 75); dyn::put (p, "space", 68); dyn::put (p, "mono", 0);
            });
            addPreset (l, "Pluck: Trap Bell", [] (KordProcessor& p) {
                dyn::put (p, "mode", 4); dyn::put (p, "wave", 1); dyn::put (p, "tone", 74); dyn::put (p, "detune", 32); dyn::put (p, "sub", 10);
                dyn::put (p, "cutoff", 9800); dyn::put (p, "res", 15); dyn::put (p, "fenv", 55);
                dyn::put (p, "attack", 1); dyn::put (p, "decay", 420); dyn::put (p, "sustain", 6); dyn::put (p, "release", 620);
                dyn::put (p, "drive", 10); dyn::put (p, "chorus", 35); dyn::put (p, "space", 48); dyn::put (p, "mono", 0);
            });
            addPreset (l, "Pluck: Short Arp Pluck", [] (KordProcessor& p) {
                dyn::put (p, "mode", 4); dyn::put (p, "wave", 2); dyn::put (p, "tone", 58); dyn::put (p, "detune", 38); dyn::put (p, "sub", 20);
                dyn::put (p, "cutoff", 1600); dyn::put (p, "res", 26); dyn::put (p, "fenv", 78);
                dyn::put (p, "attack", 1); dyn::put (p, "decay", 210); dyn::put (p, "sustain", 8); dyn::put (p, "release", 240);
                dyn::put (p, "drive", 16); dyn::put (p, "chorus", 24); dyn::put (p, "space", 26); dyn::put (p, "mono", 0);
            });
            addPreset (l, "808 & Bass: Spinz 808", [] (KordProcessor& p) {
                dyn::put (p, "mode", 5); dyn::put (p, "wave", 0); dyn::put (p, "tone", 68); dyn::put (p, "detune", 0); dyn::put (p, "sub", 80);
                dyn::put (p, "cutoff", 1400); dyn::put (p, "res", 12); dyn::put (p, "fenv", 24);
                dyn::put (p, "attack", 1); dyn::put (p, "decay", 950); dyn::put (p, "sustain", 20); dyn::put (p, "release", 160);
                dyn::put (p, "drive", 42); dyn::put (p, "chorus", 0); dyn::put (p, "space", 0); dyn::put (p, "glide", 0); dyn::put (p, "mono", 1);
            });
            addPreset (l, "808 & Bass: Glide Sub 808", [] (KordProcessor& p) {
                dyn::put (p, "mode", 5); dyn::put (p, "wave", 0); dyn::put (p, "tone", 54); dyn::put (p, "detune", 0); dyn::put (p, "sub", 90);
                dyn::put (p, "cutoff", 900); dyn::put (p, "res", 8); dyn::put (p, "fenv", 15);
                dyn::put (p, "attack", 2); dyn::put (p, "decay", 1400); dyn::put (p, "sustain", 55); dyn::put (p, "release", 220);
                dyn::put (p, "drive", 32); dyn::put (p, "chorus", 0); dyn::put (p, "space", 0); dyn::put (p, "glide", 85); dyn::put (p, "mono", 1);
            });
            addPreset (l, "808 & Bass: Reese Bass", [] (KordProcessor& p) {
                dyn::put (p, "mode", 2); dyn::put (p, "wave", 2); dyn::put (p, "tone", 42); dyn::put (p, "detune", 74); dyn::put (p, "sub", 75);
                dyn::put (p, "cutoff", 620); dyn::put (p, "res", 22); dyn::put (p, "fenv", 26);
                dyn::put (p, "attack", 15); dyn::put (p, "decay", 400); dyn::put (p, "sustain", 90); dyn::put (p, "release", 240);
                dyn::put (p, "drive", 34); dyn::put (p, "chorus", 28); dyn::put (p, "space", 0); dyn::put (p, "glide", 65); dyn::put (p, "mono", 1);
            });
            return l;
        }

    protected:
        void addParameters (Layout& l) override
        {
            dyn::addChoice (l, "mode", "Mode", { "Grand", "E-Piano", "Synth", "Pad", "Pluck", "808 Bass" }, 0);
            dyn::addChoice (l, "wave", "Wave", { "Sine", "Tri", "Saw", "Square" }, 2);
            dyn::addFloat  (l, "tone", "Tone", 0.0f, 100.0f, 58.0f, "%");
            dyn::addFloat  (l, "detune", "Detune", 0.0f, 100.0f, 22.0f, "%");
            dyn::addFloat  (l, "sub", "Sub", 0.0f, 100.0f, 24.0f, "%");
            dyn::addFloat  (l, "glide", "Glide", 0.0f, 300.0f, 0.0f, "ms", 45.0f);
            dyn::addBool   (l, "mono", "Mono", false);

            dyn::addFloat  (l, "cutoff", "Cutoff", 80.0f, 18000.0f, 11500.0f, "Hz", 2000.0f, 1.0f);
            dyn::addFloat  (l, "res", "Resonance", 0.0f, 85.0f, 8.0f, "%");
            dyn::addFloat  (l, "fenv", "Filter env", -100.0f, 100.0f, 30.0f, "%");

            dyn::addFloat  (l, "attack", "Attack", 1.0f, 2000.0f, 2.0f, "ms", 40.0f);
            dyn::addFloat  (l, "decay", "Decay", 10.0f, 4000.0f, 1100.0f, "ms", 380.0f);
            dyn::addFloat  (l, "sustain", "Sustain", 0.0f, 100.0f, 35.0f, "%");
            dyn::addFloat  (l, "release", "Release", 10.0f, 4000.0f, 420.0f, "ms", 320.0f);

            dyn::addFloat  (l, "drive", "Drive", 0.0f, 100.0f, 8.0f, "%");
            dyn::addFloat  (l, "chorus", "Chorus", 0.0f, 100.0f, 12.0f, "%");
            dyn::addFloat  (l, "space", "Space", 0.0f, 100.0f, 26.0f, "%");
        }

        void prepare (double rate, int, int) override
        {
            for (auto& v : voices) v = {};
            for (auto& a : noteActive) a.store (false, std::memory_order_relaxed);
            activeVoicesCount.store (0, std::memory_order_relaxed);
            sustainPedal = false;
            pitchBendSemis = 0.0f;
            modWheel = 0.0f;
            vibratoPhase = 0.0;
            lastNoteFreq = 261.625565f;
            heldNotesCount = 0;

            chorus.prepare (rate);
            reverb.prepare (rate);
            cutoffSmooth.reset (value ("cutoff"), rate, 12.0);
            driveSmooth.reset (value ("drive") * 0.01f, rate, 15.0);
            chorusSmooth.reset (value ("chorus") * 0.01f, rate, 15.0);
            spaceSmooth.reset (value ("space") * 0.01f, rate, 15.0);
        }

        void process (AudioBuffer<float>&, int) override {}

        void processInstrument (AudioBuffer<float>& buffer, MidiBuffer& midi) override
        {
            const int total = buffer.getNumSamples();
            if (total <= 0) return;

            drainAudition();

            int cursor = 0;
            for (const auto meta : midi)
            {
                const int at = jlimit (cursor, total, meta.samplePosition);
                if (at > cursor)
                {
                    renderSlice (buffer, cursor, at - cursor);
                    cursor = at;
                }
                handleMidi (meta.getMessage(), false);
            }

            if (cursor < total)
                renderSlice (buffer, cursor, total - cursor);

            // Publish active voice count & active note flags for UI keyboard/meters.
            int count = 0;
            bool activeMap[128] {};
            for (const auto& v : voices)
            {
                if (v.active)
                {
                    ++count;
                    if (isPositiveAndBelow (v.note, 128) && v.stage != EnvStage::release)
                        activeMap[v.note] = true;
                }
            }
            activeVoicesCount.store (count, std::memory_order_relaxed);
            for (int n = 0; n < 128; ++n)
                noteActive[(size_t) n].store (activeMap[n], std::memory_order_relaxed);
        }

    private:
        enum class EnvStage : uint8_t { idle = 0, attack, decay, sustain, release };

        struct Voice
        {
            bool active = false;
            bool sustained = false;
            bool fromAudition = false;
            int note = 60;
            uint64_t age = 0;
            float velocity = 0.8f;

            float currentHz = 261.63f;
            float targetHz = 261.63f;
            double p1 = 0.0, p2 = 0.0, p3 = 0.0, pSub = 0.0;

            EnvStage stage = EnvStage::idle;
            float ampEnv = 0.0f;
            float filtEnv = 0.0f;
            float strikeEnv = 0.0f;    // hammer / tine / 808 pitch-drop transient
            float naturalDecay = 1.0f; // acoustic piano / EP string decay while held
            float panL = 0.707f, panR = 0.707f;

            SvfFilter fltL, fltR;
        };

        struct AuditionEvent
        {
            enum class Kind : uint8_t { noteOn, noteOff, allOff } kind = Kind::allOff;
            int note = 0;
            float velocity = 0.0f;
        };

        static constexpr int maxVoices = 24;
        static constexpr int fifoCapacity = 64;

        void pushAudition (AuditionEvent ev) noexcept
        {
            auto scope = auditionFifo.write (1);
            if (scope.blockSize1 > 0)
                auditionBuffer[(size_t) scope.startIndex1] = ev;
        }

        void drainAudition() noexcept
        {
            auto scope = auditionFifo.read (auditionFifo.getNumReady());
            auto handle = [this] (const AuditionEvent& ev)
            {
                switch (ev.kind)
                {
                    case AuditionEvent::Kind::noteOn:  noteOn (ev.note, ev.velocity, true); break;
                    case AuditionEvent::Kind::noteOff: noteOff (ev.note, true); break;
                    case AuditionEvent::Kind::allOff:  allNotesOff (false); break;
                }
            };
            for (int i = 0; i < scope.blockSize1; ++i) handle (auditionBuffer[(size_t) (scope.startIndex1 + i)]);
            for (int i = 0; i < scope.blockSize2; ++i) handle (auditionBuffer[(size_t) (scope.startIndex2 + i)]);
        }

        void handleMidi (const MidiMessage& m, bool fromAudition) noexcept
        {
            if (m.isNoteOn())
                noteOn (m.getNoteNumber(), m.getFloatVelocity(), fromAudition);
            else if (m.isNoteOff())
                noteOff (m.getNoteNumber(), fromAudition);
            else if (m.isSustainPedalOn())
                sustainPedal = true;
            else if (m.isSustainPedalOff())
            {
                sustainPedal = false;
                for (auto& v : voices)
                    if (v.active && v.sustained)
                    {
                        v.sustained = false;
                        v.stage = EnvStage::release;
                    }
            }
            else if (m.isPitchWheel())
                pitchBendSemis = ((float) m.getPitchWheelValue() - 8192.0f) / 8192.0f * 2.0f;
            else if (m.isController() && m.getControllerNumber() == 1)
                modWheel = (float) m.getControllerValue() / 127.0f;
            else if (m.isAllNotesOff() || m.isAllSoundOff())
                allNotesOff (true);
        }

        void pushHeldNote (int note) noexcept
        {
            for (int i = 0; i < heldNotesCount; ++i)
                if (heldNotes[(size_t) i] == note) return;
            if (heldNotesCount < (int) heldNotes.size())
                heldNotes[(size_t) heldNotesCount++] = note;
        }

        void removeHeldNote (int note) noexcept
        {
            for (int i = 0; i < heldNotesCount; ++i)
            {
                if (heldNotes[(size_t) i] == note)
                {
                    for (int j = i; j + 1 < heldNotesCount; ++j)
                        heldNotes[(size_t) j] = heldNotes[(size_t) (j + 1)];
                    --heldNotesCount;
                    return;
                }
            }
        }

        void noteOn (int note, float velocity, bool fromAudition) noexcept
        {
            const bool mono = value ("mono") > 0.5f;
            const float vel = jlimit (0.04f, 1.0f, velocity);
            const float targetFreq = midiNoteToHz ((float) note);

            if (mono)
            {
                const bool wasHeld = heldNotesCount > 0;
                pushHeldNote (note);
                Voice& v = voices[0];
                // Stop any extra poly voices when switching into mono
                for (int i = 1; i < maxVoices; ++i)
                    if (voices[(size_t) i].active) voices[(size_t) i].stage = EnvStage::release;

                const bool glideActive = value ("glide") > 0.5f && (wasHeld || v.active);
                v.active = true;
                v.sustained = false;
                v.fromAudition = fromAudition;
                v.note = note;
                v.age = ++voiceCounter;
                v.velocity = vel;
                v.targetHz = targetFreq;
                if (! glideActive)
                {
                    v.currentHz = targetFreq;
                    v.p1 = v.p2 = v.p3 = v.pSub = 0.0;
                    v.fltL.reset();
                    v.fltR.reset();
                }
                v.stage = EnvStage::attack;
                if (! wasHeld) { v.ampEnv = 0.0f; v.filtEnv = 1.0f; }
                v.strikeEnv = 1.0f;
                v.naturalDecay = 1.0f;
                v.panL = v.panR = 0.70710678f;
                lastNoteFreq = targetFreq;
                return;
            }

            Voice* chosen = nullptr;
            // Re-trigger same note cleanly if already sounding
            for (auto& v : voices)
                if (v.active && v.note == note && v.fromAudition == fromAudition) { chosen = &v; break; }

            // Otherwise pick an inactive voice
            if (chosen == nullptr)
            {
                for (auto& v : voices)
                    if (! v.active) { chosen = &v; break; }
            }

            // Prefer stealing the oldest releasing voice, else oldest active voice
            if (chosen == nullptr)
            {
                for (auto& v : voices)
                    if (v.stage == EnvStage::release && (chosen == nullptr || v.age < chosen->age))
                        chosen = &v;
            }
            if (chosen == nullptr)
            {
                chosen = &voices[0];
                for (auto& v : voices)
                    if (v.age < chosen->age) chosen = &v;
            }

            const float pan = jlimit (-0.42f, 0.42f, ((float) note - 60.0f) / 64.0f);
            const float angle = (pan * 0.5f + 0.5f) * MathConstants<float>::halfPi;
            const bool useGlide = value ("glide") > 0.5f;

            chosen->active = true;
            chosen->sustained = false;
            chosen->fromAudition = fromAudition;
            chosen->note = note;
            chosen->age = ++voiceCounter;
            chosen->velocity = vel;
            chosen->targetHz = targetFreq;
            chosen->currentHz = useGlide ? lastNoteFreq : targetFreq;
            chosen->p1 = 0.0;
            chosen->p2 = 0.13;
            chosen->p3 = 0.37;
            chosen->pSub = 0.0;
            chosen->stage = EnvStage::attack;
            chosen->ampEnv = 0.0f;
            chosen->filtEnv = 1.0f;
            chosen->strikeEnv = 1.0f;
            chosen->naturalDecay = 1.0f;
            chosen->panL = std::cos (angle);
            chosen->panR = std::sin (angle);
            chosen->fltL.reset();
            chosen->fltR.reset();
            lastNoteFreq = targetFreq;
        }

        void noteOff (int note, bool fromAudition) noexcept
        {
            const bool mono = value ("mono") > 0.5f;
            if (mono)
            {
                removeHeldNote (note);
                Voice& v = voices[0];
                if (v.active && v.note == note)
                {
                    if (heldNotesCount > 0)
                    {
                        const int prev = heldNotes[(size_t) (heldNotesCount - 1)];
                        v.note = prev;
                        v.targetHz = midiNoteToHz ((float) prev);
                        if (value ("glide") <= 0.5f) v.currentHz = v.targetHz;
                        return;
                    }
                    if (sustainPedal && ! fromAudition)
                        v.sustained = true;
                    else
                        v.stage = EnvStage::release;
                }
                return;
            }

            for (auto& v : voices)
            {
                if (v.active && v.note == note && v.fromAudition == fromAudition && v.stage != EnvStage::release)
                {
                    if (sustainPedal && ! fromAudition)
                        v.sustained = true;
                    else
                        v.stage = EnvStage::release;
                }
            }
        }

        void allNotesOff (bool onlyNonAudition) noexcept
        {
            if (! onlyNonAudition) heldNotesCount = 0;
            for (auto& v : voices)
            {
                if (v.active && (! onlyNonAudition || ! v.fromAudition))
                {
                    v.sustained = false;
                    v.stage = EnvStage::release;
                }
            }
        }

        void renderSlice (AudioBuffer<float>& dest, int startSample, int numSamples) noexcept
        {
            if (numSamples <= 0) return;

            const int numCh = dest.getNumChannels();
            if (numCh <= 0) return;

            auto* outL = dest.getWritePointer (0) + startSample;
            auto* outR = numCh > 1 ? dest.getWritePointer (1) + startSample : nullptr;

            const int mode = jlimit (0, 5, roundToInt (value ("mode")));
            const int wave = jlimit (0, 3, roundToInt (value ("wave")));
            const float tone = value ("tone") * 0.01f;
            const float detune = value ("detune") * 0.01f;
            const float subAmt = value ("sub") * 0.01f;
            const float glideMs = value ("glide");
            const float baseCutoff = value ("cutoff");
            const float res = value ("res") * 0.01f;
            const float fenvAmt = value ("fenv") * 0.01f;
            const float attMs = jmax (0.5f, value ("attack"));
            const float decMs = jmax (5.0f, value ("decay"));
            const float susLvl = value ("sustain") * 0.01f;
            const float relMs = jmax (5.0f, value ("release"));
            const float driveTarget = value ("drive") * 0.01f;
            const float chorusTarget = value ("chorus") * 0.01f;
            const float spaceTarget = value ("space") * 0.01f;

            const float attInc = 1.0f / (float) jmax (1.0, sr * attMs * 0.001);
            const float decCoeff = (float) std::exp (-3.5 / jmax (1.0, sr * decMs * 0.001));
            const float relCoeff = (float) std::exp (-5.0 / jmax (1.0, sr * relMs * 0.001));
            const float glideCoeff = glideMs > 0.5f ? dyn::coef (glideMs * 0.35, sr) : 1.0f;
            const float pitchMult = std::pow (2.0f, pitchBendSemis / 12.0f);

            // Detune ratios for stereo unison voices
            const float detSemi = (mode == grand ? 0.055f : mode == pad ? 0.24f : 0.16f) * detune;
            const float detUp = std::pow (2.0f, detSemi / 12.0f);
            const float detDn = std::pow (2.0f, -detSemi / 12.0f);

            // Mode-specific transient decay rates
            const float strikeMs = mode == grand ? 24.0f
                                 : mode == epiano ? 120.0f
                                 : mode == pluck ? 55.0f
                                 : mode == bass808 ? 34.0f : 40.0f;
            const float strikeDecay = (float) std::exp (-1.0 / jmax (1.0, sr * strikeMs * 0.001));

            for (int i = 0; i < numSamples; ++i)
            {
                const float cutBase = cutoffSmooth.next (baseCutoff);
                const float drv = driveSmooth.next (driveTarget);
                const float cho = chorusSmooth.next (chorusTarget);
                const float spc = spaceSmooth.next (spaceTarget);

                // Subtle mod-wheel vibrato
                vibratoPhase += 5.4 / sr;
                if (vibratoPhase >= 1.0) vibratoPhase -= 1.0;
                const float vibMult = modWheel > 0.005f
                    ? std::pow (2.0f, (std::sin ((float) (vibratoPhase * MathConstants<double>::twoPi)) * modWheel * 0.35f) / 12.0f)
                    : 1.0f;

                float sumL = 0.0f, sumR = 0.0f;

                for (auto& v : voices)
                {
                    if (! v.active) continue;

                    // Amplitude & filter envelopes
                    switch (v.stage)
                    {
                        case EnvStage::attack:
                            v.ampEnv += attInc;
                            if (v.ampEnv >= 1.0f)
                            {
                                v.ampEnv = 1.0f;
                                v.stage = EnvStage::decay;
                            }
                            break;
                        case EnvStage::decay:
                            v.ampEnv = susLvl + (v.ampEnv - susLvl) * decCoeff;
                            v.filtEnv *= decCoeff;
                            if (std::abs (v.ampEnv - susLvl) < 1.0e-4f)
                            {
                                v.ampEnv = susLvl;
                                v.stage = EnvStage::sustain;
                            }
                            break;
                        case EnvStage::sustain:
                            v.filtEnv *= decCoeff;
                            break;
                        case EnvStage::release:
                            v.ampEnv *= relCoeff;
                            v.filtEnv *= relCoeff;
                            if (v.ampEnv < 1.5e-4f)
                            {
                                v.active = false;
                                v.stage = EnvStage::idle;
                                continue;
                            }
                            break;
                        case EnvStage::idle:
                            v.active = false;
                            continue;
                    }

                    v.strikeEnv *= strikeDecay;

                    // Acoustic pianos & EPs gently decay over time even while held (treble faster than bass)
                    if (mode == grand || mode == epiano)
                    {
                        const float noteFactor = std::pow (2.0f, (float) (v.note - 60) / 30.0f);
                        const float holdSec = jlimit (0.9f, 7.0f, (mode == grand ? 3.2f : 4.2f) / noteFactor);
                        v.naturalDecay *= (float) std::exp (-1.0 / (sr * holdSec));
                        if (v.naturalDecay < 1.5e-4f)
                        {
                            v.active = false;
                            v.stage = EnvStage::idle;
                            continue;
                        }
                    }

                    // Pitch glide + bend + vibrato (+ 808 punch pitch-drop)
                    v.currentHz += glideCoeff * (v.targetHz - v.currentHz);
                    float freq = v.currentHz * pitchMult * vibMult;
                    if (mode == bass808)
                        freq *= 1.0f + v.strikeEnv * (1.2f + 1.8f * tone) * v.velocity;

                    const double dt = jlimit (1.0e-6, 0.45, (double) freq / sr);
                    const double dtUp = jmin (0.45, dt * (double) detUp);
                    const double dtDn = jmin (0.45, dt * (double) detDn);
                    const double dtSub = dt * 0.5;

                    float sigL = 0.0f, sigR = 0.0f;

                    switch (mode)
                    {
                        case grand:
                        {
                            // Multi-harmonic piano strings with slight unison detune + velocity hammer transient
                            const double ph1 = v.p1 * MathConstants<double>::twoPi;
                            const double ph2 = v.p2 * MathConstants<double>::twoPi;
                            const double ph3 = v.p3 * MathConstants<double>::twoPi;

                            // Pitch-dependent brightness (higher notes are purer, lower notes richer)
                            const float bright = jlimit (0.2f, 1.3f, (0.35f + 0.85f * tone) * (0.45f + 0.75f * v.velocity));
                            const float strL = std::sin ((float) ph1) * 0.62f
                                             + std::sin ((float) ph2) * 0.38f
                                             + std::sin ((float) (2.0 * ph1)) * (0.30f * bright)
                                             + std::sin ((float) (3.0 * ph2)) * (0.16f * bright * (0.35f + 0.65f * v.filtEnv))
                                             + std::sin ((float) (4.0 * ph1)) * (0.08f * bright * v.filtEnv);
                            const float strR = std::sin ((float) ph1) * 0.62f
                                             + std::sin ((float) ph3) * 0.38f
                                             + std::sin ((float) (2.0 * ph1)) * (0.30f * bright)
                                             + std::sin ((float) (3.0 * ph3)) * (0.16f * bright * (0.35f + 0.65f * v.filtEnv))
                                             + std::sin ((float) (4.0 * ph1)) * (0.08f * bright * v.filtEnv);

                            // Hammer thump / wood strike transient
                            const float hammer = (noise.next() * 0.14f + std::sin ((float) (5.0 * ph1)) * 0.18f)
                                               * v.strikeEnv * (0.3f + 0.9f * tone) * v.velocity;
                            // Sympathetic body warmth
                            const float body = std::sin ((float) (v.pSub * MathConstants<double>::twoPi)) * subAmt * 0.28f;

                            sigL = (strL + hammer + body) * 0.56f;
                            sigR = (strR + hammer + body) * 0.56f;
                            break;
                        }
                        case epiano:
                        {
                            // Classic Rhodes/Wurli: warm fundamental + bell tine FM overtone + velocity bark
                            const double ph1 = v.p1 * MathConstants<double>::twoPi;
                            const double ph2 = v.p2 * MathConstants<double>::twoPi;
                            const float tineIndex = (0.35f + 1.45f * tone) * v.strikeEnv * v.velocity;
                            const float tine = std::sin ((float) (ph1 + tineIndex * std::sin ((float) (7.0 * ph1))));
                            const float warmL = std::sin ((float) ph1) * 0.72f
                                              + std::sin ((float) (2.0 * ph1)) * (0.16f + 0.22f * v.velocity * tone)
                                              + std::sin ((float) (3.0 * ph2)) * (0.08f * v.velocity * (0.4f + 0.6f * v.strikeEnv));
                            const float warmR = std::sin ((float) ph2) * 0.72f
                                              + std::sin ((float) (2.0 * ph2)) * (0.16f + 0.22f * v.velocity * tone)
                                              + std::sin ((float) (3.0 * ph1)) * (0.08f * v.velocity * (0.4f + 0.6f * v.strikeEnv));
                            const float sub = std::sin ((float) (v.pSub * MathConstants<double>::twoPi)) * subAmt * 0.26f;
                            const float mixTine = 0.26f + 0.24f * tone;
                            sigL = (warmL * (1.0f - mixTine) + tine * mixTine + sub) * 0.64f;
                            sigR = (warmR * (1.0f - mixTine) + tine * mixTine + sub) * 0.64f;
                            break;
                        }
                        case synth:
                        {
                            // Dual PolyBLEP virtual analog oscillators + sub oscillator
                            const float o1 = evalWave (wave, v.p1, dt);
                            const float o2 = evalWave (wave, v.p2, dtUp);
                            const float o3 = evalWave (wave, v.p3, dtDn);
                            const float sub = evalWave (wave == 3 ? 3 : 0, v.pSub, dtSub) * subAmt * 0.55f;
                            const float spread = 0.25f + 0.75f * detune;
                            sigL = (o1 * 0.50f + o2 * (0.45f * spread) + o3 * (0.15f * (1.0f - spread)) + sub) * 0.55f;
                            sigR = (o1 * 0.50f + o3 * (0.45f * spread) + o2 * (0.15f * (1.0f - spread)) + sub) * 0.55f;
                            // Tone adds crisp upper octave blend
                            if (tone > 0.05f)
                            {
                                const float hi = evalWave (wave, std::fmod (v.p1 * 2.0, 1.0), jmin (0.45, dt * 2.0)) * (tone * 0.22f);
                                sigL += hi; sigR += hi;
                            }
                            break;
                        }
                        case pad:
                        {
                            // Lush 3-oscillator stereo ensemble with gentle fifth/octave air
                            const float o1 = evalWave (wave, v.p1, dt);
                            const float o2 = evalWave (wave, v.p2, dtUp);
                            const float o3 = evalWave (wave, v.p3, dtDn);
                            const float sub = std::sin ((float) (v.pSub * MathConstants<double>::twoPi)) * subAmt * 0.42f;
                            const float air = std::sin ((float) (v.p1 * MathConstants<double>::twoPi * 2.0)) * tone * 0.24f;
                            sigL = (o1 * 0.38f + o2 * 0.52f + o3 * 0.18f + sub + air) * 0.48f;
                            sigR = (o1 * 0.38f + o3 * 0.52f + o2 * 0.18f + sub + air) * 0.48f;
                            break;
                        }
                        case pluck:
                        {
                            // Percussive FM/harmonic pluck & bell
                            const double ph1 = v.p1 * MathConstants<double>::twoPi;
                            const float fmIdx = (0.6f + 2.2f * tone) * v.strikeEnv * v.velocity;
                            const float fm = std::sin ((float) (ph1 + fmIdx * std::sin ((float) (3.0 * ph1))));
                            const float bodyL = evalWave (wave, v.p2, dtUp);
                            const float bodyR = evalWave (wave, v.p3, dtDn);
                            const float sub = std::sin ((float) (v.pSub * MathConstants<double>::twoPi)) * subAmt * 0.32f;
                            sigL = (bodyL * 0.45f + fm * 0.55f + sub) * 0.56f;
                            sigR = (bodyR * 0.45f + fm * 0.55f + sub) * 0.56f;
                            break;
                        }
                        case bass808:
                        {
                            // Punchy 808 sub with harmonic warmth & clean wave blend
                            const double ph1 = v.p1 * MathConstants<double>::twoPi;
                            const float pureSub = std::sin ((float) ph1);
                            const float harmonic = evalWave (wave, v.p1, dt) * (0.14f + 0.32f * tone);
                            const float lowOct = std::sin ((float) (v.pSub * MathConstants<double>::twoPi)) * subAmt * 0.25f;
                            const float s = (pureSub * 0.85f + harmonic + lowOct) * 0.72f;
                            sigL = sigR = s;
                            break;
                        }
                    }

                    // Advance oscillator phases
                    v.p1 += dt;    if (v.p1 >= 1.0)   v.p1 -= 1.0;
                    v.p2 += dtUp;  if (v.p2 >= 1.0)   v.p2 -= 1.0;
                    v.p3 += dtDn;  if (v.p3 >= 1.0)   v.p3 -= 1.0;
                    v.pSub += dtSub; if (v.pSub >= 1.0) v.pSub -= 1.0;

                    // Per-voice resonant TPT low-pass filter with envelope & velocity tracking
                    const float envOct = fenvAmt * 4.5f * v.filtEnv * (0.4f + 0.6f * v.velocity);
                    const float voiceCut = jlimit (40.0f, (float) (sr * 0.44), cutBase * std::pow (2.0f, envOct));
                    sigL = v.fltL.processLP (sigL, voiceCut, res, sr);
                    sigR = v.fltR.processLP (sigR, voiceCut, res, sr);

                    const float gain = v.ampEnv * v.naturalDecay * (0.28f + 0.72f * v.velocity) * 0.42f;
                    sumL += sigL * gain * v.panL;
                    sumR += sigR * gain * v.panR;
                }

                // Warm tape/tube drive
                if (drv > 0.005f)
                {
                    const float dGain = 1.0f + drv * 4.5f;
                    const float norm = 1.0f / std::tanh (dGain);
                    sumL = std::tanh (sumL * dGain) * norm;
                    sumR = std::tanh (sumR * dGain) * norm;
                }

                // Stereo chorus & algorithmic room ambience
                chorus.process (sumL, sumR, cho, sr);
                reverb.process (sumL, sumR, spc);

                // Gentle protective soft clip against dense 10-note chord overs
                outL[i] += std::tanh (sumL);
                if (outR != nullptr) outR[i] += std::tanh (sumR);
            }
        }

        std::array<Voice, maxVoices> voices {};
        std::array<int, 16> heldNotes {};
        int heldNotesCount = 0;
        uint64_t voiceCounter = 0;
        bool sustainPedal = false;
        float pitchBendSemis = 0.0f;
        float modWheel = 0.0f;
        double vibratoPhase = 0.0;
        float lastNoteFreq = 261.625565f;

        FastNoise noise;
        StereoChorus chorus;
        SpaceReverb reverb;
        dyn::Smooth cutoffSmooth, driveSmooth, chorusSmooth, spaceSmooth;

        juce::AbstractFifo auditionFifo { fifoCapacity };
        std::array<AuditionEvent, fifoCapacity> auditionBuffer {};

        std::atomic<int> activeVoicesCount { 0 };
        std::array<std::atomic<bool>, 128> noteActive {};
    };

    //==========================================================================
    // Custom KORD UI for KRD - Synth:
    //   - Top live display: oscilloscope + ADSR envelope + filter curve + active voice badge
    //   - Mode selector bar (Grand | E-Piano | Synth | Pad | Pluck | 808 Bass)
    //   - 4 KORD control cards: Engine, Filter, Envelope, FX & Space
    //   - Playable 3-octave mini piano keyboard (C3..C6) with live MIDI note highlighting
    namespace
    {
        class SynthDisplay final : public Component
        {
        public:
            explicit SynthDisplay (KordSynth& s) : synth (s) {}
            void tick() { repaint(); }

            void paint (Graphics& g) override
            {
                auto full = getLocalBounds().toFloat();
                ui::drawCard (g, full, 10.0f);
                auto area = full.reduced (12.0f, 10.0f);
                auto accent = synth.accent();

                // Right side: ADSR + Filter preview card
                auto envBox = area.removeFromRight (jmin (280.0f, area.getWidth() * 0.34f));
                area.removeFromRight (12.0f);

                // --- Left: Oscilloscope ---
                g.setColour (Colours::black.withAlpha (0.34f));
                g.fillRoundedRectangle (area, 8.0f);
                g.setColour (ui::line().withAlpha (0.5f));
                g.drawRoundedRectangle (area.reduced (0.5f), 8.0f, 1.0f);

                auto scope = area.reduced (10.0f, 16.0f);
                g.setColour (ui::line().withAlpha (0.45f));
                g.drawHorizontalLine ((int) scope.getCentreY(), scope.getX(), scope.getRight());

                const int n = jmin (AnalyzerTap::size, (int) (synth.getSampleRateSafe() * 0.025));
                if (n > 8)
                {
                    buf.resize ((size_t) n);
                    synth.postTap.read (buf.data(), n);

                    // Find a rising zero crossing near the start so waveforms stay steady
                    int startIdx = 0;
                    const int maxSearch = n / 3;
                    for (int i = 1; i < maxSearch; ++i)
                    {
                        if (buf[(size_t) (i - 1)] <= 0.0f && buf[(size_t) i] > 0.0f)
                        {
                            startIdx = i;
                            break;
                        }
                    }
                    const int show = jmax (16, n - startIdx - maxSearch);

                    Path p;
                    for (int i = 0; i < show; ++i)
                    {
                        const float x = scope.getX() + scope.getWidth() * (float) i / (float) (show - 1);
                        const float y = scope.getCentreY() - jlimit (-1.0f, 1.0f, buf[(size_t) (startIdx + i)]) * scope.getHeight() * 0.46f;
                        if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
                    }
                    g.setColour (accent.withAlpha (0.28f));
                    g.strokePath (p, PathStrokeType (5.0f, PathStrokeType::curved, PathStrokeType::rounded));
                    g.setColour (accent.brighter (0.2f));
                    g.strokePath (p, PathStrokeType (1.8f, PathStrokeType::curved, PathStrokeType::rounded));
                }

                // Scope header: active mode + voice counter
                static const char* modeNames[6] = { "GRAND PIANO", "ELECTRIC PIANO", "ANALOG SYNTH", "ENSEMBLE PAD", "FM PLUCK", "808 BASS" };
                const int m = jlimit (0, 5, roundToInt (synth.value ("mode")));
                auto hdr = area.reduced (10.0f, 5.0f).removeFromTop (15.0f);
                g.setColour (accent);
                g.setFont (ui::font (10.5f, true));
                g.drawText (modeNames[m], hdr.removeFromLeft (140.0f), Justification::centredLeft);

                const int voices = synth.getActiveVoiceCount();
                g.setColour (voices > 0 ? ui::text() : ui::dim());
                g.setFont (ui::mono (10.5f));
                g.drawText (String (voices) + (voices == 1 ? " VOICE" : " VOICES") + (synth.value ("mono") > 0.5f ? "  •  MONO" : "  •  POLY"),
                            hdr, Justification::centredRight);

                // --- Right: ADSR envelope + cutoff readout ---
                g.setColour (Colours::black.withAlpha (0.34f));
                g.fillRoundedRectangle (envBox, 8.0f);
                g.setColour (ui::line().withAlpha (0.5f));
                g.drawRoundedRectangle (envBox.reduced (0.5f), 8.0f, 1.0f);

                auto eh = envBox.reduced (10.0f, 5.0f).removeFromTop (15.0f);
                g.setColour (ui::dim());
                g.setFont (ui::font (10.5f, true));
                g.drawText ("ENVELOPE", eh.removeFromLeft (90.0f), Justification::centredLeft);
                const float cut = synth.value ("cutoff");
                g.setFont (ui::mono (10.5f));
                g.drawText ("LPF " + (cut >= 1000.0f ? String (cut / 1000.0f, 1) + "k" : String (roundToInt (cut))) + " Hz",
                            eh, Justification::centredRight);

                auto eb = envBox.reduced (12.0f, 10.0f).withTrimmedTop (14.0f);
                const float a = std::pow (jlimit (0.0f, 1.0f, synth.value ("attack") / 2000.0f), 0.35f);
                const float d = std::pow (jlimit (0.0f, 1.0f, synth.value ("decay") / 4000.0f), 0.35f);
                const float s = jlimit (0.0f, 1.0f, synth.value ("sustain") * 0.01f);
                const float r = std::pow (jlimit (0.0f, 1.0f, synth.value ("release") / 4000.0f), 0.35f);

                const float w = eb.getWidth();
                const float x0 = eb.getX();
                const float xA = x0 + w * (0.03f + 0.24f * a);
                const float xD = xA + w * (0.05f + 0.24f * d);
                const float xS = xD + w * 0.20f;
                const float xR = jmin (eb.getRight(), xS + w * (0.04f + 0.24f * r));

                const float yBot = eb.getBottom();
                const float yTop = eb.getY();
                const float ySus = yBot - s * (yBot - yTop);

                Path envPath, envFill;
                envPath.startNewSubPath (x0, yBot);
                envPath.lineTo (xA, yTop);
                envPath.quadraticTo (xA + (xD - xA) * 0.35f, ySus + (yTop - ySus) * 0.25f, xD, ySus);
                envPath.lineTo (xS, ySus);
                envPath.quadraticTo (xS + (xR - xS) * 0.35f, yBot - (yBot - ySus) * 0.22f, xR, yBot);

                envFill = envPath;
                envFill.lineTo (x0, yBot);
                envFill.closeSubPath();

                g.setGradientFill (ColourGradient (accent.withAlpha (0.28f), 0.0f, yTop, accent.withAlpha (0.03f), 0.0f, yBot, false));
                g.fillPath (envFill);
                g.setColour (accent);
                g.strokePath (envPath, PathStrokeType (2.0f, PathStrokeType::curved, PathStrokeType::rounded));
            }

        private:
            KordSynth& synth;
            std::vector<float> buf;
        };

        // Playable 3-octave mini piano keyboard (C3..C6) inside the KRD - Synth window.
        class MiniKeyboard final : public Component, public SettableTooltipClient
        {
        public:
            explicit MiniKeyboard (KordSynth& s) : synth (s)
            {
                setMouseCursor (MouseCursor::PointingHandCursor);
                setTooltip ("Click or drag to audition notes right inside KRD - Synth");
            }

            void tick() { repaint(); }

            void paint (Graphics& g) override
            {
                auto r = getLocalBounds().toFloat();
                ui::drawCard (g, r, 8.0f);
                auto kb = r.reduced (4.0f);
                auto accent = synth.accent();

                // Count white keys in [firstNote, lastNote]
                int numWhite = 0;
                for (int n = firstNote; n <= lastNote; ++n)
                    if (! isBlackMidiKey (n)) ++numWhite;

                const float whiteW = kb.getWidth() / (float) jmax (1, numWhite);

                // Draw white keys
                int wi = 0;
                for (int n = firstNote; n <= lastNote; ++n)
                {
                    if (isBlackMidiKey (n)) continue;
                    auto kr = Rectangle<float> (kb.getX() + wi * whiteW, kb.getY(), whiteW - 1.0f, kb.getHeight());
                    const bool active = (n == pressedNote) || synth.isNoteActive (n);
                    g.setColour (active ? accent.withAlpha (0.88f) : Colour (0xffe8ebf2));
                    g.fillRoundedRectangle (kr, 2.5f);
                    g.setColour (Colours::black.withAlpha (0.28f));
                    g.drawRoundedRectangle (kr, 2.5f, 0.8f);

                    if (n % 12 == 0)
                    {
                        g.setColour (active ? Colours::black : Colour (0xff4a5160));
                        g.setFont (ui::mono (9.5f));
                        g.drawText ("C" + String (n / 12 - 1), kr.removeFromBottom (14.0f), Justification::centred);
                    }
                    ++wi;
                }

                // Draw black keys
                wi = 0;
                const float blackW = whiteW * 0.62f;
                const float blackH = kb.getHeight() * 0.62f;
                for (int n = firstNote; n <= lastNote; ++n)
                {
                    if (! isBlackMidiKey (n)) { ++wi; continue; }
                    const float cx = kb.getX() + wi * whiteW;
                    auto kr = Rectangle<float> (cx - blackW * 0.5f, kb.getY(), blackW, blackH);
                    const bool active = (n == pressedNote) || synth.isNoteActive (n);
                    g.setColour (active ? accent.brighter (0.15f) : Colour (0xff1c202a));
                    g.fillRoundedRectangle (kr, 2.0f);
                    g.setColour (Colours::black.withAlpha (0.6f));
                    g.drawRoundedRectangle (kr, 2.0f, 0.8f);
                }
            }

            void mouseDown (const MouseEvent& e) override { triggerAt (e.position); }
            void mouseDrag (const MouseEvent& e) override { triggerAt (e.position); }
            void mouseUp (const MouseEvent&) override
            {
                if (pressedNote >= 0)
                {
                    synth.auditionNoteOff (pressedNote);
                    pressedNote = -1;
                    repaint();
                }
            }

        private:
            static constexpr int firstNote = 48; // C3
            static constexpr int lastNote = 84;  // C6

            int noteAt (Point<float> p) const
            {
                auto kb = getLocalBounds().toFloat().reduced (4.0f);
                if (! kb.contains (p)) return -1;

                int numWhite = 0;
                for (int n = firstNote; n <= lastNote; ++n)
                    if (! isBlackMidiKey (n)) ++numWhite;
                const float whiteW = kb.getWidth() / (float) jmax (1, numWhite);
                const float blackW = whiteW * 0.62f;
                const float blackH = kb.getHeight() * 0.62f;

                // Hit-test black keys first
                int wi = 0;
                for (int n = firstNote; n <= lastNote; ++n)
                {
                    if (! isBlackMidiKey (n)) { ++wi; continue; }
                    const float cx = kb.getX() + wi * whiteW;
                    if (Rectangle<float> (cx - blackW * 0.5f, kb.getY(), blackW, blackH).contains (p))
                        return n;
                }

                // Then white keys
                wi = 0;
                for (int n = firstNote; n <= lastNote; ++n)
                {
                    if (isBlackMidiKey (n)) continue;
                    if (Rectangle<float> (kb.getX() + wi * whiteW, kb.getY(), whiteW, kb.getHeight()).contains (p))
                        return n;
                    ++wi;
                }
                return -1;
            }

            void triggerAt (Point<float> p)
            {
                const int note = noteAt (p);
                if (note == pressedNote) return;
                if (pressedNote >= 0) synth.auditionNoteOff (pressedNote);
                pressedNote = note;
                if (pressedNote >= 0)
                {
                    auto kb = getLocalBounds().toFloat().reduced (4.0f);
                    const float vel = jlimit (0.35f, 1.0f, (p.y - kb.getY()) / jmax (1.0f, kb.getHeight()));
                    synth.auditionNoteOn (pressedNote, vel);
                }
                repaint();
            }

            KordSynth& synth;
            int pressedNote = -1;
        };

        class SynthEditor final : public ui::KordEditor
        {
        public:
            explicit SynthEditor (KordSynth& s)
                : KordEditor (s), synth (s),
                  display (s), keyboard (s),
                  modeBar (s, "mode"),
                  waveSeg (s, "wave", "Wave"),
                  toneK (s, "tone", "Tone", ui::Knob::Size::small),
                  detuneK (s, "detune", "Detune", ui::Knob::Size::small),
                  subK (s, "sub", "Sub", ui::Knob::Size::small),
                  glideK (s, "glide", "Glide", ui::Knob::Size::small),
                  monoSw (s, "mono", "Mono"),
                  cutoffK (s, "cutoff", "Cutoff", ui::Knob::Size::medium),
                  resK (s, "res", "Res", ui::Knob::Size::small),
                  fenvK (s, "fenv", "Env", ui::Knob::Size::small),
                  attK (s, "attack", "Attack", ui::Knob::Size::small),
                  decK (s, "decay", "Decay", ui::Knob::Size::small),
                  susK (s, "sustain", "Sustain", ui::Knob::Size::small),
                  relK (s, "release", "Release", ui::Knob::Size::small),
                  driveK (s, "drive", "Drive", ui::Knob::Size::small),
                  chorusK (s, "chorus", "Chorus", ui::Knob::Size::small),
                  spaceK (s, "space", "Space", ui::Knob::Size::small)
            {
                fenvK.setBipolar (true);

                for (auto* c : std::initializer_list<Component*> {
                         &display, &modeBar, &waveSeg,
                         &toneK, &detuneK, &subK, &glideK, &monoSw,
                         &cutoffK, &resK, &fenvK,
                         &attK, &decK, &susK, &relK,
                         &driveK, &chorusK, &spaceK,
                         &keyboard })
                    addAndMakeVisible (*c);

                setSize (960, 640);
            }

        protected:
            void tick() override
            {
                display.tick();
                keyboard.tick();
            }

            void paintContent (Graphics& g, Rectangle<int>) override
            {
                struct CardInfo { Rectangle<int> r; const char* title; };
                for (auto c : { CardInfo { engineCard, "Engine" }, CardInfo { filterCard, "Filter" },
                                CardInfo { envCard, "Envelope" }, CardInfo { fxCard, "FX & Space" } })
                {
                    ui::drawCard (g, c.r.toFloat(), 10.0f);
                    ui::drawSectionTitle (g, c.r.reduced (12, 8).removeFromTop (18), c.title, accent);
                }

                // Helpful footer note on the left of footerSpace
                if (footerSpace.getWidth() > 140)
                {
                    g.setColour (ui::dim());
                    g.setFont (ui::font (11.5f));
                    g.drawText ("Piano Mode Synth  •  24-voice polyphonic  •  CC64 Sustain & Pitch Bend ready",
                                footerSpace, Justification::centredLeft, true);
                }
            }

            void layoutContent (Rectangle<int> area) override
            {
                display.setBounds (area.removeFromTop (124));
                area.removeFromTop (8);

                modeBar.setBounds (area.removeFromTop (28));
                area.removeFromTop (8);

                keyboard.setBounds (area.removeFromBottom (66));
                area.removeFromBottom (8);

                // 4 control cards across the middle
                auto row = area;
                const int gap = 8;
                const int totalW = row.getWidth() - gap * 3;
                const int engW = roundToInt (totalW * 0.34f);
                const int fltW = roundToInt (totalW * 0.21f);
                const int envW = roundToInt (totalW * 0.25f);

                engineCard = row.removeFromLeft (engW);
                row.removeFromLeft (gap);
                filterCard = row.removeFromLeft (fltW);
                row.removeFromLeft (gap);
                envCard = row.removeFromLeft (envW);
                row.removeFromLeft (gap);
                fxCard = row;

                // Engine card: wave segments + mono on top, 4 knobs on bottom
                {
                    auto c = engineCard.reduced (10, 8);
                    c.removeFromTop (22);
                    auto top = c.removeFromTop (44);
                    monoSw.setBounds (top.removeFromRight (78).withSizeKeepingCentre (74, 24));
                    top.removeFromRight (6);
                    waveSeg.setBounds (top);
                    c.removeFromTop (8);
                    auto kw = c.getWidth() / 4;
                    toneK.setBounds   (c.removeFromLeft (kw).withSizeKeepingCentre (jmin (kw, 66), jmin (c.getHeight(), 86)));
                    detuneK.setBounds (c.removeFromLeft (kw).withSizeKeepingCentre (jmin (kw, 66), jmin (c.getHeight(), 86)));
                    subK.setBounds    (c.removeFromLeft (kw).withSizeKeepingCentre (jmin (kw, 66), jmin (c.getHeight(), 86)));
                    glideK.setBounds  (c.withSizeKeepingCentre (jmin (c.getWidth(), 66), jmin (c.getHeight(), 86)));
                }

                // Filter card: big cutoff on top, res & env on bottom
                {
                    auto c = filterCard.reduced (10, 8);
                    c.removeFromTop (22);
                    auto top = c.removeFromTop (c.getHeight() / 2);
                    cutoffK.setBounds (top.withSizeKeepingCentre (86, jmin (top.getHeight(), 92)));
                    auto half = c.getWidth() / 2;
                    resK.setBounds  (c.removeFromLeft (half).withSizeKeepingCentre (jmin (half, 68), jmin (c.getHeight(), 82)));
                    fenvK.setBounds (c.withSizeKeepingCentre (jmin (c.getWidth(), 68), jmin (c.getHeight(), 82)));
                }

                // Envelope card: 2x2 ADSR grid
                {
                    auto c = envCard.reduced (10, 8);
                    c.removeFromTop (22);
                    auto top = c.removeFromTop (c.getHeight() / 2);
                    auto half = top.getWidth() / 2;
                    attK.setBounds (top.removeFromLeft (half).withSizeKeepingCentre (jmin (half, 74), jmin (top.getHeight(), 84)));
                    decK.setBounds (top.withSizeKeepingCentre (jmin (top.getWidth(), 74), jmin (top.getHeight(), 84)));
                    auto halfB = c.getWidth() / 2;
                    susK.setBounds (c.removeFromLeft (halfB).withSizeKeepingCentre (jmin (halfB, 74), jmin (c.getHeight(), 84)));
                    relK.setBounds (c.withSizeKeepingCentre (jmin (c.getWidth(), 74), jmin (c.getHeight(), 84)));
                }

                // FX & Space card: Drive & Chorus on top, Space centered below
                {
                    auto c = fxCard.reduced (10, 8);
                    c.removeFromTop (22);
                    auto top = c.removeFromTop (c.getHeight() / 2);
                    auto half = top.getWidth() / 2;
                    driveK.setBounds  (top.removeFromLeft (half).withSizeKeepingCentre (jmin (half, 70), jmin (top.getHeight(), 84)));
                    chorusK.setBounds (top.withSizeKeepingCentre (jmin (top.getWidth(), 70), jmin (top.getHeight(), 84)));
                    spaceK.setBounds  (c.withSizeKeepingCentre (78, jmin (c.getHeight(), 86)));
                }
            }

        private:
            KordSynth& synth;
            SynthDisplay display;
            MiniKeyboard keyboard;
            ui::Segments modeBar, waveSeg;
            ui::Knob toneK, detuneK, subK, glideK;
            ui::Switch monoSw;
            ui::Knob cutoffK, resK, fenvK;
            ui::Knob attK, decK, susK, relK;
            ui::Knob driveK, chorusK, spaceK;
            Rectangle<int> engineCard, filterCard, envCard, fxCard;
        };
    }

    AudioProcessorEditor* KordSynth::createEditor()
    {
        return new SynthEditor (*this);
    }

    static Registration regSynth ({ "synth", "KRD - Synth", "Instrument",
                                    [] { return std::make_unique<KordSynth>(); }, true });
}
