#include "KordRegistry.h"
#include "KordUI.h"
#include "Biquad.h"
#include "KordHelpers.h"
#include "SignatureViews2.h"

// KORD's dynamics: Kompressor, Glue, De-esser, Limiter (with true peak) and Klipper.
namespace kord
{
    using namespace juce;
    using kord::dsp::Shape;

    //==========================================================================
    // KRD - Kompressor
    class Kompressor final : public KordProcessor
    {
    public:
        Kompressor() : KordProcessor ("KRD - Kompressor", { true, true, true, 100.0f, true }) {}
        String tagline() const override   { return "Compressor with three characters"; }
        Colour accent() const override    { return Colour (0xffffb84d); }
        AudioProcessorEditor* createEditor() override;

        Array<std::pair<String, std::function<void (KordProcessor&)>>> factoryPresets() override
        {
            Array<std::pair<String, std::function<void (KordProcessor&)>>> list;
            auto add = [&list] (const char* n, std::function<void (KordProcessor&)> f) { list.add ({ String (n), std::move (f) }); };
            add ("Vocal: steady (smooth 4:1)", [] (KordProcessor& p) { dyn::put (p, "thr", -24); dyn::put (p, "ratio", 4); dyn::put (p, "att", 8); dyn::put (p, "rel", 120); dyn::put (p, "char", 2); dyn::put (p, "makeup", 6); dyn::put (p, "schpf", 90); });
            add ("Vocal: rap upfront (punch 6:1)", [] (KordProcessor& p) { dyn::put (p, "thr", -26); dyn::put (p, "ratio", 6); dyn::put (p, "att", 3); dyn::put (p, "rel", 60); dyn::put (p, "char", 1); dyn::put (p, "makeup", 8); dyn::put (p, "schpf", 120); });
            add ("Drums: snap", [] (KordProcessor& p) { dyn::put (p, "thr", -20); dyn::put (p, "ratio", 4); dyn::put (p, "att", 25); dyn::put (p, "rel", 80); dyn::put (p, "char", 1); dyn::put (p, "makeup", 4); });
            add ("Parallel smash (50% mix)", [] (KordProcessor& p) { dyn::put (p, "thr", -40); dyn::put (p, "ratio", 20); dyn::put (p, "att", 1); dyn::put (p, "rel", 80); dyn::put (p, "makeup", 14); dyn::put (p, "mix", 50); });
            add ("808: hold it in place", [] (KordProcessor& p) { dyn::put (p, "thr", -18); dyn::put (p, "ratio", 3); dyn::put (p, "att", 30); dyn::put (p, "rel", 200); dyn::put (p, "char", 0); dyn::put (p, "makeup", 3); });
            return list;
        }

        float staticOut (float in) const
        {
            return in - dyn::reduction (in, value ("thr"), value ("ratio"), value ("knee")) + makeupDb();
        }
        float makeupDb() const
        {
            return value ("auto") > 0.5f ? jmin (24.0f, dyn::reduction (-6.0f, value ("thr"), value ("ratio"), value ("knee")) * 0.6f) : value ("makeup");
        }

