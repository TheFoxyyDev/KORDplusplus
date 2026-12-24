#include "KordRegistry.h"
#include "KordUI.h"
#include "KordViews.h"
#include "SignatureViews2.h"
#include "KordHelpers.h"

// KORD's space: Reverb, Delay, Imager and Autopan.
namespace kord
{
    using namespace juce;
    using Presets = Array<std::pair<String, std::function<void (KordProcessor&)>>>;

    namespace
    {
        void addPreset (Presets& list, const char* name, std::function<void (KordProcessor&)> f)   { list.add ({ String (name), std::move (f) }); }

        // A delay line with linear interpolation.
        struct DelayLine
        {
            std::vector<float> buf;
            int w = 0;
            void setMax (int samples)   { buf.assign ((size_t) nextPowerOfTwo (samples + 4), 0.0f); w = 0; }
            void clear()                { std::fill (buf.begin(), buf.end(), 0.0f); }
            inline void push (float x)  { buf[(size_t) w] = x; w = (w + 1) & ((int) buf.size() - 1); }
            inline float read (float delay) const
            {
                auto mask = (int) buf.size() - 1;
                auto pos = (float) w - 1.0f - delay;
                auto i0 = (int) std::floor (pos);
                auto frac = pos - (float) i0;
                auto a = buf[(size_t) (i0 & mask)], b = buf[(size_t) ((i0 + 1) & mask)];
                return a + frac * (b - a);
            }
        };

        // Stereo correlation, smoothed, for the stereo displays.
        struct Correlation
        {
            float lr = 0, ll = 1e-9f, rr = 1e-9f, c = 0.0002f;
            void reset (double sr)  { lr = 0; ll = rr = 1e-9f; c = dyn::coef (300.0, sr); }
            inline void add (float l, float r)   { lr += c * (l * r - lr); ll += c * (l * l - ll); rr += c * (r * r - rr); }
            float value() const   { auto d = std::sqrt (ll * rr); return d < 1e-9f ? 1.0f : jlimit (-1.0f, 1.0f, lr / d); }
        };
    }

    //==========================================================================
    // KRD - Reverb: an 8-line feedback delay network with pre-delay, damping, width and EQ on the tail.
    class Reverb final : public KordProcessor
    {
    public:
        Reverb() : KordProcessor ("KRD - Reverb", { false, true, true, 25.0f }) {}
        String tagline() const override   { return "Rooms, plates and halls"; }
        Colour accent() const override    { return Colour (0xff7fa8ff); }
        AudioProcessorEditor* createEditor() override;
        double tailSeconds() const override   { return value ("decay") + value ("predelay") * 0.001 + 0.5; }

        Presets factoryPresets() override
        {
            Presets l;
            addPreset (l, "Vocal plate", [] (KordProcessor& p) { dyn::put (p, "size", 45); dyn::put (p, "decay", 1.6f); dyn::put (p, "predelay", 30); dyn::put (p, "damp", 40); dyn::put (p, "lowcut", 250); dyn::put (p, "highcut", 9000); dyn::put (p, "mix", 22); });
            addPreset (l, "Small room", [] (KordProcessor& p) { dyn::put (p, "size", 20); dyn::put (p, "decay", 0.6f); dyn::put (p, "predelay", 5); dyn::put (p, "damp", 55); dyn::put (p, "mix", 18); });
            addPreset (l, "Big hall (adlibs)", [] (KordProcessor& p) { dyn::put (p, "size", 85); dyn::put (p, "decay", 4.0f); dyn::put (p, "predelay", 60); dyn::put (p, "damp", 35); dyn::put (p, "lowcut", 300); dyn::put (p, "mix", 30); });
            addPreset (l, "Send: 100% wet", [] (KordProcessor& p) { dyn::put (p, "mix", 100); });
            return l;
        }

        // For the display: the energy over time (pre-delay, then the decay).
        float envelopeAt (float seconds) const
        {
            auto pre = value ("predelay") * 0.001f;
            if (seconds < pre) return 0.0f;
            auto t = seconds - pre;
            auto build = jmin (1.0f, t / (0.02f + value ("size") * 0.001f));
            return build * std::pow (10.0f, -3.0f * t / jmax (0.1f, value ("decay")));
        }

