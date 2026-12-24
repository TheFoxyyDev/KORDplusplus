#include "KordRegistry.h"
#include "KordUI.h"
#include "KordViews.h"
#include "SignatureViews2.h"
#include "KordHelpers.h"

// KORD's colour: Saturator, Distortion, Exciter, Filter and Transient.
namespace kord
{
    using namespace juce;
    using Presets = Array<std::pair<String, std::function<void (KordProcessor&)>>>;

    namespace
    {
        void addPreset (Presets& list, const char* name, std::function<void (KordProcessor&)> f)   { list.add ({ String (name), std::move (f) }); }

        // Keeps the output as loud as the input (for drive knobs), measured over ~300 ms.
        struct AutoGain
        {
            float inPow = 1e-6f, outPow = 1e-6f, gain = 1.0f, c = 0.0001f;
            void reset (double sr)   { inPow = outPow = 1e-6f; gain = 1.0f; c = dyn::coef (300.0, sr); }
            inline void measure (float in, float out)
            {
                inPow += c * (in * in - inPow);
                outPow += c * (out * out - outPow);
            }
            inline float next()
            {
                auto target = jlimit (0.06f, 4.0f, std::sqrt (inPow / jmax (1e-9f, outPow)));
                gain += 0.002f * (target - gain);
                return gain;
            }
        };

        // 2x oversampling around a per-sample function, for the shapers.
        struct Oversampled
        {
            std::unique_ptr<juce::dsp::Oversampling<float>> os;
            void prepare (int channels, int block)
            {
                os = std::make_unique<juce::dsp::Oversampling<float>> ((size_t) jmax (1, channels), 1,
                                                                      juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, false);
                os->initProcessing ((size_t) block);
            }
            template <typename Fn> void run (AudioBuffer<float>& b, int n, Fn&& perSample)
            {
                juce::dsp::AudioBlock<float> block (b.getArrayOfWritePointers(), (size_t) b.getNumChannels(), (size_t) n);
                auto up = os->processSamplesUp (block);
                for (size_t c = 0; c < up.getNumChannels(); ++c)
                {
                    auto* d = up.getChannelPointer (c);
                    for (size_t i = 0; i < up.getNumSamples(); ++i) d[i] = perSample ((int) c, d[i]);
                }
                os->processSamplesDown (block);
            }
            int latency() const   { return os ? (int) std::round (os->getLatencyInSamples()) : 0; }
        };
    }

    //==========================================================================
    // KRD - Saturator
    class Saturator final : public KordProcessor
    {
    public:
        Saturator() : KordProcessor ("KRD - Saturator", { true, true, true }) {}
        String tagline() const override   { return "Tape, tube and warm saturation"; }
        Colour accent() const override    { return Colour (0xffffa14d); }
        AudioProcessorEditor* createEditor() override;

        static float shape (int mode, float x)
        {
            switch (mode)
            {
                case 0:  return std::tanh (x + 0.08f) - std::tanh (0.08f);                          // Tape: soft, a touch asymmetric
                case 1:  return x >= 0 ? std::tanh (x * 1.2f) / 1.2f * 1.1f : x / (1.0f + std::abs (x) * 0.6f);   // Tube: even harmonics
                default: { auto y = jlimit (-1.5f, 1.5f, x); return y - y * y * y / 6.75f; }         // Warm: gentle cubic
            }
        }
        float curve (float x) const
        {
            auto d = Decibels::decibelsToGain (value ("drive"));
            return shape (roundToInt (value ("mode")), x * d) / jmax (1.0f, shape (roundToInt (value ("mode")), d));
        }

        Presets factoryPresets() override
        {
            Presets l;
            addPreset (l, "Vocal: warm tape", [] (KordProcessor& p) { dyn::put (p, "mode", 0); dyn::put (p, "drive", 8); dyn::put (p, "tone", -1.5f); dyn::put (p, "mix", 60); });
            addPreset (l, "808: tube grit", [] (KordProcessor& p) { dyn::put (p, "mode", 1); dyn::put (p, "drive", 14); dyn::put (p, "tone", 1); });
            addPreset (l, "Mix bus: glue", [] (KordProcessor& p) { dyn::put (p, "mode", 2); dyn::put (p, "drive", 4); dyn::put (p, "tone", 0); dyn::put (p, "mix", 100); });
            return l;
        }