    protected:
        void addParameters (Layout& l) override
        {
            dyn::addFloat (l, "thr", "Threshold", -60, 0, -18, "dB");
            dyn::addFloat (l, "ratio", "Ratio", 1, 20, 4, ":1", 4.0f);
            dyn::addFloat (l, "att", "Attack", 0.1f, 100, 10, "ms", 10.0f);
            dyn::addFloat (l, "rel", "Release", 10, 1000, 120, "ms", 120.0f);
            dyn::addFloat (l, "knee", "Knee", 0, 12, 4, "dB");
            dyn::addChoice (l, "char", "Character", { "Clean", "Punch", "Smooth" }, 0);
            dyn::addFloat (l, "makeup", "Makeup", 0, 24, 0, "dB");
            dyn::addBool (l, "auto", "Auto makeup", false);
            dyn::addFloat (l, "schpf", "Sidechain HPF", 0, 300, 0, "Hz");
            dyn::addBool (l, "autorel", "Auto release", false);
            dyn::addChoice (l, "key", "Key", { "This track", "Sidechain" }, 0);
        }
        void prepare (double rate, int, int) override   { comp.sr = rate; comp.reset(); comp.scHz = -1; }
        void process (AudioBuffer<float>& b, int n) override
        {
            comp.setSidechainHpf (value ("schpf"));
            auto thr = value ("thr"), ratio = value ("ratio"), knee = value ("knee"), att = value ("att"), rel = value ("rel");
            auto ch = roundToInt (value ("char"));
            auto ar = value ("autorel") > 0.5f;
            auto mk = Decibels::decibelsToGain (makeupDb());
            auto* l = b.getWritePointer (0);
            auto* r = b.getNumChannels() > 1 ? b.getWritePointer (1) : nullptr;
            float maxGr = 0;
            auto useSc = roundToInt (value ("key")) == 1 && sidechainL != nullptr;
            for (int i = 0; i < n; ++i)
            {
                auto kl = useSc ? sidechainL[i] : l[i], kr = useSc ? sidechainR[i] : (r != nullptr ? r[i] : l[i]);
                auto gain = comp.process (kl, kr, thr, ratio, knee, att, rel, ch, ar);
                maxGr = jmax (maxGr, comp.g);
                l[i] *= gain * mk;
                if (r != nullptr) r[i] *= gain * mk;
            }
            reportGainReduction (maxGr);
        }
    private:
        dyn::Compressor comp;
    };