    protected:
        void addParameters (Layout& l) override
        {
            dyn::addFloat (l, "size", "Size", 0, 100, 50, "%");
            dyn::addFloat (l, "decay", "Decay", 0.2f, 12.0f, 1.8f, "s", 2.0f);
            dyn::addFloat (l, "predelay", "Pre-delay", 0, 200, 20, "ms", 40.0f);
            dyn::addFloat (l, "damp", "Damping", 0, 100, 45, "%");
            dyn::addFloat (l, "width", "Width", 0, 100, 100, "%");
            dyn::addFloat (l, "lowcut", "Low cut", 20, 1000, 150, "Hz", 200.0f, 1.0f);
            dyn::addFloat (l, "highcut", "High cut", 1000, 20000, 12000, "Hz", 6000.0f, 1.0f);
            dyn::addFloat (l, "mod", "Movement", 0, 100, 25, "%");
        }

        void prepare (double rate, int, int) override
        {
            preDelay[0].setMax ((int) (rate * 0.25)); preDelay[1].setMax ((int) (rate * 0.25));
            for (int i = 0; i < 8; ++i) { lines[i].setMax ((int) (rate * 0.25)); lp[i] = 0; }
            for (int i = 0; i < 4; ++i) { diff[i].setMax ((int) (rate * 0.02)); }
            for (auto& f : eq) f.reset();
            eqLo = eqHi = 0; modPhase = 0;
        }

        void process (AudioBuffer<float>& b, int n) override
        {
            static const float baseMs[8] = { 29.7f, 37.1f, 41.1f, 43.7f, 53.3f, 59.9f, 67.7f, 73.1f };
            static const float diffMs[4] = { 4.7f, 3.6f, 12.7f, 9.3f };
            auto size = 0.45f + value ("size") * 0.01f * 1.35f;
            auto decay = jmax (0.1f, value ("decay"));
            auto pre = value ("predelay") * 0.001f * (float) sr;
            auto damp = value ("damp") * 0.01f;
            auto dampC = 1.0f - jlimit (0.02f, 0.98f, 0.15f + damp * 0.8f);   // one-pole low-pass in the loop
            auto width = value ("width") * 0.01f;
            auto modDepth = value ("mod") * 0.01f * 0.0008f * (float) sr;
            float len[8], fb[8];
            for (int i = 0; i < 8; ++i)
            {
                len[i] = baseMs[i] * size * 0.001f * (float) sr;
                fb[i] = std::pow (10.0f, -3.0f * (len[i] / (float) sr) / decay);   // -60 dB after "decay" seconds
            }
            auto lo = value ("lowcut"), hi = value ("highcut");
            if (std::abs (lo - eqLo) > 0.5f || std::abs (hi - eqHi) > 0.5f)
            {
                eqLo = lo; eqHi = hi;
                for (int c = 0; c < 2; ++c)
                {
                    eq[c * 2].c = dsp::make (Shape::lowCut, lo, 0, 0.707, sr);
                    eq[c * 2 + 1].c = dsp::make (Shape::highCut, hi, 0, 0.707, sr);
                }
            }
            auto modInc = (float) (MathConstants<double>::twoPi * 0.35 / sr);
            auto chans = b.getNumChannels();
            for (int i = 0; i < n; ++i)
            {
                auto inL = b.getSample (0, i), inR = b.getSample (chans > 1 ? 1 : 0, i);
                preDelay[0].push (inL); preDelay[1].push (inR);
                auto xL = preDelay[0].read (pre), xR = preDelay[1].read (pre);

                // Input diffusion: a few all-passes smear the attack.
                auto x = 0.5f * (xL + xR);
                for (int d = 0; d < 4; ++d)
                {
                    auto dl = diffMs[d] * 0.001f * (float) sr;
                    auto delayed = diff[d].read (dl);
                    auto v = x + 0.6f * delayed;
                    diff[d].push (v);
                    x = delayed - 0.6f * v;
                }

                // Read the 8 lines (two of them gently modulated), mix with a Householder matrix.
                modPhase += modInc; if (modPhase > MathConstants<float>::twoPi) modPhase -= MathConstants<float>::twoPi;
                float o[8], sum = 0;
                for (int k = 0; k < 8; ++k)
                {
                    auto m = (k == 1 ? std::sin (modPhase) : k == 6 ? std::cos (modPhase * 0.87f) : 0.0f) * modDepth;
                    o[k] = lines[k].read (len[k] + m);
                    lp[k] += dampC * (o[k] - lp[k]);
                    o[k] = lp[k] * fb[k];
                    sum += o[k];
                }
                sum *= 0.25f;   // 2/N
                for (int k = 0; k < 8; ++k)
                    lines[k].push ((o[k] - sum) + (k < 4 ? x : (k & 1 ? xL : xR) * 0.5f + x * 0.5f) * 0.5f);

                auto wetL = (o[0] - o[2] + o[4] - o[6] + o[1] * 0.5f) * 1.2f;
                auto wetR = (o[1] - o[3] + o[5] - o[7] + o[2] * 0.5f) * 1.2f;
                auto mid = 0.5f * (wetL + wetR), side = 0.5f * (wetL - wetR) * width;
                wetL = eq[1].process (eq[0].process (mid + side));
                wetR = eq[3].process (eq[2].process (mid - side));
                b.setSample (0, i, wetL);
                if (chans > 1) b.setSample (1, i, wetR);
            }
        }
    private:
        DelayLine preDelay[2], lines[8], diff[4];
        float lp[8] {};
        dsp::Biquad eq[4];
        float eqLo = 0, eqHi = 0, modPhase = 0;
    };