    protected:
        void addParameters (Layout& l) override
        {
            dyn::addChoice (l, "mode", "Mode", { "Tape", "Tube", "Warm" }, 0);
            dyn::addFloat (l, "drive", "Drive", 0, 30, 6, "dB");
            dyn::addFloat (l, "tone", "Tone", -6, 6, 0, "dB");
            dyn::addBool (l, "auto", "Auto gain", true);
        }
        void prepare (double rate, int block, int ch) override
        {
            ovs.prepare (ch, block);
            setLatencySamples (ovs.latency());
            ag.reset (rate);
            for (auto& f : tilt) f.reset();
            tiltDb = 99;
        }
        void process (AudioBuffer<float>& b, int n) override
        {
            auto mode = roundToInt (value ("mode"));
            auto d = Decibels::decibelsToGain (value ("drive"));
            auto tone = value ("tone");
            if (std::abs (tone - tiltDb) > 0.01f)
            {
                tiltDb = tone;
                for (auto& f : tilt) f.c = dsp::make (Shape::highShelf, 2500.0, tone, 0.6, sr);
            }
            auto chans = jmin (2, b.getNumChannels());
            AudioBuffer<float> dry (chans, n);
            for (int c = 0; c < chans; ++c) dry.copyFrom (c, 0, b, c, 0, n);
            ovs.run (b, n, [&] (int, float x) { return shape (mode, x * d); });
            auto autoOn = value ("auto") > 0.5f;
            for (int i = 0; i < n; ++i)
            {
                float in = 0, out = 0;
                for (int c = 0; c < chans; ++c)
                {
                    auto y = tilt[c].process (b.getSample (c, i));
                    b.setSample (c, i, y);
                    in += dry.getSample (c, i); out += y;
                }
                ag.measure (in, out);
                auto g = autoOn ? ag.next() : 1.0f;
                for (int c = 0; c < chans; ++c) b.setSample (c, i, b.getSample (c, i) * g);
            }
        }
    private:
        Oversampled ovs;
        AutoGain ag;
        dsp::Biquad tilt[2];
        float tiltDb = 99;
    };