    AudioProcessorEditor* Kompressor::createEditor()
    {
        auto view = std::make_unique<ui::CompressorView> (*this, [this] (float in) { return staticOut (in); });
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::move (view), {
            { "Compression", { { K::bigKnob, "thr", "Threshold" }, { K::knob, "ratio", "Ratio" }, { K::knob, "knee", "Knee" } }, 1.3f },
            { "Timing", { { K::knob, "att", "Attack" }, { K::knob, "rel", "Release" }, { K::segments, "char", "Character", false,
                            "Clean: even. Punch: lets the hit through first. Smooth: slower, like an opto (CLA-2A style)." } }, 1.4f },
            { "Output and sidechain", { { K::toggle, "auto", "Auto makeup" }, { K::toggle, "autorel", "Auto release" },
                                        { K::knob, "makeup", "Makeup" }, { K::knob, "schpf", "SC HPF", false, "Ignore lows when detecting (so the 808 or plosives don't pump it)" },
                                        { K::segments, "key", "Key", false, "Sidechain: duck to another track. Pick it in the mixer: right-click this slot, Sidechain from." } }, 2.0f },
        }, 1180, 640);
    }

    //==========================================================================
    // KRD - Glue: a bus compressor with stepped controls.
    class Glue final : public KordProcessor
    {
    public:
        Glue() : KordProcessor ("KRD - Glue", { true, true, true, 100.0f, true }) {}
        String tagline() const override   { return "Bus compressor"; }
        Colour accent() const override    { return Colour (0xff5ee68a); }
        AudioProcessorEditor* createEditor() override;

        static constexpr float ratios[] = { 2.0f, 4.0f, 10.0f };
        static constexpr float attacks[] = { 0.1f, 0.3f, 1.0f, 3.0f, 10.0f, 30.0f };
        static constexpr float releases[] = { 100.0f, 300.0f, 600.0f, 1200.0f, -1.0f };

        Array<std::pair<String, std::function<void (KordProcessor&)>>> factoryPresets() override
        {
            Array<std::pair<String, std::function<void (KordProcessor&)>>> list;
            auto add = [&list] (const char* n, std::function<void (KordProcessor&)> f) { list.add ({ String (n), std::move (f) }); };
            add ("Mix bus: 2 dB of glue", [] (KordProcessor& p) { dyn::put (p, "thr", -14); dyn::put (p, "ratio", 0); dyn::put (p, "att", 4); dyn::put (p, "rel", 4); dyn::put (p, "makeup", 2); dyn::put (p, "schpf", 1); });
            add ("Drum bus: punch", [] (KordProcessor& p) { dyn::put (p, "thr", -20); dyn::put (p, "ratio", 1); dyn::put (p, "att", 4); dyn::put (p, "rel", 0); dyn::put (p, "makeup", 4); });
            add ("Vocal bus: together", [] (KordProcessor& p) { dyn::put (p, "thr", -16); dyn::put (p, "ratio", 0); dyn::put (p, "att", 3); dyn::put (p, "rel", 1); dyn::put (p, "makeup", 2); dyn::put (p, "schpf", 2); });
            return list;
        }

        float staticOut (float in) const
        {
            return in - dyn::reduction (in, value ("thr"), ratios[roundToInt (value ("ratio"))], 3.0f) + value ("makeup");
        }

    protected:
        void addParameters (Layout& l) override
        {
            dyn::addFloat (l, "thr", "Threshold", -40, 0, -12, "dB");
            dyn::addChoice (l, "ratio", "Ratio", { "2", "4", "10" }, 0);
            dyn::addChoice (l, "att", "Attack", { ".1", ".3", "1", "3", "10", "30" }, 4);
            dyn::addChoice (l, "rel", "Release", { ".1", ".3", ".6", "1.2", "Auto" }, 4);
            dyn::addFloat (l, "makeup", "Makeup", 0, 15, 0, "dB");
            dyn::addChoice (l, "schpf", "Sidechain HPF", { "Off", "60", "90", "150" }, 0);
            dyn::addChoice (l, "key", "Key", { "This track", "Sidechain" }, 0);
        }
        void prepare (double rate, int, int) override   { comp.sr = rate; comp.reset(); comp.scHz = -1; }
        void process (AudioBuffer<float>& b, int n) override
        {
            const float hpf[] = { 0, 60, 90, 150 };
            comp.setSidechainHpf (hpf[jlimit (0, 3, roundToInt (value ("schpf")))]);
            auto thr = value ("thr");
            auto ratio = ratios[jlimit (0, 2, roundToInt (value ("ratio")))];
            auto att = attacks[jlimit (0, 5, roundToInt (value ("att")))];
            auto relSel = releases[jlimit (0, 4, roundToInt (value ("rel")))];
            auto autoRel = relSel < 0;
            auto mk = Decibels::decibelsToGain (value ("makeup"));
            auto* l = b.getWritePointer (0);
            auto* r = b.getNumChannels() > 1 ? b.getWritePointer (1) : nullptr;
            float maxGr = 0;
            auto useSc = roundToInt (value ("key")) == 1 && sidechainL != nullptr;
            for (int i = 0; i < n; ++i)
            {
                auto kl = useSc ? sidechainL[i] : l[i], kr = useSc ? sidechainR[i] : (r != nullptr ? r[i] : l[i]);
                auto gain = comp.process (kl, kr, thr, ratio, 3.0f, att, autoRel ? 300.0f : relSel, dyn::Compressor::clean, autoRel);
                maxGr = jmax (maxGr, comp.g);
                l[i] *= gain * mk;
                if (r != nullptr) r[i] *= gain * mk;
            }
            reportGainReduction (maxGr);
        }
    private:
        dyn::Compressor comp;
    };

    AudioProcessorEditor* Glue::createEditor()
    {
        auto history = std::make_unique<ui::History> (*this);
        history->transfer = [this] (float in) { return staticOut (in); };
        history->thresholdDb = [this] { return value ("thr"); };
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::make_unique<ui::GlueView> (*this, std::move (history)), {
            { "Compression", { { K::bigKnob, "thr", "Threshold" }, { K::segments, "ratio", "Ratio" } }, 1.2f },
            { "Timing", { { K::segments, "att", "Attack (ms)" }, { K::segments, "rel", "Release (s)" } }, 1.8f },
            { "Output", { { K::knob, "makeup", "Makeup" }, { K::segments, "schpf", "SC HPF (Hz)" },
                          { K::segments, "key", "Key", false, "Sidechain: duck to another track. Pick it in the mixer: right-click this slot, Sidechain from." } }, 2.0f },
        }, 1120, 640);
    }

    //==========================================================================
    // KRD - De-esser: split-band (only the highs duck) or wideband, with Listen.
    class DeEsser final : public KordProcessor
    {
    public:
        DeEsser() : KordProcessor ("KRD - De-esser", { false, true, false }) {}
        String tagline() const override   { return "Tames S, T and SH"; }
        Colour accent() const override    { return Colour (0xffb98cff); }
        AudioProcessorEditor* createEditor() override;

        Array<std::pair<String, std::function<void (KordProcessor&)>>> factoryPresets() override
        {
            Array<std::pair<String, std::function<void (KordProcessor&)>>> list;
            auto add = [&list] (const char* n, std::function<void (KordProcessor&)> f) { list.add ({ String (n), std::move (f) }); };
            add ("Male vocal", [] (KordProcessor& p) { dyn::put (p, "freq", 5500); dyn::put (p, "thr", -30); dyn::put (p, "range", 8); });
            add ("Female vocal", [] (KordProcessor& p) { dyn::put (p, "freq", 7500); dyn::put (p, "thr", -30); dyn::put (p, "range", 8); });
            add ("Gentle", [] (KordProcessor& p) { dyn::put (p, "freq", 6500); dyn::put (p, "thr", -24); dyn::put (p, "range", 4); });
            add ("Harsh hi-hats", [] (KordProcessor& p) { dyn::put (p, "freq", 9000); dyn::put (p, "thr", -28); dyn::put (p, "range", 6); dyn::put (p, "mode", 0); });
            return list;
        }

        std::atomic<float> bandLevel { -100.0f };   // detector level, for the display

    protected:
        void addParameters (Layout& l) override
        {
            dyn::addFloat (l, "freq", "Frequency", 2000, 14000, 6500, "Hz", 6000.0f, 1.0f);
            dyn::addFloat (l, "thr", "Threshold", -60, 0, -30, "dB");
            dyn::addFloat (l, "range", "Range", 0, 24, 8, "dB");
            dyn::addChoice (l, "mode", "Mode", { "Split", "Wide" }, 0);
            dyn::addBool (l, "listen", "Listen", false);
        }
        void prepare (double rate, int, int) override
        {
            xo.reset(); xo.hz = 0;
            det.reset();
            env = 0; g = 0;
            attC = dyn::coef (0.5, rate); relC = dyn::coef (70.0, rate);
        }
        void process (AudioBuffer<float>& b, int n) override
        {
            auto f = value ("freq");
            xo.set (f, sr);
            if (std::abs (f - detHz) > 0.5f) { detHz = f; det.c = dsp::make (Shape::lowCut, f, 0, 0.9, sr); }
            auto thr = value ("thr"), range = value ("range");
            auto wide = roundToInt (value ("mode")) == 1;
            auto listen = value ("listen") > 0.5f;
            auto chans = jmin (2, b.getNumChannels());
            float maxGr = 0, maxLevel = 0;
            for (int i = 0; i < n; ++i)
            {
                float in[2] = { b.getSample (0, i), b.getSample (chans > 1 ? 1 : 0, i) };
                auto s = det.process (0.5f * (in[0] + in[1]));
                auto a = std::abs (s);
                env += (a > env ? attC : relC) * (a - env);
                maxLevel = jmax (maxLevel, env);
                auto levelDb = Decibels::gainToDecibels (env, -120.0f);
                auto target = jlimit (0.0f, range, (levelDb - thr) * 0.75f);   // about 4:1 above the threshold
                g += (target > g ? 0.5f : 0.02f) * (target - g);
                maxGr = jmax (maxGr, g);
                auto gain = Decibels::decibelsToGain (-g);
                for (int c = 0; c < chans; ++c)
                {
                    float low, high;
                    xo.split (c, in[c], low, high);
                    float out;
                    if (listen)     out = high * (wide ? 1.0f : gain);
                    else if (wide)  out = in[c] * gain;
                    else            out = low + high * gain;
                    b.setSample (c, i, out);
                }
            }
            reportGainReduction (maxGr);
            bandLevel.store (Decibels::gainToDecibels (maxLevel, -100.0f), std::memory_order_relaxed);
        }
    private:
        dyn::Crossover xo;
        dsp::Biquad det;
        float detHz = 0, env = 0, g = 0, attC = 0, relC = 0;
    };

    AudioProcessorEditor* DeEsser::createEditor()
    {
        auto display = std::make_unique<ui::SibilanceView> (*this, bandLevel);
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::move (display), {
            { "Detection", { { K::bigKnob, "freq", "Frequency", false, "Where the S sounds start. Turn on Listen to hear only that band." },
                             { K::bigKnob, "thr", "Threshold" } }, 1.4f },
            { "Reduction", { { K::toggle, "listen", "Listen" }, { K::knob, "range", "Range", false, "The most it will turn the S down" },
                             { K::segments, "mode", "Mode", false, "Split: only the highs duck. Wide: the whole signal ducks." } }, 1.6f },
        }, 1000, 620);
    }

    //==========================================================================
    // KRD - Limiter: lookahead brickwall with optional true-peak detection.
    class Limiter final : public KordProcessor
    {
    public:
        Limiter() : KordProcessor ("KRD - Limiter", { false, false, false }) {}
        String tagline() const override   { return "Brickwall limiter with true peak"; }
        Colour accent() const override    { return Colour (0xffff6b6b); }
        AudioProcessorEditor* createEditor() override;

        Array<std::pair<String, std::function<void (KordProcessor&)>>> factoryPresets() override
        {
            Array<std::pair<String, std::function<void (KordProcessor&)>>> list;
            auto add = [&list] (const char* n, std::function<void (KordProcessor&)> f) { list.add ({ String (n), std::move (f) }); };
            add ("Streaming (-1 dBTP)", [] (KordProcessor& p) { dyn::put (p, "gain", 4); dyn::put (p, "ceil", -1); dyn::put (p, "rel", 80); dyn::put (p, "tp", 1); });
            add ("Loud rap master", [] (KordProcessor& p) { dyn::put (p, "gain", 9); dyn::put (p, "ceil", -0.8f); dyn::put (p, "rel", 40); dyn::put (p, "tp", 1); });
            add ("Safety only", [] (KordProcessor& p) { dyn::put (p, "gain", 0); dyn::put (p, "ceil", -0.3f); dyn::put (p, "rel", 150); dyn::put (p, "tp", 0); });
            return list;
        }

    protected:
        void addParameters (Layout& l) override
        {
            dyn::addFloat (l, "gain", "Gain", 0, 24, 0, "dB");
            dyn::addFloat (l, "ceil", "Ceiling", -12, 0, -1, "dB");
            dyn::addFloat (l, "rel", "Release", 1, 1000, 80, "ms", 80.0f);
            dyn::addBool (l, "tp", "True peak", true);
        }
        void prepare (double rate, int, int) override
        {
            look = jmax (8, (int) std::round (rate * 0.0015));
            delay.setSize (2, look + 5);   // +5: the true-peak estimate sees a point about 4 samples back
            delay.clear();
            req.assign ((size_t) look + 1, 1.0f);
            smooth.assign ((size_t) look, 1.0f);
            boxSum = (double) look;
            pos = 0; held = 1.0f;
            hist.fill (0.0f);
            setLatencySamples (look + 5);
        }
        double tailSeconds() const override   { return 0.002; }

        void process (AudioBuffer<float>& b, int n) override
        {
            auto drive = Decibels::decibelsToGain (value ("gain"));
            auto ceiling = Decibels::decibelsToGain (value ("ceil"));
            auto rel = dyn::coef (value ("rel"), sr);
            auto truePeak = value ("tp") > 0.5f;
            auto chans = jmin (2, b.getNumChannels());
            float maxGr = 0;
            for (int i = 0; i < n; ++i)
            {
                float x[2] = { b.getSample (0, i) * drive, b.getSample (chans > 1 ? 1 : 0, i) * drive };
                auto peak = jmax (std::abs (x[0]), std::abs (x[1]));
                if (truePeak) peak = jmax (peak, interSamplePeak (x[0], x[1]));
                auto need = peak > ceiling ? ceiling / peak : 1.0f;

                // Window minimum over the lookahead, then release, then a box filter as the attack ramp.
                auto w = (size_t) (pos % (look + 1));
                req[w] = need;
                auto m = *std::min_element (req.begin(), req.end());
                held = m < held ? m : held + rel * (m - held);
                auto s = (size_t) (pos % look);
                boxSum += held - smooth[s];
                smooth[s] = held;
                auto gain = (float) (boxSum / look);

                auto d = (int) (pos % (look + 5));
                for (int c = 0; c < chans; ++c)
                {
                    auto delayed = delay.getSample (c, d);
                    delay.setSample (c, d, x[c]);
                    auto y = jlimit (-ceiling, ceiling, delayed * gain);   // a last safety net, rarely touched
                    b.setSample (c, i, y);
                }
                maxGr = jmax (maxGr, -Decibels::gainToDecibels (gain, -60.0f));
                ++pos;
            }
            reportGainReduction (maxGr);
        }

    private:
        int look = 72;
        AudioBuffer<float> delay;
        std::vector<float> req, smooth;
        double boxSum = 72;
        float held = 1.0f;
        uint64_t pos = 0;
        std::array<float, 16> hist {};   // last 8 samples per channel for the 4x interpolation

        // Estimates the peaks between samples (4x, windowed sinc), as true-peak meters do.
        float interSamplePeak (float l, float r)
        {
            std::memmove (hist.data(), hist.data() + 2, sizeof (float) * 14);
            hist[14] = l; hist[15] = r;
            static const auto taps = []
            {
                std::array<std::array<float, 8>, 3> t {};
                for (int ph = 1; ph <= 3; ++ph)
                    for (int k = 0; k < 8; ++k)
                    {
                        auto x = (double) (k - 3) - ph / 4.0;   // between sample 3 and 4 of the 8
                        auto sinc = std::abs (x) < 1e-9 ? 1.0 : std::sin (MathConstants<double>::pi * x) / (MathConstants<double>::pi * x);
                        auto win = 0.5 + 0.5 * std::cos (MathConstants<double>::pi * x / 4.5);
                        t[(size_t) ph - 1][(size_t) k] = (float) (sinc * win);
                    }
                return t;
            }();
            float best = 0;
            for (int c = 0; c < 2; ++c)
                for (auto& phase : taps)
                {
                    float acc = 0;
                    for (int k = 0; k < 8; ++k) acc += phase[(size_t) k] * hist[(size_t) (k * 2 + c)];
                    best = jmax (best, std::abs (acc));
                }
            return best;
        }
    };

    AudioProcessorEditor* Limiter::createEditor()
    {
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::make_unique<ui::LimiterView> (*this), {
            { "Loudness", { { K::bigKnob, "gain", "Gain", false, "How much louder: the limiter catches the peaks" },
                            { K::bigKnob, "ceil", "Ceiling", false, "Nothing goes above this. -1 dB true peak is safe for streaming." } }, 1.5f },
            { "Character", { { K::toggle, "tp", "True peak", false, "Also catch peaks between samples (what streaming services measure)" },
                             { K::knob, "rel", "Release" } }, 1.2f },
        }, 960, 600);
    }

    //==========================================================================
    // KRD - Klipper: hard or soft clipping with oversampling.
    class Klipper final : public KordProcessor
    {
    public:
        Klipper() : KordProcessor ("KRD - Klipper", { false, true, true }) {}
        String tagline() const override   { return "Clipper for loud, clean peaks"; }
        Colour accent() const override    { return Colour (0xffff8a3d); }
        AudioProcessorEditor* createEditor() override;

        Array<std::pair<String, std::function<void (KordProcessor&)>>> factoryPresets() override
        {
            Array<std::pair<String, std::function<void (KordProcessor&)>>> list;
            auto add = [&list] (const char* n, std::function<void (KordProcessor&)> f) { list.add ({ String (n), std::move (f) }); };
            add ("Drums: shave the peaks", [] (KordProcessor& p) { dyn::put (p, "drive", 4); dyn::put (p, "ceil", -0.3f); dyn::put (p, "soft", 30); dyn::put (p, "os", 2); });
            add ("Master: before the limiter", [] (KordProcessor& p) { dyn::put (p, "drive", 2); dyn::put (p, "ceil", -1.0f); dyn::put (p, "soft", 50); dyn::put (p, "os", 2); });
            add ("808: dirt", [] (KordProcessor& p) { dyn::put (p, "drive", 10); dyn::put (p, "ceil", -3.0f); dyn::put (p, "soft", 10); dyn::put (p, "os", 1); });
            return list;
        }

        static float shape (float x, float soft)
        {
            // Below the knee: untouched. Above: a smooth bend into the ceiling (1.0).
            auto a = std::abs (x);
            auto knee = 1.0f - 0.6f * soft;
            if (a <= knee) return x;
            auto y = soft < 0.001f ? 1.0f : knee + (1.0f - knee) * std::tanh ((a - knee) / (1.0f - knee));
            return std::copysign (jmin (1.0f, y), x);
        }

    protected:
        void addParameters (Layout& l) override
        {
            dyn::addFloat (l, "drive", "Drive", 0, 24, 0, "dB");
            dyn::addFloat (l, "ceil", "Ceiling", -12, 0, -0.3f, "dB");
            dyn::addFloat (l, "soft", "Softness", 0, 100, 25, "%");
            dyn::addChoice (l, "os", "Oversampling", { "Off", "2x", "4x" }, 1);
        }
        void prepare (double, int block, int channels) override
        {
            for (int i = 0; i < 2; ++i)
            {
                os[i] = std::make_unique<juce::dsp::Oversampling<float>> ((size_t) jmax (1, channels), (size_t) (i + 1),
                                                                         juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true);
                os[i]->initProcessing ((size_t) block);
            }
            lastOs = -1;
        }
        void process (AudioBuffer<float>& b, int n) override
        {
            auto mode = jlimit (0, 2, roundToInt (value ("os")));
            if (mode != lastOs)
            {
                lastOs = mode;
                setLatencySamples (mode == 0 ? 0 : (int) std::round (os[mode - 1]->getLatencyInSamples()));
                if (mode > 0) os[mode - 1]->reset();
            }
            auto drive = Decibels::decibelsToGain (value ("drive"));
            auto ceiling = Decibels::decibelsToGain (value ("ceil"));
            auto soft = value ("soft") * 0.01f;
            float maxOver = 0;
            auto clip = [&] (float* d, int len)
            {
                for (int i = 0; i < len; ++i)
                {
                    auto x = d[i] * drive / ceiling;
                    maxOver = jmax (maxOver, std::abs (x));
                    d[i] = shape (x, soft) * ceiling;
                }
            };
            juce::dsp::AudioBlock<float> block (b.getArrayOfWritePointers(), (size_t) b.getNumChannels(), (size_t) n);
            if (mode == 0)
                for (int c = 0; c < b.getNumChannels(); ++c) clip (b.getWritePointer (c), n);
            else
            {
                auto up = os[mode - 1]->processSamplesUp (block);
                for (size_t c = 0; c < up.getNumChannels(); ++c) clip (up.getChannelPointer (c), (int) up.getNumSamples());
                os[mode - 1]->processSamplesDown (block);
            }
            reportGainReduction (maxOver > 1.0f ? Decibels::gainToDecibels (maxOver) : 0.0f);
        }
    private:
        std::unique_ptr<juce::dsp::Oversampling<float>> os[2];
        int lastOs = -1;
    };

    AudioProcessorEditor* Klipper::createEditor()
    {
        auto scope = std::make_unique<ui::CrtClipView> (*this, [] (float x, float s) { return shape (x, s); });
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::move (scope), {
            { "Clip", { { K::bigKnob, "drive", "Drive" }, { K::bigKnob, "ceil", "Ceiling" }, { K::knob, "soft", "Softness", false, "0% hard, cleaner and louder; higher is rounder and warmer" } }, 1.6f },
            { "Quality", { { K::segments, "os", "Oversampling", false, "Clips at a higher rate so the edges don't fold back as harsh tones" } }, 1.0f },
        }, 1000, 620);
    }

    static Registration kompReg ({ "kompressor", "KRD - Kompressor", "Dynamics", [] { return std::make_unique<Kompressor>(); } });
    static Registration glueReg ({ "glue", "KRD - Glue", "Dynamics", [] { return std::make_unique<Glue>(); } });
    static Registration deessReg ({ "deesser", "KRD - De-esser", "Dynamics", [] { return std::make_unique<DeEsser>(); } });
    static Registration limReg ({ "limiter", "KRD - Limiter", "Dynamics", [] { return std::make_unique<Limiter>(); } });
    static Registration klipReg ({ "klipper", "KRD - Klipper", "Dynamics", [] { return std::make_unique<Klipper>(); } });
}