    AudioProcessorEditor* Reverb::createEditor()
    {
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::make_unique<ui::RoomView> (*this), {
            { "Space", { { K::bigKnob, "size", "Size" }, { K::bigKnob, "decay", "Decay" }, { K::knob, "predelay", "Pre-delay", false, "A gap before the reverb, so the vocal stays clear" } }, 2.0f },
            { "Tone", { { K::knob, "damp", "Damping", false, "Higher: the tail gets darker as it fades" }, { K::knob, "lowcut", "Low cut" }, { K::knob, "highcut", "High cut" } }, 1.8f },
            { "Image", { { K::knob, "width", "Width" }, { K::knob, "mod", "Movement", false, "A slow shimmer in the tail, so it doesn't ring" } }, 1.2f },
        }, 1180, 640);
    }

    //==========================================================================
    // KRD - Delay: tempo-synced, ping-pong, filters in the repeats, ducking.
    class Delay final : public KordProcessor
    {
    public:
        Delay() : KordProcessor ("KRD - Delay", { false, true, true, 25.0f }) {}
        String tagline() const override   { return "Tempo delay with ping-pong and ducking"; }
        Colour accent() const override    { return Colour (0xff4fd1ff); }
        AudioProcessorEditor* createEditor() override;
        double tailSeconds() const override   { return 6.0; }

        static constexpr float beatsFor[] = { 0.25f, 1.0f / 3.0f, 0.375f, 0.5f, 2.0f / 3.0f, 0.75f, 1.0f, 1.5f, 2.0f, 4.0f };

        Presets factoryPresets() override
        {
            Presets l;
            addPreset (l, "Vocal: 1/4 slap-back", [] (KordProcessor& p) { dyn::put (p, "time", 6); dyn::put (p, "fb", 20); dyn::put (p, "duck", 60); dyn::put (p, "mix", 18); });
            addPreset (l, "Ping-pong 1/8", [] (KordProcessor& p) { dyn::put (p, "time", 3); dyn::put (p, "fb", 40); dyn::put (p, "pp", 1); dyn::put (p, "mix", 22); });
            addPreset (l, "Throw: long dotted 1/4", [] (KordProcessor& p) { dyn::put (p, "time", 7); dyn::put (p, "fb", 55); dyn::put (p, "hp", 400); dyn::put (p, "lp", 5000); dyn::put (p, "mix", 30); });
            addPreset (l, "Send: 100% wet", [] (KordProcessor& p) { dyn::put (p, "mix", 100); });
            return l;
        }
        float delaySeconds() const
        {
            if (value ("sync") > 0.5f)
                return (float) (beatsFor[jlimit (0, 9, roundToInt (value ("time")))] * 60.0 / bpm.load());
            return value ("ms") * 0.001f;
        }
        std::atomic<double> bpm { 120.0 };

    protected:
        void addParameters (Layout& l) override
        {
            dyn::addBool (l, "sync", "Sync", true);
            dyn::addChoice (l, "time", "Time", { "1/16", "1/8T", "1/16D", "1/8", "1/4T", "1/8D", "1/4", "1/4D", "1/2", "1 bar" }, 6);
            dyn::addFloat (l, "ms", "Time (ms)", 1, 2000, 250, "ms", 250.0f, 1.0f);
            dyn::addFloat (l, "fb", "Feedback", 0, 95, 30, "%");
            dyn::addBool (l, "pp", "Ping-pong", false);
            dyn::addFloat (l, "hp", "Low cut", 20, 2000, 150, "Hz", 300.0f, 1.0f);
            dyn::addFloat (l, "lp", "High cut", 1000, 20000, 8000, "Hz", 6000.0f, 1.0f);
            dyn::addFloat (l, "duck", "Ducking", 0, 100, 0, "%");
            dyn::addFloat (l, "width", "Width", 0, 100, 100, "%");
        }
        void prepare (double rate, int, int) override
        {
            for (auto& d : line) d.setMax ((int) (rate * 4.2));
            for (auto& f : filt) f.reset();
            hpHz = lpHz = 0;
            time.reset ((float) (delaySeconds() * rate), rate, 80.0);
            env = 0;
        }
        void process (AudioBuffer<float>& b, int n) override
        {
            bpm.store (dyn::hostBpm (*this), std::memory_order_relaxed);
            auto target = jlimit (1.0f, (float) (sr * 4.0), delaySeconds() * (float) sr);
            auto fb = value ("fb") * 0.01f;
            auto pp = value ("pp") > 0.5f;
            auto duck = value ("duck") * 0.01f;
            auto width = value ("width") * 0.01f;
            auto hp = value ("hp"), lp = value ("lp");
            if (std::abs (hp - hpHz) > 0.5f || std::abs (lp - lpHz) > 0.5f)
            {
                hpHz = hp; lpHz = lp;
                for (int c = 0; c < 2; ++c)
                {
                    filt[c * 2].c = dsp::make (Shape::lowCut, hp, 0, 0.707, sr);
                    filt[c * 2 + 1].c = dsp::make (Shape::highCut, lp, 0, 0.707, sr);
                }
            }
            auto envA = dyn::coef (5.0, sr), envR = dyn::coef (250.0, sr);
            auto chans = b.getNumChannels();
            for (int i = 0; i < n; ++i)
            {
                auto inL = b.getSample (0, i), inR = b.getSample (chans > 1 ? 1 : 0, i);
                auto t = time.next (target);
                auto dL = line[0].read (t), dR = line[1].read (t);
                auto fL = filt[1].process (filt[0].process (dL));
                auto fR = filt[3].process (filt[2].process (dR));
                if (pp)
                {
                    // Mono input goes into the left line; each repeat crosses to the other side.
                    line[0].push (0.5f * (inL + inR) + std::tanh (fR * fb));
                    line[1].push (std::tanh (fL * fb));
                }
                else
                {
                    line[0].push (inL + std::tanh (fL * fb));
                    line[1].push (inR + std::tanh (fR * fb));
                }
                // Ducking: the repeats get out of the way while the dry signal is loud.
                auto a = jmax (std::abs (inL), std::abs (inR));
                env += (a > env ? envA : envR) * (a - env);
                auto duckGain = 1.0f - duck * jlimit (0.0f, 1.0f, env * 4.0f);
                auto mid = 0.5f * (dL + dR), side = 0.5f * (dL - dR) * width;
                b.setSample (0, i, (mid + side) * duckGain);
                if (chans > 1) b.setSample (1, i, (mid - side) * duckGain);
            }
        }
    private:
        DelayLine line[2];
        dsp::Biquad filt[4];
        float hpHz = 0, lpHz = 0, env = 0;
        dyn::Smooth time;
    };

    AudioProcessorEditor* Delay::createEditor()
    {
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::make_unique<ui::EchoView> (*this, [this] { return delaySeconds(); }, [this] { return bpm.load(); }), {
            { "Time", { { K::toggle, "sync", "Sync to tempo" }, { K::segments, "time", "Note" }, { K::knob, "ms", "Free (ms)", false, "Used when Sync is off" } }, 2.6f },
            { "Repeats", { { K::toggle, "pp", "Ping-pong" }, { K::bigKnob, "fb", "Feedback" }, { K::knob, "duck", "Ducking", false, "The repeats get quieter while you sing, and come up in the gaps" } }, 1.8f },
            { "Tone", { { K::knob, "hp", "Low cut" }, { K::knob, "lp", "High cut" }, { K::knob, "width", "Width" } }, 1.6f },
        }, 1260, 640);
    }

    //==========================================================================
    // KRD - Imager: width, mono bass, and a look at the stereo picture.
    class Imager final : public KordProcessor
    {
    public:
        Imager() : KordProcessor ("KRD - Imager", { false, true, false }) {}
        String tagline() const override   { return "Stereo width and mono bass"; }
        Colour accent() const override    { return Colour (0xffb98cff); }
        AudioProcessorEditor* createEditor() override;
        std::atomic<float> corrOut { 1.0f };

        Presets factoryPresets() override
        {
            Presets l;
            addPreset (l, "Master: mono bass below 120 Hz", [] (KordProcessor& p) { dyn::put (p, "width", 100); dyn::put (p, "monobass", 1); dyn::put (p, "bassHz", 120); });
            addPreset (l, "Wider beat", [] (KordProcessor& p) { dyn::put (p, "width", 135); dyn::put (p, "monobass", 1); dyn::put (p, "bassHz", 150); });
            addPreset (l, "Mono check", [] (KordProcessor& p) { dyn::put (p, "width", 0); });
            return l;
        }

    protected:
        void addParameters (Layout& l) override
        {
            dyn::addFloat (l, "width", "Width", 0, 200, 100, "%");
            dyn::addBool (l, "monobass", "Mono bass", false);
            dyn::addFloat (l, "bassHz", "Below", 40, 400, 120, "Hz", 120.0f, 1.0f);
            dyn::addFloat (l, "pan", "Balance", -100, 100, 0, "%");
        }
        void prepare (double rate, int, int) override   { xo.reset(); xo.hz = 0; corr.reset (rate); }
        void process (AudioBuffer<float>& b, int n) override
        {
            if (b.getNumChannels() < 2) return;
            auto width = value ("width") * 0.01f;
            auto mono = value ("monobass") > 0.5f;
            xo.set (value ("bassHz"), sr);
            auto pan = value ("pan") * 0.01f;
            auto gl = pan > 0 ? 1.0f - pan : 1.0f, gr = pan < 0 ? 1.0f + pan : 1.0f;
            auto* l = b.getWritePointer (0);
            auto* r = b.getWritePointer (1);
            for (int i = 0; i < n; ++i)
            {
                auto L = l[i], R = r[i];
                float lowL = 0, lowR = 0;
                if (mono)
                {
                    float hiL, hiR;
                    xo.split (0, L, lowL, hiL);
                    xo.split (1, R, lowR, hiR);
                    L = hiL; R = hiR;
                    auto m = 0.5f * (lowL + lowR);
                    lowL = lowR = m;
                }
                auto mid = 0.5f * (L + R), side = 0.5f * (L - R) * width;
                L = (mid + side + lowL) * gl;
                R = (mid - side + lowR) * gr;
                l[i] = L; r[i] = R;
                corr.add (L, R);
            }
            corrOut.store (corr.value(), std::memory_order_relaxed);
        }
    private:
        dyn::Crossover xo;
        Correlation corr;
    };

    AudioProcessorEditor* Imager::createEditor()
    {
        auto view = std::make_unique<ui::StageView> (*this, corrOut);
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::move (view), {
            { "Width", { { K::bigKnob, "width", "Width", false, "0% mono, 100% as it was, 200% extra wide" }, { K::knob, "pan", "Balance", true } }, 1.4f },
            { "Low end", { { K::toggle, "monobass", "Mono bass", false, "Keeps the kick and 808 in the middle, so they hit on every speaker" }, { K::knob, "bassHz", "Below" } }, 1.3f },
        }, 960, 620);
    }

    //==========================================================================
    // KRD - Autopan
    class Autopan final : public KordProcessor
    {
    public:
        Autopan() : KordProcessor ("KRD - Autopan", { false, true, true }) {}
        String tagline() const override   { return "Moves the sound left and right"; }
        Colour accent() const override    { return Colour (0xffff7ab8); }
        AudioProcessorEditor* createEditor() override;
        static constexpr float beatsFor[] = { 0.25f, 0.5f, 1.0f, 2.0f, 4.0f, 8.0f };

        Presets factoryPresets() override
        {
            Presets l;
            addPreset (l, "Adlibs: slow sway (1 bar)", [] (KordProcessor& p) { dyn::put (p, "rate", 4); dyn::put (p, "depth", 60); dyn::put (p, "wave", 0); });
            addPreset (l, "Hi-hats: 1/8 bounce", [] (KordProcessor& p) { dyn::put (p, "rate", 1); dyn::put (p, "depth", 50); dyn::put (p, "wave", 1); });
            addPreset (l, "Hard 1/4 switch", [] (KordProcessor& p) { dyn::put (p, "rate", 2); dyn::put (p, "depth", 100); dyn::put (p, "wave", 2); });
            return l;
        }
        float waveAt (float ph) const
        {
            switch (roundToInt (value ("wave")))
            {
                case 0:  return std::sin (MathConstants<float>::twoPi * ph);
                case 1:  return 1.0f - 4.0f * std::abs (std::fmod (ph + 0.25f, 1.0f) - 0.5f);   // triangle, in step with the sine
                default: { auto s = std::sin (MathConstants<float>::twoPi * ph); return jlimit (-1.0f, 1.0f, s * 6.0f); }   // square with soft edges, no clicks
            }
        }
        std::atomic<float> phase { 0 };

    protected:
        void addParameters (Layout& l) override
        {
            dyn::addChoice (l, "rate", "Rate", { "1/16", "1/8", "1/4", "1/2", "1 bar", "2 bars" }, 2);
            dyn::addFloat (l, "depth", "Depth", 0, 100, 50, "%");
            dyn::addChoice (l, "wave", "Shape", { "Sine", "Triangle", "Square" }, 0);
            dyn::addFloat (l, "offset", "Start", 0, 100, 0, "%");
        }
        void prepare (double, int, int) override   { ph = 0; }
        void process (AudioBuffer<float>& b, int n) override
        {
            if (b.getNumChannels() < 2) return;
            auto bpm = dyn::hostBpm (*this);
            auto beats = beatsFor[jlimit (0, 5, roundToInt (value ("rate")))];
            auto inc = (float) (bpm / 60.0 / beats / sr);
            auto depth = value ("depth") * 0.01f;
            auto off = value ("offset") * 0.01f;
            // Follow the song position when the host has one, so the sway lands the same way every time.
            if (auto* phd = getPlayHead())
                if (auto pos = phd->getPosition())
                    if (auto ppq = pos->getPpqPosition(); ppq && pos->getIsPlaying())
                        ph = (float) std::fmod (*ppq / beats, 1.0);
            auto* l = b.getWritePointer (0);
            auto* r = b.getWritePointer (1);
            for (int i = 0; i < n; ++i)
            {
                auto p = std::fmod (ph + off, 1.0f);
                auto pan = waveAt (p) * depth;                  // -1 left .. +1 right
                auto angle = (pan + 1.0f) * MathConstants<float>::pi * 0.25f;   // equal power
                auto mono = 0.5f * (l[i] + r[i]);
                auto keep = 1.0f - depth;                       // some of the original stereo stays
                l[i] = keep * l[i] + (1.0f - keep) * mono * std::cos (angle) * 1.4142f;
                r[i] = keep * r[i] + (1.0f - keep) * mono * std::sin (angle) * 1.4142f;
                ph += inc; if (ph >= 1.0f) ph -= 1.0f;
            }
            phase.store (std::fmod (ph + off, 1.0f), std::memory_order_relaxed);
        }
    private:
        float ph = 0;
    };

    AudioProcessorEditor* Autopan::createEditor()
    {
        auto view = std::make_unique<ui::OrbitView> (*this, [this] (float p) { return waveAt (p); }, [this] { return phase.load(); });
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::move (view), {
            { "Movement", { { K::segments, "rate", "Rate" }, { K::bigKnob, "depth", "Depth" } }, 2.0f },
            { "Shape", { { K::segments, "wave", "Shape" }, { K::knob, "offset", "Start", false, "Where in the sway it starts" } }, 1.6f },
        }, 1040, 600);
    }

    static Registration revReg ({ "reverb", "KRD - Reverb", "Reverb", [] { return std::make_unique<Reverb>(); } });
    static Registration delReg ({ "delay", "KRD - Delay", "Delay", [] { return std::make_unique<Delay>(); } });
    static Registration imgReg ({ "imager", "KRD - Imager", "Stereo", [] { return std::make_unique<Imager>(); } });
    static Registration panReg ({ "autopan", "KRD - Autopan", "Stereo", [] { return std::make_unique<Autopan>(); } });
}