    AudioProcessorEditor* Saturator::createEditor()
    {
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::make_unique<ui::SaturatorView> (*this, [this] (float x) { return curve (x); }), {
            { "Saturation", { { K::segments, "mode", "Mode", false, "Tape: smooth. Tube: thicker, adds even harmonics. Warm: the gentlest." },
                              { K::bigKnob, "drive", "Drive" } }, 1.5f },
            { "Tone", { { K::knob, "tone", "Tone", true, "Darker or brighter after the saturation" }, { K::toggle, "auto", "Auto gain", false, "Keeps the level the same, so you hear only the colour" } }, 1.1f },
        }, 960, 600);
    }

    //==========================================================================
    // KRD - Distortion
    class Distortion final : public KordProcessor
    {
    public:
        Distortion() : KordProcessor ("KRD - Distortion", { true, true, true }) {}
        String tagline() const override   { return "Overdrive, fuzz, rectify and bitcrush"; }
        Colour accent() const override    { return Colour (0xffff5a5a); }
        AudioProcessorEditor* createEditor() override;

        static float shape (int mode, float x, float bits)
        {
            switch (mode)
            {
                case 0:  return std::tanh (x);                                                   // Overdrive
                case 1:  { auto h = jlimit (-1.0f, 1.0f, x); return 0.6f * h + 0.4f * (x >= 0 ? 1.0f : -1.0f) * jmin (1.0f, std::abs (x) * 3.0f); }   // Fuzz
                case 2:  return std::tanh (std::abs (x) * 1.4f) * 1.4f - 0.5f;                   // Rectify: an octave up
                default: { auto steps = std::pow (2.0f, bits - 1.0f); return std::round (jlimit (-1.0f, 1.0f, x) * steps) / steps; }   // Crush
            }
        }
        float curve (float x) const
        {
            auto d = Decibels::decibelsToGain (value ("drive"));
            return shape (roundToInt (value ("mode")), x * d, value ("bits"));
        }

        Presets factoryPresets() override
        {
            Presets l;
            addPreset (l, "Vocal: radio grit", [] (KordProcessor& p) { dyn::put (p, "mode", 0); dyn::put (p, "drive", 18); dyn::put (p, "tone", 3500); dyn::put (p, "mix", 35); });
            addPreset (l, "808: fuzz", [] (KordProcessor& p) { dyn::put (p, "mode", 1); dyn::put (p, "drive", 20); dyn::put (p, "tone", 6000); dyn::put (p, "mix", 70); });
            addPreset (l, "Lo-fi crush", [] (KordProcessor& p) { dyn::put (p, "mode", 3); dyn::put (p, "bits", 6); dyn::put (p, "down", 4); dyn::put (p, "tone", 9000); });
            return l;
        }

    protected:
        void addParameters (Layout& l) override
        {
            dyn::addChoice (l, "mode", "Mode", { "Drive", "Fuzz", "Rectify", "Crush" }, 0);
            dyn::addFloat (l, "drive", "Drive", 0, 40, 12, "dB");
            dyn::addFloat (l, "tone", "Tone", 500, 20000, 12000, "Hz", 4000.0f, 1.0f);
            dyn::addFloat (l, "bits", "Bits", 2, 16, 8, "", 0.0f, 0.1f);
            dyn::addFloat (l, "down", "Downsample", 1, 32, 1, "x", 4.0f, 1.0f);
            dyn::addBool (l, "auto", "Auto gain", true);
        }
        void prepare (double rate, int block, int ch) override
        {
            ovs.prepare (ch, block);
            setLatencySamples (ovs.latency());
            ag.reset (rate);
            for (auto& f : lp) f.reset();
            lpHz = 0;
            hold[0] = hold[1] = 0; holdCount = 0;
        }
        void process (AudioBuffer<float>& b, int n) override
        {
            auto mode = roundToInt (value ("mode"));
            auto d = Decibels::decibelsToGain (value ("drive"));
            auto bits = value ("bits");
            auto down = jmax (1, roundToInt (value ("down")));
            auto hz = value ("tone");
            if (std::abs (hz - lpHz) > 0.5f) { lpHz = hz; for (auto& f : lp) f.c = dsp::make (Shape::highCut, hz, 0, 0.707, sr); }
            auto chans = jmin (2, b.getNumChannels());
            AudioBuffer<float> dry (chans, n);
            for (int c = 0; c < chans; ++c) dry.copyFrom (c, 0, b, c, 0, n);

            if (mode == 3)
            {
                // Crush runs at the plain rate: the downsampling is the point.
                for (int i = 0; i < n; ++i)
                {
                    if (holdCount++ % down == 0)
                        for (int c = 0; c < chans; ++c) hold[c] = shape (3, b.getSample (c, i) * d, bits);
                    for (int c = 0; c < chans; ++c) b.setSample (c, i, hold[c]);
                }
            }
            else
                ovs.run (b, n, [&] (int, float x) { return shape (mode, x * d, bits); });

            auto autoOn = value ("auto") > 0.5f;
            for (int i = 0; i < n; ++i)
            {
                float in = 0, out = 0;
                for (int c = 0; c < chans; ++c)
                {
                    auto y = lp[c].process (b.getSample (c, i));
                    b.setSample (c, i, y);
                    in += dry.getSample (c, i); out += y;
                }
                ag.measure (in, out);
                auto g = autoOn ? ag.next() : 1.0f;
                for (int c = 0; c < chans; ++c) b.setSample (c, i, b.getSample (c, i) * g);
            }
        }
    private:
        Oversampled ovs;
        AutoGain ag;
        dsp::Biquad lp[2];
        float lpHz = 0, hold[2] {};
        int holdCount = 0;
    };

    AudioProcessorEditor* Distortion::createEditor()
    {
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::make_unique<ui::DistortionView> (*this, [this] (float x) { return curve (x); }), {
            { "Distortion", { { K::segments, "mode", "Mode" }, { K::bigKnob, "drive", "Drive" } }, 1.5f },
            { "Tone", { { K::knob, "tone", "Tone", false, "Cuts the fizz above this" }, { K::toggle, "auto", "Auto gain" } }, 1.0f },
            { "Crush", { { K::knob, "bits", "Bits" }, { K::knob, "down", "Rate", false, "Downsample: hold every Nth sample (Crush mode)" } }, 1.0f },
        }, 1040, 620);
    }

    //==========================================================================
    // KRD - Exciter: adds harmonics only above a frequency, for air and presence.
    class Exciter final : public KordProcessor
    {
    public:
        Exciter() : KordProcessor ("KRD - Exciter", { false, true, false }) {}
        String tagline() const override   { return "Air and presence from harmonics"; }
        Colour accent() const override    { return Colour (0xfffff07a); }
        AudioProcessorEditor* createEditor() override;

        Presets factoryPresets() override
        {
            Presets l;
            addPreset (l, "Vocal air", [] (KordProcessor& p) { dyn::put (p, "freq", 6000); dyn::put (p, "amount", 30); dyn::put (p, "drive", 8); dyn::put (p, "odd", 30); });
            addPreset (l, "Presence", [] (KordProcessor& p) { dyn::put (p, "freq", 2500); dyn::put (p, "amount", 20); dyn::put (p, "drive", 6); dyn::put (p, "odd", 50); });
            addPreset (l, "Dull beat: open it up", [] (KordProcessor& p) { dyn::put (p, "freq", 4000); dyn::put (p, "amount", 25); dyn::put (p, "drive", 10); dyn::put (p, "odd", 20); });
            return l;
        }
        // For the display: roughly where the added harmonics sit.
        float response (float hz) const
        {
            auto f = value ("freq");
            auto amt = value ("amount") * 0.01f;
            auto above = jlimit (0.0f, 1.0f, (std::log2 (hz / f) + 1.0f) / 1.5f);
            return 9.0f * amt * above;
        }

    protected:
        void addParameters (Layout& l) override
        {
            dyn::addFloat (l, "freq", "Frequency", 1000, 12000, 5000, "Hz", 4000.0f, 1.0f);
            dyn::addFloat (l, "amount", "Amount", 0, 100, 25, "%");
            dyn::addFloat (l, "drive", "Drive", 0, 24, 8, "dB");
            dyn::addFloat (l, "odd", "Odd / even", 0, 100, 30, "%");
        }
        void prepare (double, int, int) override   { for (auto& f : hp) f.reset(); for (auto& f : hp2) f.reset(); hz = 0; }
        void process (AudioBuffer<float>& b, int n) override
        {
            auto f = value ("freq");
            if (std::abs (f - hz) > 0.5f)
            {
                hz = f;
                for (auto& x : hp) x.c = dsp::make (Shape::lowCut, f, 0, 0.707, sr);
                for (auto& x : hp2) x.c = dsp::make (Shape::lowCut, f, 0, 0.707, sr);
            }
            auto amt = value ("amount") * 0.01f;
            auto d = Decibels::decibelsToGain (value ("drive"));
            auto odd = value ("odd") * 0.01f;
            for (int c = 0; c < jmin (2, b.getNumChannels()); ++c)
            {
                auto* x = b.getWritePointer (c);
                for (int i = 0; i < n; ++i)
                {
                    auto band = hp[c].process (x[i]);
                    auto drv = band * d;
                    auto even = std::abs (std::tanh (drv));   // full-wave: 2nd harmonic (its DC goes in the next high-pass)
                    auto o = std::tanh (drv) - drv * 0.5f;                                  // odd: 3rd and up
                    auto harm = hp2[c].process ((1.0f - odd) * even + odd * o) / jmax (1.0f, d * 0.5f);
                    x[i] += harm * amt * 1.5f;
                }
            }
        }
    private:
        dsp::Biquad hp[2], hp2[2];
        float hz = 0;
    };

    AudioProcessorEditor* Exciter::createEditor()
    {
        auto view = std::make_unique<ui::SparkView> (*this, [this] (float f) { return response (f); });
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::move (view), {
            { "Where", { { K::bigKnob, "freq", "Frequency", false, "Harmonics are added only above this" } }, 0.8f },
            { "How much", { { K::bigKnob, "amount", "Amount" }, { K::knob, "drive", "Drive" }, { K::knob, "odd", "Odd / even", false, "Even: smooth and sweet. Odd: edgier, more bite." } }, 1.8f },
        }, 960, 600);
    }

    //==========================================================================
    // KRD - Filter: a resonant filter with a tempo-synced sweep.
    class Filter final : public KordProcessor
    {
    public:
        Filter() : KordProcessor ("KRD - Filter", { false, true, true }) {}
        String tagline() const override   { return "Resonant filter with a synced sweep"; }
        Colour accent() const override    { return Colour (0xff5ad1c8); }
        AudioProcessorEditor* createEditor() override;

        static constexpr float syncBeats[] = { 0.25f, 0.5f, 1.0f, 2.0f, 4.0f, 8.0f, 16.0f };   // 1/16 .. 4 bars

        Presets factoryPresets() override
        {
            Presets l;
            addPreset (l, "Intro: muffled beat", [] (KordProcessor& p) { dyn::put (p, "type", 0); dyn::put (p, "cutoff", 600); dyn::put (p, "res", 25); dyn::put (p, "depth", 0); });
            addPreset (l, "Telephone vocal", [] (KordProcessor& p) { dyn::put (p, "type", 2); dyn::put (p, "cutoff", 1500); dyn::put (p, "res", 45); dyn::put (p, "depth", 0); });
            addPreset (l, "Wobble (1/4)", [] (KordProcessor& p) { dyn::put (p, "type", 0); dyn::put (p, "cutoff", 900); dyn::put (p, "res", 60); dyn::put (p, "depth", 3); dyn::put (p, "rate", 2); });
            addPreset (l, "Build-up sweep (4 bars)", [] (KordProcessor& p) { dyn::put (p, "type", 1); dyn::put (p, "cutoff", 200); dyn::put (p, "res", 35); dyn::put (p, "depth", 4); dyn::put (p, "rate", 6); dyn::put (p, "wave", 1); });
            return l;
        }

        float lfoAt (float ph) const
        {
            return roundToInt (value ("wave")) == 0 ? std::sin (MathConstants<float>::twoPi * ph) : ph * 2.0f - 1.0f;
        }
        float cutoffNow() const   { return value ("cutoff") * std::pow (2.0f, value ("depth") * lfoAt (phase.load())); }
        float response (float hz) const
        {
            auto t = roundToInt (value ("type"));
            auto q = 0.5f + value ("res") * 0.01f * 9.5f;
            const Shape shapes[] = { Shape::highCut, Shape::lowCut, Shape::bandPass, Shape::notch };
            auto c = dsp::make (shapes[jlimit (0, 3, t)], jlimit (20.0f, 20000.0f, cutoffNow()), 0, q, 48000.0);
            auto db = (float) c.magnitudeDb (hz, 48000.0);
            return value ("slope") > 0.5f ? db * 2.0f : db;
        }
        std::atomic<float> phase { 0 };

    protected:
        void addParameters (Layout& l) override
        {
            dyn::addChoice (l, "type", "Type", { "Low pass", "High pass", "Band", "Notch" }, 0);
            dyn::addFloat (l, "cutoff", "Cutoff", 20, 20000, 2000, "Hz", 1000.0f, 1.0f);
            dyn::addFloat (l, "res", "Resonance", 0, 100, 20, "%");
            dyn::addChoice (l, "slope", "Slope", { "12 dB", "24 dB" }, 1);
            dyn::addFloat (l, "drive", "Drive", 0, 24, 0, "dB");
            dyn::addFloat (l, "depth", "Sweep", 0, 4, 0, "oct");
            dyn::addChoice (l, "rate", "Rate", { "1/16", "1/8", "1/4", "1/2", "1 bar", "2 bars", "4 bars" }, 2);
            dyn::addChoice (l, "wave", "Shape", { "Sine", "Ramp" }, 0);
        }
        void prepare (double rate, int, int) override
        {
            for (auto& s : svf) s.reset();
            cut.reset (value ("cutoff"), rate, 15.0);
            ph = 0;
        }
        void process (AudioBuffer<float>& b, int n) override
        {
            auto type = roundToInt (value ("type"));
            auto res = value ("res") * 0.01f;
            auto k = 2.0f - 1.96f * res;   // damping: 2 (none) .. 0.04 (screams)
            auto stages = value ("slope") > 0.5f ? 2 : 1;
            auto drive = Decibels::decibelsToGain (value ("drive"));
            auto depth = value ("depth");
            auto beats = syncBeats[jlimit (0, 6, roundToInt (value ("rate")))];
            auto inc = (float) (dyn::hostBpm (*this) / 60.0 / beats / sr);
            auto base = value ("cutoff");
            auto chans = jmin (2, b.getNumChannels());
            for (int i = 0; i < n; ++i)
            {
                ph += inc; if (ph >= 1.0f) ph -= 1.0f;
                auto hz = cut.next (base) * (depth > 0.001f ? std::pow (2.0f, depth * lfoAt (ph)) : 1.0f);
                auto g = std::tan (MathConstants<float>::pi * jlimit (20.0f, (float) sr * 0.45f, hz) / (float) sr);
                for (int c = 0; c < chans; ++c)
                {
                    auto x = b.getSample (c, i);
                    if (drive > 1.001f) x = std::tanh (x * drive) / std::tanh (drive);
                    for (int s = 0; s < stages; ++s)
                        x = svf[c * 2 + s].process (x, g, k, type);
                    b.setSample (c, i, x);
                }
            }
            phase.store (ph, std::memory_order_relaxed);
        }
    private:
        // Topology-preserving state-variable filter (Zavalishin).
        struct Svf
        {
            float s1 = 0, s2 = 0;
            void reset() { s1 = s2 = 0; }
            inline float process (float x, float g, float k, int type)
            {
                auto hp = (x - (k + g) * s1 - s2) / (1.0f + g * (k + g));
                auto bp = g * hp + s1;  s1 = g * hp + bp;
                auto lp = g * bp + s2;  s2 = g * bp + lp;
                switch (type) { case 0: return lp; case 1: return hp; case 2: return bp * k; default: return x - k * bp; }
            }
        };
        Svf svf[4];
        dyn::Smooth cut;
        float ph = 0;
    };

    AudioProcessorEditor* Filter::createEditor()
    {
        auto view = std::make_unique<ui::FilterPadView> (*this, [this] (float f) { return response (f); });
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::move (view), {
            { "Filter", { { K::segments, "type", "Type" }, { K::bigKnob, "cutoff", "Cutoff" }, { K::knob, "res", "Resonance" } }, 2.2f },
            { "Character", { { K::segments, "slope", "Slope" }, { K::knob, "drive", "Drive" } }, 1.2f },
            { "Sweep (follows the tempo)", { { K::knob, "depth", "Amount", false, "How far the sweep moves the cutoff, in octaves (0 = off)" },
                                             { K::segments, "rate", "Rate" }, { K::segments, "wave", "Shape" } }, 2.6f },
        }, 1180, 640);
    }

    //==========================================================================
    // KRD - Transient: more or less attack and sustain, independent of level.
    class Transient final : public KordProcessor
    {
    public:
        Transient() : KordProcessor ("KRD - Transient", { false, true, true }) {}
        String tagline() const override   { return "Shape attack and sustain"; }
        Colour accent() const override    { return Colour (0xff8fd14f); }
        AudioProcessorEditor* createEditor() override;

        Presets factoryPresets() override
        {
            Presets l;
            addPreset (l, "Drums: more snap", [] (KordProcessor& p) { dyn::put (p, "attack", 6); dyn::put (p, "sustain", -2); });
            addPreset (l, "Drums: tighter room", [] (KordProcessor& p) { dyn::put (p, "attack", 0); dyn::put (p, "sustain", -8); });
            addPreset (l, "Vocal: softer consonants", [] (KordProcessor& p) { dyn::put (p, "attack", -4); dyn::put (p, "sustain", 0); });
            addPreset (l, "808: longer tail", [] (KordProcessor& p) { dyn::put (p, "attack", 2); dyn::put (p, "sustain", 6); });
            return l;
        }

    protected:
        void addParameters (Layout& l) override
        {
            dyn::addFloat (l, "attack", "Attack", -12, 12, 0, "dB");
            dyn::addFloat (l, "sustain", "Sustain", -12, 12, 0, "dB");
            dyn::addFloat (l, "speed", "Speed", 0, 100, 50, "%");
        }
        void prepare (double, int, int) override   { fast = slow = sus = 0; g = 0; }
        void process (AudioBuffer<float>& b, int n) override
        {
            auto speed = value ("speed") * 0.01f;
            auto fastC = dyn::coef (0.4 + (1.0 - speed) * 2.0, sr);
            auto slowC = dyn::coef (15.0 + (1.0 - speed) * 40.0, sr);
            auto relC = dyn::coef (60.0 + (1.0 - speed) * 200.0, sr);
            auto atk = value ("attack"), su = value ("sustain");
            auto chans = jmin (2, b.getNumChannels());
            float maxDev = 0;
            for (int i = 0; i < n; ++i)
            {
                float a = 0;
                for (int c = 0; c < chans; ++c) a = jmax (a, std::abs (b.getSample (c, i)));
                fast += fastC * (a - fast);
                slow += slowC * (a - slow);
                sus = a > sus ? sus + slowC * (a - sus) : sus + relC * (a - sus);
                // Attack: how far the fast envelope is above the slow one. Sustain: how far the
                // held envelope is above the slow one after the hit.
                auto fd = Decibels::gainToDecibels (fast + 1e-6f) - Decibels::gainToDecibels (slow + 1e-6f);
                auto sd = Decibels::gainToDecibels (sus + 1e-6f) - Decibels::gainToDecibels (fast + 1e-6f);
                auto transient = jlimit (0.0f, 1.0f, fd / 6.0f);
                auto tail = jlimit (0.0f, 1.0f, sd / 6.0f);
                auto target = atk * transient + su * tail;
                g += 0.05f * (target - g);
                maxDev = jmax (maxDev, std::abs (g));
                auto gain = Decibels::decibelsToGain (g);
                for (int c = 0; c < chans; ++c) b.setSample (c, i, b.getSample (c, i) * gain);
            }
            reportGainReduction (maxDev);
        }
    private:
        float fast = 0, slow = 0, sus = 0, g = 0;
    };

    AudioProcessorEditor* Transient::createEditor()
    {
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::make_unique<ui::TransientView> (*this), {
            { "Shape", { { K::bigKnob, "attack", "Attack", true, "Up: more punch and snap. Down: softer hits." },
                         { K::bigKnob, "sustain", "Sustain", true, "Up: longer tails and more room. Down: tighter, drier." } }, 1.6f },
            { "Detection", { { K::knob, "speed", "Speed", false, "Faster catches shorter hits (hi-hats); slower suits kicks and 808s" } }, 0.8f },
        }, 960, 600);
    }

    static Registration satReg ({ "saturator", "KRD - Saturator", "Color", [] { return std::make_unique<Saturator>(); } });
    static Registration distReg ({ "distortion", "KRD - Distortion", "Color", [] { return std::make_unique<Distortion>(); } });
    static Registration excReg ({ "exciter", "KRD - Exciter", "Color", [] { return std::make_unique<Exciter>(); } });
    static Registration filtReg ({ "filter", "KRD - Filter", "Filter", [] { return std::make_unique<Filter>(); } });
    static Registration transReg ({ "transient", "KRD - Transient", "Dynamics", [] { return std::make_unique<Transient>(); } });
}
