#include "KordRegistry.h"
#include "KordUI.h"
#include "KordViews.h"
#include "SignatureViews2.h"
#include "KordHelpers.h"

// KORD's meters and repair: Loudness, Phase, Spectrum, Denoise, Multiband.
namespace kord
{
    using namespace juce;
    using Presets = Array<std::pair<String, std::function<void (KordProcessor&)>>>;

    namespace
    {
        void addPreset (Presets& list, const char* name, std::function<void (KordProcessor&)> f)   { list.add ({ String (name), std::move (f) }); }

        String fmtLufs (float v)   { return v <= -70.0f ? String ("-inf") : String (v, 1); }
    }

    //==========================================================================
    // KRD - Loudness: momentary, short-term and integrated LUFS (ITU-R BS.1770), true peak and LRA.
    class Loudness final : public KordProcessor
    {
    public:
        Loudness() : KordProcessor ("KRD - Loudness", { false, false, false }) {}
        String tagline() const override   { return "LUFS and true peak, like the streaming services measure"; }
        float reading (const String& name) const override
        {
            if (name == "integrated") return integrated.load();
            if (name == "shortTerm")  return shortTerm.load();
            if (name == "momentary")  return momentary.load();
            if (name == "truePeak")   return truePeak.load();
            return range.load();
        }
        Colour accent() const override    { return Colour (0xff5ee68a); }
        AudioProcessorEditor* createEditor() override;

        std::atomic<float> momentary { -100 }, shortTerm { -100 }, integrated { -100 }, truePeak { -100 }, range { 0 };
        std::atomic<bool> resetRequested { false };

        // Short-term history for the graph: one value every 100 ms, last 60 s.
        static constexpr int historySize = 600;
        std::array<std::atomic<float>, historySize> history;
        std::atomic<int> historyHead { 0 };

        static constexpr float targets[] = { -14.0f, -14.0f, -16.0f, -9.0f, -23.0f };
        static const char* targetName (int i)
        {
            const char* names[] = { "Spotify / YouTube (-14)", "TikTok / Instagram (-14)", "Apple Music (-16)", "Loud rap / club (-9)", "Broadcast (-23)" };
            return names[jlimit (0, 4, i)];
        }

    protected:
        void addParameters (Layout& l) override
        {
            dyn::addChoice (l, "target", "Target", { "Spotify", "TikTok", "Apple", "Loud", "TV" }, 0);
        }

        void prepare (double rate, int, int) override
        {
            // K-weighting: a high shelf (+4 dB above ~1.7 kHz) and a high-pass at ~38 Hz.
            for (int c = 0; c < 2; ++c)
            {
                shelf[c].c = dsp::make (dsp::Shape::highShelf, 1681.97, 3.99984, 0.7071752, rate);
                hp[c].c = dsp::make (dsp::Shape::lowCut, 38.1355, 0, 0.5003270, rate);
                shelf[c].reset(); hp[c].reset();
            }
            blockLen = (int) std::round (rate * 0.1);   // 100 ms
            blockPos = 0; blockSum = 0;
            blocks.clear();
            for (auto& h : history) h.store (-100.0f);
            tpHist.fill (0.0f);
            peakHold = 0;
        }

        void process (AudioBuffer<float>& b, int n) override
        {
            if (resetRequested.exchange (false)) { blocks.clear(); peakHold = 0; integrated.store (-100); range.store (0); for (auto& h : history) h.store (-100.0f); }
            auto chans = jmin (2, b.getNumChannels());
            for (int i = 0; i < n; ++i)
            {
                double sum = 0;
                float s[2] = { b.getSample (0, i), b.getSample (chans > 1 ? 1 : 0, i) };
                for (int c = 0; c < 2; ++c)
                {
                    auto k = hp[c].process (shelf[c].process (s[c]));
                    sum += (double) k * k;
                }
                peakHold = jmax (peakHold, interSamplePeak (s[0], s[1]));
                blockSum += sum;
                if (++blockPos >= blockLen)
                {
                    blocks.push_back (blockSum / blockLen);   // mean square of this 100 ms
                    blockSum = 0; blockPos = 0;
                    if (blocks.size() > 36000) blocks.erase (blocks.begin(), blocks.begin() + 6000);   // an hour max
                    update();
                }
            }
            // Measuring only: the audio passes untouched.
        }

    private:
        dsp::Biquad shelf[2], hp[2];
        int blockLen = 4800, blockPos = 0;
        double blockSum = 0;
        std::vector<double> blocks;
        float peakHold = 0;
        std::array<float, 16> tpHist {};

        static float lufsOf (double meanSquare)   { return meanSquare <= 1e-12 ? -100.0f : (float) (-0.691 + 10.0 * std::log10 (meanSquare)); }

        float meanOver (int count) const
        {
            if ((int) blocks.size() < 1) return -100.0f;
            auto from = jmax (0, (int) blocks.size() - count);
            double s = 0;
            for (auto i = (size_t) from; i < blocks.size(); ++i) s += blocks[i];
            return lufsOf (s / (double) ((int) blocks.size() - from));
        }

        void update()
        {
            momentary.store (meanOver (4));
            auto st = meanOver (30);
            shortTerm.store (st);
            auto head = historyHead.load();
            history[(size_t) head].store (st);
            historyHead.store ((head + 1) % historySize);
            truePeak.store (Decibels::gainToDecibels (peakHold, -100.0f));

            // Integrated: 400 ms windows (every 100 ms), gated at -70 LUFS, then at 10 LU under the ungated mean.
            if (blocks.size() % 5 != 0 || blocks.size() < 4) return;
            std::vector<double> windows;
            for (size_t i = 3; i < blocks.size(); ++i)
                windows.push_back ((blocks[i] + blocks[i - 1] + blocks[i - 2] + blocks[i - 3]) * 0.25);
            double s = 0; int cnt = 0;
            for (auto w : windows) if (lufsOf (w) > -70.0f) { s += w; ++cnt; }
            if (cnt == 0) return;
            auto rel = lufsOf (s / cnt) - 10.0f;
            double s2 = 0; int cnt2 = 0;
            for (auto w : windows) if (lufsOf (w) > rel) { s2 += w; ++cnt2; }
            if (cnt2 > 0) integrated.store (lufsOf (s2 / cnt2));

            // Loudness range (EBU 3342): 3 s windows, gated, 10th to 95th percentile.
            if (blocks.size() >= 30 && blocks.size() % 10 == 0)
            {
                std::vector<float> st3;
                for (size_t i = 29; i < blocks.size(); i += 10)
                {
                    double m = 0;
                    for (size_t k = i - 29; k <= i; ++k) m += blocks[k];
                    auto v = lufsOf (m / 30.0);
                    if (v > -70.0f) st3.push_back (v);
                }
                if (st3.size() >= 2)
                {
                    double mean = 0; for (auto v : st3) mean += std::pow (10.0, (v + 0.691) / 10.0);
                    auto gate = lufsOf (mean / (double) st3.size()) - 20.0f;
                    std::vector<float> g;
                    for (auto v : st3) if (v > gate) g.push_back (v);
                    if (g.size() >= 2)
                    {
                        std::sort (g.begin(), g.end());
                        range.store (g[(size_t) ((float) (g.size() - 1) * 0.95f)] - g[(size_t) ((float) (g.size() - 1) * 0.10f)]);
                    }
                }
            }
        }

        float interSamplePeak (float l, float r)
        {
            std::memmove (tpHist.data(), tpHist.data() + 2, sizeof (float) * 14);
            tpHist[14] = l; tpHist[15] = r;
            static const auto taps = []
            {
                std::array<std::array<float, 8>, 4> t {};
                for (int ph = 0; ph < 4; ++ph)
                    for (int k = 0; k < 8; ++k)
                    {
                        auto x = (double) (k - 3) - ph / 4.0;
                        auto sinc = std::abs (x) < 1e-9 ? 1.0 : std::sin (MathConstants<double>::pi * x) / (MathConstants<double>::pi * x);
                        auto win = 0.5 + 0.5 * std::cos (MathConstants<double>::pi * x / 4.5);
                        t[(size_t) ph][(size_t) k] = (float) (sinc * win);
                    }
                return t;
            }();
            float best = 0;
            for (int c = 0; c < 2; ++c)
                for (auto& phase : taps)
                {
                    float acc = 0;
                    for (int k = 0; k < 8; ++k) acc += phase[(size_t) k] * tpHist[(size_t) (k * 2 + c)];
                    best = jmax (best, std::abs (acc));
                }
            return best;
        }
    };

    class LoudnessView final : public Component, public ui::Tickable
    {
    public:
        explicit LoudnessView (Loudness& p) : proc (p)
        {
            reset.onClick = [this] { proc.resetRequested.store (true); };
            reset.setTooltip ("Start measuring again (integrated, range and true peak)");
            addAndMakeVisible (reset);
        }
        void tick() override
        {
            auto st = proc.shortTerm.load();
            needle += 0.25f * ((st > -70.0f ? st : -36.0f) - needle);
            repaint();
        }
        void resized() override   { reset.setBounds (getWidth() - 110, 14, 92, 26); }
        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            ui::drawCard (g, full, 10.0f);
            auto a = full.reduced (18.0f);
            auto accent = proc.accent();
            auto target = Loudness::targets[jlimit (0, 4, roundToInt (proc.value ("target")))];

            // Big numbers
            auto top = a.removeFromTop (96.0f);
            struct Num { const char* label; float v; bool lu; };
            Num nums[] = { { "INTEGRATED", proc.integrated.load(), true }, { "SHORT-TERM", proc.shortTerm.load(), true },
                           { "MOMENTARY", proc.momentary.load(), true }, { "TRUE PEAK", proc.truePeak.load(), false }, { "RANGE", proc.range.load(), false } };
            auto w = (top.getWidth() - 110.0f) / 5.0f;
            for (int i = 0; i < 5; ++i)
            {
                auto cell = Rectangle<float> (top.getX() + w * (float) i, top.getY(), w, top.getHeight());
                g.setColour (ui::dim());
                g.setFont (ui::font (11.0f, true));
                g.drawText (nums[i].label, cell.removeFromTop (18.0f), Justification::centredLeft);
                String txt = i < 3 ? fmtLufs (nums[i].v) : i == 3 ? (nums[i].v <= -99.0f ? String ("-inf") : String (nums[i].v, 1)) : String (nums[i].v, 1);
                auto colour = ui::text();
                if (i == 0 && nums[i].v > -70.0f) colour = std::abs (nums[i].v - target) <= 1.0f ? accent : (nums[i].v > target ? Colour (0xffffb84d) : ui::text());
                if (i == 3 && nums[i].v > -1.0f) colour = Colour (0xffff5a5a);
                g.setColour (colour);
                g.setFont (ui::mono (i == 0 ? 40.0f : 28.0f));
                g.drawText (txt, cell.removeFromTop (46.0f), Justification::centredLeft);
                g.setColour (ui::dim());
                g.setFont (ui::font (11.0f));
                g.drawText (i < 3 ? "LUFS" : i == 3 ? "dBTP" : "LU", cell, Justification::topLeft);
            }

            // A needle for short-term loudness, then the last 60 s
            a.removeFromTop (8.0f);
            auto gaugeArea = a.removeFromLeft (jmin (a.getHeight() * 1.45f, a.getWidth() * 0.34f));
            a.removeFromLeft (16.0f);
            {
                auto box = gaugeArea;
                g.setColour (Colours::black.withAlpha (0.35f));
                g.fillRoundedRectangle (box, 8.0f);
                auto under = box.removeFromBottom (40.0f);
                std::vector<ui::GaugeZone> zones { { -36.0f, target - 1.0f, ui::dim().withAlpha (0.45f) },
                                                   { target - 1.0f, target + 1.0f, accent },
                                                   { target + 1.0f, -6.0f, Colour (0xffffb84d) }, { -6.0f, 0.0f, Colour (0xffff5a5a) } };
                ui::drawNeedleGauge (g, box.reduced (10.0f, 6.0f), needle, -36.0f, 0.0f, zones, "-36", "0", "LUFS");
                auto st = proc.shortTerm.load();
                auto inZone = std::abs (st - target) <= 1.0f;
                g.setColour (st <= -70.0f ? ui::dim() : inZone ? accent : st > target ? Colour (0xffffb84d) : ui::text());
                g.setFont (ui::font (12.0f, true));
                g.drawText (st <= -70.0f ? String ("WAITING FOR SOUND") : inZone ? String ("ON TARGET") : st > target ? String ("LOUDER THAN THE TARGET") : String ("BELOW THE TARGET"),
                            under, Justification::centred);
            }
            auto graph = a;
            auto toY = [&] (float lufs) { return jmap (jlimit (-40.0f, 0.0f, lufs), -40.0f, 0.0f, graph.getBottom(), graph.getY()); };
            g.setColour (accent.withAlpha (0.10f));
            g.fillRect (Rectangle<float> (graph.getX(), toY (target + 1.0f), graph.getWidth(), toY (target - 1.0f) - toY (target + 1.0f)));
            g.setFont (ui::font (10.0f, true));
            for (float db = 0.0f; db >= -40.0f; db -= 10.0f)
            {
                g.setColour (ui::line());
                g.drawHorizontalLine ((int) toY (db), graph.getX(), graph.getRight());
                g.setColour (ui::dim());
                g.drawText (String ((int) db), Rectangle<float> (graph.getRight() - 28.0f, toY (db) - 13.0f, 26.0f, 12.0f), Justification::right);
            }
            g.setColour (accent);
            g.drawText ("TARGET  " + String (Loudness::targetName (roundToInt (proc.value ("target")))), Rectangle<float> (graph.getX() + 4.0f, toY (target + 1.0f) - 14.0f, 300.0f, 12.0f), Justification::left);
            // Coloured by where it sits: on target, below, or above
            Path zonePaths[3];
            auto head = proc.historyHead.load();
            float prevV = -100.0f, prevX = 0;
            for (int i = 0; i < Loudness::historySize; ++i)
            {
                auto v = proc.history[(size_t) ((head + i) % Loudness::historySize)].load();
                auto x = graph.getX() + graph.getWidth() * (float) i / (float) (Loudness::historySize - 1);
                if (v > -70.0f && prevV > -70.0f)
                {
                    auto zone = std::abs (v - target) <= 1.0f ? 1 : v > target ? 2 : 0;
                    zonePaths[zone].startNewSubPath (prevX, toY (prevV));
                    zonePaths[zone].lineTo (x, toY (v));
                }
                prevV = v; prevX = x;
            }
            const Colour zoneColours[] = { ui::text(), accent, Colour (0xffffb84d) };
            for (int z = 0; z < 3; ++z)
            {
                g.setColour (zoneColours[z].withAlpha (0.25f));
                g.strokePath (zonePaths[z], PathStrokeType (5.0f, PathStrokeType::curved, PathStrokeType::rounded));
                g.setColour (zoneColours[z]);
                g.strokePath (zonePaths[z], PathStrokeType (1.8f, PathStrokeType::curved, PathStrokeType::rounded));
            }
            g.setColour (ui::dim());
            g.drawText ("SHORT-TERM, LAST 60 S", graph.removeFromBottom (14.0f), Justification::left);
        }
    private:
        Loudness& proc;
        TextButton reset { "Reset" };
        float needle = -36.0f;
    };

    AudioProcessorEditor* Loudness::createEditor()
    {
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::make_unique<LoudnessView> (*this), {
            { "Target", { { K::segments, "target", "Compare with", false, "The green band in the graph. Integrated turns green when you're within 1 LU." } }, 1.0f },
        }, 1000, 640, 110);
    }

    //==========================================================================
    // KRD - Phase: correlation overall and in the low end, goniometer, mono-compatibility.
    class Phase final : public KordProcessor
    {
    public:
        Phase() : KordProcessor ("KRD - Phase", { false, false, false }) {}
        String tagline() const override   { return "Stereo correlation and mono check"; }
        Colour accent() const override    { return Colour (0xff5ad1c8); }
        AudioProcessorEditor* createEditor() override;
        std::atomic<float> corr { 1 }, lowCorr { 1 }, monoLoss { 0 };

    protected:
        void addParameters (Layout& l) override   { dyn::addBool (l, "mono", "Listen in mono", false); }
        void prepare (double rate, int, int) override
        {
            xo.reset(); xo.hz = 0; xo.set (200.0f, rate);
            c = dyn::coef (400.0, rate);
            lr = ll = rr = llo = rlo = lrlo = sumPow = stPow = 0;
        }
        void process (AudioBuffer<float>& b, int n) override
        {
            if (b.getNumChannels() < 2) return;
            auto* l = b.getWritePointer (0);
            auto* r = b.getWritePointer (1);
            auto mono = value ("mono") > 0.5f;
            for (int i = 0; i < n; ++i)
            {
                float loL, hiL, loR, hiR;
                xo.split (0, l[i], loL, hiL);
                xo.split (1, r[i], loR, hiR);
                lr += c * (l[i] * r[i] - lr); ll += c * (l[i] * l[i] - ll); rr += c * (r[i] * r[i] - rr);
                lrlo += c * (loL * loR - lrlo); llo += c * (loL * loL - llo); rlo += c * (loR * loR - rlo);
                auto m = 0.5f * (l[i] + r[i]);
                sumPow += c * (m * m - sumPow);
                stPow += c * (0.5f * (l[i] * l[i] + r[i] * r[i]) - stPow);
                if (mono) l[i] = r[i] = m;
            }
            auto k = [] (float a, float x, float y) { auto d = std::sqrt (x * y); return d < 1e-10f ? 1.0f : jlimit (-1.0f, 1.0f, a / d); };
            corr.store (k (lr, ll, rr));
            lowCorr.store (k (lrlo, llo, rlo));
            monoLoss.store (stPow < 1e-10f ? 0.0f : jmax (0.0f, -Decibels::gainToDecibels (sumPow / stPow, -60.0f) * 0.5f));
        }
    private:
        dyn::Crossover xo;
        float c = 0.0001f, lr = 0, ll = 0, rr = 0, llo = 0, rlo = 0, lrlo = 0, sumPow = 0, stPow = 0;
    };

    class PhaseView final : public Component, public ui::Tickable
    {
    public:
        explicit PhaseView (Phase& p) : proc (p), scope (p) { scope.correlation = &p.corr; addAndMakeVisible (scope); }
        void tick() override
        {
            scope.tick();
            needleC += 0.2f * (proc.corr.load() - needleC);
            needleL += 0.2f * (proc.lowCorr.load() - needleL);
            repaint();
        }
        void resized() override   { scope.setBounds (getLocalBounds().withTrimmedRight (300)); }
        void paint (Graphics& g) override
        {
            auto side = getLocalBounds().toFloat().removeFromRight (290.0f);
            ui::drawCard (g, side, 10.0f);
            auto a = side.reduced (18.0f);
            auto row = [&] (const String& title, const String& value, const String& note, Colour c)
            {
                auto r = a.removeFromTop (96.0f);
                g.setColour (ui::dim());
                g.setFont (ui::font (11.0f, true));
                g.drawText (title, r.removeFromTop (18.0f), Justification::left);
                g.setColour (c);
                g.setFont (ui::mono (30.0f));
                g.drawText (value, r.removeFromTop (40.0f), Justification::left);
                g.setColour (ui::dim());
                g.setFont (ui::font (12.0f));
                g.drawFittedText (note, r.toNearestInt(), Justification::topLeft, 2);
            };
            auto bad = Colour (0xffff5a5a), warn = Colour (0xffffb84d), good = proc.accent();
            auto c = proc.corr.load(), lc = proc.lowCorr.load(), loss = proc.monoLoss.load();
            auto gaugeRow = [&] (const String& title, float v, float shown, float okFrom, const String& note, Colour col)
            {
                auto r = a.removeFromTop (106.0f);
                g.setColour (ui::dim());
                g.setFont (ui::font (11.0f, true));
                g.drawText (title, r.removeFromTop (16.0f), Justification::left);
                auto gauge = r.removeFromLeft (128.0f).withTrimmedBottom (6.0f);
                ui::drawNeedleGauge (g, gauge, shown, -1.0f, 1.0f,
                                     { { -1.0f, 0.0f, bad.withAlpha (0.85f) }, { 0.0f, okFrom, warn.withAlpha (0.85f) }, { okFrom, 1.0f, good.withAlpha (0.85f) } }, "-1", "+1", "0");
                r.removeFromLeft (12.0f);
                g.setColour (col);
                g.setFont (ui::mono (24.0f));
                g.drawText (String (v, 2), r.removeFromTop (34.0f), Justification::left);
                g.setColour (ui::dim());
                g.setFont (ui::font (11.5f));
                g.drawFittedText (note, r.toNearestInt(), Justification::topLeft, 3);
            };
            gaugeRow ("CORRELATION", c, needleC, 0.3f, c < 0 ? "Out of phase: parts will cancel in mono" : c < 0.3f ? "Very wide" : "Fine", c < 0 ? bad : c < 0.3f ? warn : good);
            gaugeRow ("LOW END (BELOW 200 HZ)", lc, needleL, 0.7f, lc < 0.7f ? "The bass isn't centred: it loses punch in mono and clubs" : "Centred, good", lc < 0.7f ? warn : good);
            row ("LOST IN MONO", "-" + String (loss, 1) + " dB", loss > 3.0f ? "Check on a phone: something cancels" : "Mono-safe", loss > 3.0f ? warn : good);
        }
    private:
        Phase& proc;
        ui::StereoView scope;
        float needleC = 1.0f, needleL = 1.0f;
    };

    AudioProcessorEditor* Phase::createEditor()
    {
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::make_unique<PhaseView> (*this), {
            { "Check", { { K::toggle, "mono", "Listen in mono", false, "Hear it like a phone or club speaker would play it" } }, 1.0f },
        }, 1000, 620, 100);
    }

    //==========================================================================
    // KRD - Spectrum: a big analyzer with peak hold and a note readout under the mouse.
    class Spectrum final : public KordProcessor
    {
    public:
        Spectrum() : KordProcessor ("KRD - Spectrum", { false, false, false }) {}
        String tagline() const override   { return "Frequency analyzer"; }
        Colour accent() const override    { return Colour (0xff59b8ff); }
        AudioProcessorEditor* createEditor() override;
    protected:
        void addParameters (Layout& l) override
        {
            dyn::addChoice (l, "speed", "Speed", { "Fast", "Medium", "Slow" }, 1);
            dyn::addBool (l, "hold", "Peak hold", true);
        }
        void prepare (double, int, int) override {}
        void process (AudioBuffer<float>&, int) override {}   // measuring only
    };

    class SpectrumView final : public Component, public ui::Tickable
    {
    public:
        explicit SpectrumView (Spectrum& p) : proc (p) { peak.fill (-120.0f); }
        void tick() override
        {
            const float smooth[] = { 0.55f, 0.78f, 0.9f };
            spec.update (proc.postTap, proc.getSampleRateSafe(), smooth[jlimit (0, 2, roundToInt (proc.value ("speed")))]);
            for (int i = 0; i < points; ++i)
            {
                auto v = spec.magnitudeAt (hzAt (i));
                peak[(size_t) i] = proc.value ("hold") > 0.5f ? jmax (v, peak[(size_t) i] - 0.15f) : v;
            }
            if (spec.hasData() && (++frame % 2) == 0)
            {
                wfHead = (wfHead + 1) % wfLines;
                for (int i = 0; i < wfPoints; ++i) waterfall[(size_t) wfHead][(size_t) i] = spec.magnitudeAt (wfHz (i));
                wfCount = jmin (wfCount + 1, wfLines);
            }
            repaint();
        }
        void mouseMove (const MouseEvent& e) override   { mouse = e.position; repaint(); }
        void mouseExit (const MouseEvent&) override     { mouse = { -1, -1 }; repaint(); }
        void mouseDown (const MouseEvent&) override     { peak.fill (-120.0f); }

        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            ui::drawCard (g, full, 10.0f);
            auto a = full.reduced (1.0f);
            auto keys = a.removeFromBottom (30.0f).reduced (0.0f, 2.0f);
            g.saveState();
            g.reduceClipRegion (a.toNearestInt());
            ui::drawFrequencyGrid (g, a, 6.0f, -90.0f, 12.0f);
            auto accent = proc.accent();
            // Waterfall: the last two seconds, stepping back into the screen
            for (int k = wfCount - 1; k >= 1; --k)
            {
                auto& line = waterfall[(size_t) ((wfHead - k + wfLines) % wfLines)];
                auto u = (float) k / (float) wfLines;
                auto off = Point<float> (u * 60.0f, -u * a.getHeight() * 0.42f);
                Path p;
                for (int i = 0; i < wfPoints; ++i)
                {
                    auto x = ui::freqToX (wfHz (i), a) + off.x;
                    auto y = jmap (jlimit (-90.0f, 6.0f, line[(size_t) i]), 6.0f, -90.0f, a.getY(), a.getBottom()) + off.y;
                    if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
                }
                g.setColour (accent.withAlpha (0.16f * (1.0f - u) * (1.0f - u)));
                g.strokePath (p, PathStrokeType (1.0f));
            }
            if (spec.hasData())
            {
                auto fill = spec.path (a, 6.0f, -90.0f, true);
                g.setGradientFill (ColourGradient (accent.withAlpha (0.55f), 0.0f, a.getY(), accent.withAlpha (0.05f), 0.0f, a.getBottom(), false));
                g.fillPath (fill);
                g.setColour (accent);
                g.strokePath (spec.path (a, 6.0f, -90.0f, false), PathStrokeType (1.5f));
                if (proc.value ("hold") > 0.5f)
                {
                    Path p;
                    for (int i = 0; i < points; ++i)
                    {
                        auto x = ui::freqToX (hzAt (i), a);
                        auto y = jmap (jlimit (-90.0f, 6.0f, peak[(size_t) i]), 6.0f, -90.0f, a.getY(), a.getBottom());
                        if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
                    }
                    g.setColour (ui::text().withAlpha (0.55f));
                    g.strokePath (p, PathStrokeType (1.0f));
                }
            }
            if (a.contains (mouse))
            {
                auto hz = ui::xToFreq (mouse.x, a);
                auto midi = 69.0f + 12.0f * std::log2 (hz / 440.0f);
                const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
                auto note = roundToInt (midi);
                auto label = (hz < 1000 ? String (roundToInt (hz)) + " Hz" : String (hz / 1000.0f, 2) + " kHz")
                           + "   " + names[((note % 12) + 12) % 12] + String (note / 12 - 1)
                           + "   " + String (spec.magnitudeAt (hz), 1) + " dB";
                g.setColour (ui::text().withAlpha (0.5f));
                g.drawVerticalLine ((int) mouse.x, a.getY(), a.getBottom());
                auto box = Rectangle<float> (mouse.x + 10.0f, a.getY() + 10.0f, 210.0f, 24.0f);
                if (box.getRight() > a.getRight()) box.setX (mouse.x - 220.0f);
                g.setColour (Colours::black.withAlpha (0.7f));
                g.fillRoundedRectangle (box, 5.0f);
                g.setColour (ui::text());
                g.setFont (ui::mono (12.0f));
                g.drawText (label, box, Justification::centred);
            }
            g.restoreState();

            // Piano strip under the spectrum, lined up with the frequencies; the loudest note lights up
            int loudest = -1;
            float loudDb = -200.0f;
            if (spec.hasData())
                for (int m = 24; m <= 108; ++m)
                {
                    auto db = spec.magnitudeAt (midiHz ((float) m));
                    if (db > loudDb) { loudDb = db; loudest = m; }
                }
            auto slot = ui::freqToX (midiHz (61.0f), a) - ui::freqToX (midiHz (60.0f), a);
            g.saveState();
            g.reduceClipRegion (keys.toNearestInt());
            for (int m = 12; m <= 136; ++m)
            {
                if (ui::isBlackKey (m)) continue;
                auto x0 = ui::freqToX (midiHz ((float) m - 0.5f), a) - (ui::isBlackKey (m - 1) ? slot * 0.5f : 0.0f);
                auto x1 = ui::freqToX (midiHz ((float) m + 0.5f), a) + (ui::isBlackKey (m + 1) ? slot * 0.5f : 0.0f);
                auto key = Rectangle<float> (x0, keys.getY(), x1 - x0, keys.getHeight()).reduced (0.5f, 0.0f);
                g.setColour (m == loudest ? accent : Colour (0xffcfd1d6));
                g.fillRoundedRectangle (key, 1.5f);
                if (m % 12 == 0 && slot > 3.0f)
                {
                    g.setColour (Colour (0xff55585e));
                    g.setFont (ui::font (8.5f, true));
                    g.drawText ("C" + String (m / 12 - 1), key.withTrimmedTop (key.getHeight() * 0.55f), Justification::centred);
                }
            }
            for (int m = 12; m <= 136; ++m)
            {
                if (! ui::isBlackKey (m)) continue;
                auto x0 = ui::freqToX (midiHz ((float) m - 0.5f), a), x1 = ui::freqToX (midiHz ((float) m + 0.5f), a);
                auto key = Rectangle<float> (x0, keys.getY(), x1 - x0, keys.getHeight() * 0.58f);
                g.setColour (m == loudest ? accent.darker (0.2f) : Colour (0xff17181b));
                g.fillRoundedRectangle (key, 1.5f);
            }
            g.restoreState();

            g.setColour (ui::dim());
            g.setFont (ui::font (10.0f, true));
            g.drawText ("CLICK TO CLEAR THE PEAKS", full.reduced (14.0f, 8.0f).removeFromTop (14.0f), Justification::topLeft);
            if (loudest >= 0 && loudDb > -80.0f)
            {
                const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
                auto hz = midiHz ((float) loudest);
                g.setColour (accent);
                g.setFont (ui::mono (12.0f));
                g.drawText ("LOUDEST NOTE  " + String (names[loudest % 12]) + String (loudest / 12 - 1) + "  "
                            + (hz < 1000.0f ? String (roundToInt (hz)) + " Hz" : String (hz / 1000.0f, 2) + " kHz"),
                            full.reduced (14.0f, 8.0f).removeFromTop (14.0f).withTrimmedRight (34.0f), Justification::topRight);
            }
        }
    private:
        static constexpr int points = 400, wfPoints = 160, wfLines = 28;
        static float hzAt (int i)   { return 20.0f * std::pow (1000.0f, (float) i / (float) (points - 1)); }
        static float wfHz (int i)   { return 20.0f * std::pow (1000.0f, (float) i / (float) (wfPoints - 1)); }
        static float midiHz (float m)   { return 440.0f * std::pow (2.0f, (m - 69.0f) / 12.0f); }
        std::array<std::array<float, wfPoints>, wfLines> waterfall {};
        int wfHead = 0, wfCount = 0, frame = 0;
        Spectrum& proc;
        ui::Spectrum spec;
        std::array<float, points> peak {};
        Point<float> mouse { -1, -1 };
    };

    AudioProcessorEditor* Spectrum::createEditor()
    {
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::make_unique<SpectrumView> (*this), {
            { "Analyzer", { { K::segments, "speed", "Speed" }, { K::toggle, "hold", "Peak hold" } }, 1.0f },
        }, 1100, 640, 100);
    }

    //==========================================================================
    // KRD - Denoise: spectral noise reduction. Learns the noise from a quiet part, or follows it.
    class Denoise final : public KordProcessor
    {
    public:
        Denoise() : KordProcessor ("KRD - Denoise", { false, true, true }) {}
        String tagline() const override   { return "Removes hiss, hum and room noise"; }
        float reading (const String& name) const override
        {
            // Average over 1..8 kHz: the noise estimate against the signal, and the gain applied.
            double n = 0, s = 0;
            auto k0 = (int) (1000.0 / sr * size), k1 = (int) (8000.0 / sr * size);
            for (int k = k0; k < k1; ++k) { n += shownNoise[(size_t) k].load(); s += shownSignal[(size_t) k].load(); }
            return name == "noiseRatio" ? (float) (n / jmax (1e-12, s)) : lastMeanGain.load();
        }
        std::atomic<float> lastMeanGain { 1.0f };
        Colour accent() const override    { return Colour (0xff8fd14f); }
        AudioProcessorEditor* createEditor() override;

        static constexpr int order = 11, size = 1 << order, hop = size / 4, bins = size / 2 + 1;
        std::array<std::atomic<float>, bins> shownNoise, shownSignal;

        Presets factoryPresets() override
        {
            Presets l;
            addPreset (l, "Vocal: light room noise", [] (KordProcessor& p) { dyn::put (p, "amount", 60); dyn::put (p, "floor", -12); dyn::put (p, "mode", 1); });
            addPreset (l, "Hiss (old sample)", [] (KordProcessor& p) { dyn::put (p, "amount", 80); dyn::put (p, "floor", -18); dyn::put (p, "mode", 1); });
            addPreset (l, "Learn from a quiet part", [] (KordProcessor& p) { dyn::put (p, "mode", 0); dyn::put (p, "learn", 1); });
            return l;
        }

    protected:
        void addParameters (Layout& l) override
        {
            dyn::addChoice (l, "mode", "Noise", { "Learned", "Follow" }, 1);
            dyn::addBool (l, "learn", "Learn", false);
            dyn::addFloat (l, "amount", "Amount", 0, 100, 60, "%");
            dyn::addFloat (l, "floor", "Max reduction", -40, 0, -15, "dB");
            dyn::addFloat (l, "smooth", "Smoothing", 0, 100, 50, "%");
        }

        void prepare (double, int, int) override
        {
            fft = std::make_unique<juce::dsp::FFT> (order);
            window.resize (size);
            for (int i = 0; i < size; ++i)
                window[(size_t) i] = (float) std::sqrt (0.5 - 0.5 * std::cos (MathConstants<double>::twoPi * i / size));   // sqrt-Hann, analysis and synthesis
            for (int c = 0; c < 2; ++c)
            {
                in[c].assign (size, 0.0f); out[c].assign (size * 2, 0.0f);
                gainPrev[c].assign (bins, 1.0f);
            }
            noise.assign (bins, 0.0f);
            minTrack.assign (bins, 1.0e9f);
            smoothMag.assign (bins, 0.0f);
            subMin.assign ((size_t) (subWindows * bins), 1.0e9f);
            subHead = subCount = 0;
            learnSum.assign (bins, 0.0f);
            learnFrames = 0;
            fill = 0; outPos = 0;
            frame.assign (size * 2, 0.0f);
            for (auto& v : shownNoise) v.store (0);
            for (auto& v : shownSignal) v.store (0);
            setLatencySamples (size);
        }

        double tailSeconds() const override   { return (double) size / jmax (1.0, sr); }

        void process (AudioBuffer<float>& b, int n) override
        {
            auto chans = jmin (2, b.getNumChannels());
            for (int i = 0; i < n; ++i)
            {
                for (int c = 0; c < chans; ++c)
                {
                    in[c][(size_t) (size - hop + fill)] = b.getSample (c, i);
                    b.setSample (c, i, out[c][(size_t) (outPos + fill)]);
                }
                if (++fill == hop)
                {
                    fill = 0;
                    runFrame (chans);
                }
            }
        }

    private:
        std::unique_ptr<juce::dsp::FFT> fft;
        std::vector<float> window, frame, noise, minTrack, smoothMag, learnSum, subMin;
        static constexpr int subWindows = 8;
        int subHead = 0, subCount = 0;
        std::vector<float> in[2], out[2], gainPrev[2];
        int fill = 0, outPos = 0, learnFrames = 0;

        void runFrame (int chans)
        {
            auto amount = value ("amount") * 0.01f * 2.0f;          // oversubtraction 0..2
            auto floorGain = Decibels::decibelsToGain (value ("floor"));
            auto smooth = 0.2f + value ("smooth") * 0.007f;          // 0.2 .. 0.9
            auto learning = value ("learn") > 0.5f;
            auto follow = roundToInt (value ("mode")) == 1;

            std::vector<float> mags ((size_t) bins, 0.0f);
            std::vector<std::vector<float>> spectra ((size_t) chans);
            for (int c = 0; c < chans; ++c)
            {
                std::fill (frame.begin(), frame.end(), 0.0f);
                for (int k = 0; k < size; ++k) frame[(size_t) k] = in[c][(size_t) k] * window[(size_t) k];
                fft->performRealOnlyForwardTransform (frame.data(), true);
                spectra[(size_t) c] = frame;
                for (int k = 0; k < bins; ++k)
                    mags[(size_t) k] += std::hypot (frame[(size_t) (2 * k)], frame[(size_t) (2 * k + 1)]) / (float) chans;
            }

            // The noise estimate: learned (an average while Learn is on), or followed (a slowly rising minimum).
            if (learning)
            {
                for (int k = 0; k < bins; ++k) learnSum[(size_t) k] += mags[(size_t) k];
                ++learnFrames;
                for (int k = 0; k < bins; ++k) noise[(size_t) k] = learnSum[(size_t) k] / (float) learnFrames;
            }
            else
            {
                learnSum.assign (bins, 0.0f); learnFrames = 0;
                if (follow)
                {
                    // Minimum statistics: smooth each bin over time (noise jumps around a lot), then take the
                    // lowest smoothed level of the last ~1.6 s (8 sub-windows of ~0.2 s), so it can rise again.
                    auto subLen = jmax (1, roundToInt (0.2 * sr / hop));
                    for (int k = 0; k < bins; ++k)
                    {
                        auto& s = smoothMag[(size_t) k];
                        s = 0.85f * s + 0.15f * mags[(size_t) k];
                        auto& m = minTrack[(size_t) k];
                        m = jmin (m, s);
                        float lowest = m;
                        for (int w = 0; w < subWindows; ++w) lowest = jmin (lowest, subMin[(size_t) (w * bins + k)]);
                        noise[(size_t) k] = lowest * 1.8f;
                    }
                    if (++subCount >= subLen)
                    {
                        subCount = 0;
                        for (int k = 0; k < bins; ++k) subMin[(size_t) (subHead * bins + k)] = minTrack[(size_t) k];
                        subHead = (subHead + 1) % subWindows;
                        minTrack.assign (bins, 1.0e9f);
                    }
                }
            }

            for (int k = 0; k < bins; ++k)
            {
                shownNoise[(size_t) k].store (noise[(size_t) k], std::memory_order_relaxed);
                shownSignal[(size_t) k].store (mags[(size_t) k], std::memory_order_relaxed);
            }

            double gsum = 0;
            for (int c = 0; c < chans; ++c)
            {
                auto& spec = spectra[(size_t) c];
                for (int k = 0; k < bins; ++k)
                {
                    auto m = mags[(size_t) k];
                    auto g = m < 1e-9f ? floorGain : jmax (floorGain, 1.0f - amount * noise[(size_t) k] / m);
                    if (learning) g = 1.0f;   // while learning, let everything through
                    g = smooth * gainPrev[c][(size_t) k] + (1.0f - smooth) * g;
                    gainPrev[c][(size_t) k] = g;
                    gsum += g;
                    spec[(size_t) (2 * k)] *= g;
                    spec[(size_t) (2 * k + 1)] *= g;
                }
                fft->performRealOnlyInverseTransform (spec.data());
                // Overlap-add (sqrt-Hann twice = Hann; at 75% overlap that sums to 2).
                auto& o = out[c];
                std::memmove (o.data(), o.data() + hop, sizeof (float) * (size_t) (o.size() - hop));
                std::fill (o.end() - hop, o.end(), 0.0f);
                for (int k = 0; k < size; ++k) o[(size_t) k] += spec[(size_t) k] * window[(size_t) k] * 0.5f;
                std::memmove (in[c].data(), in[c].data() + hop, sizeof (float) * (size_t) (size - hop));
            }
            outPos = 0;
            lastMeanGain.store ((float) (gsum / jmax (1, chans * bins)));
        }
    };

    class DenoiseView final : public Component, public ui::Tickable
    {
    public:
        explicit DenoiseView (Denoise& p) : proc (p), spectro (Image::RGB, specW, specH, true) {}
        void tick() override
        {
            // One new column per frame: brightness is the sound, red is the share that is noise.
            spectro.moveImageSection (0, 0, 1, 0, specW - 1, specH);
            auto accent = proc.accent();
            for (int y = 0; y < specH; ++y)
            {
                auto hz = 30.0f * std::pow (600.0f, (float) (specH - 1 - y) / (float) (specH - 1));
                auto sig = dbAt (proc.shownSignal, hz), noise = dbAt (proc.shownNoise, hz);
                auto v = jlimit (0.0f, 1.0f, (sig + 95.0f) / 70.0f);
                auto noisy = jlimit (0.0f, 1.0f, (noise - sig + 12.0f) / 12.0f);
                auto base = Colour (0xff07080a).interpolatedWith (accent.darker (0.3f), jmin (1.0f, v * 1.4f))
                                               .interpolatedWith (Colour (0xfff4ffe0), jmax (0.0f, v - 0.6f) * 2.0f);
                spectro.setPixelAt (specW - 1, y, base.interpolatedWith (Colour (0xffff4a4a).withMultipliedBrightness (0.4f + v), noisy * 0.75f * (v > 0.05f ? 1.0f : 0.0f)));
            }
            repaint();
        }
        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            ui::drawCard (g, full, 10.0f);
            auto a = full.reduced (1.0f);
            auto top = a.removeFromTop (a.getHeight() * 0.5f).reduced (12.0f, 0.0f).withTrimmedTop (26.0f).withTrimmedBottom (6.0f);
            {
                g.saveState();
                Path clip;
                clip.addRoundedRectangle (top, 6.0f);
                g.reduceClipRegion (clip);
                g.setImageResamplingQuality (Graphics::mediumResamplingQuality);
                g.drawImage (spectro, top);
                g.setColour (Colours::white.withAlpha (0.10f));
                for (float hz : { 100.0f, 1000.0f, 10000.0f })
                {
                    auto y = jmap (std::log (hz / 30.0f) / std::log (600.0f), 1.0f, 0.0f, top.getY(), top.getBottom());
                    g.drawHorizontalLine ((int) y, top.getX(), top.getRight());
                    g.setColour (ui::dim());
                    g.setFont (ui::font (9.5f, true));
                    g.drawText (hz >= 1000.0f ? String ((int) (hz / 1000.0f)) + "k" : String ((int) hz), Rectangle<float> (top.getX() + 6.0f, y - 12.0f, 40.0f, 11.0f), Justification::left);
                    g.setColour (Colours::white.withAlpha (0.10f));
                }
                g.restoreState();
                g.setColour (ui::line());
                g.drawRoundedRectangle (top, 6.0f, 1.0f);
                g.setColour (ui::dim());
                g.setFont (ui::font (9.5f, true));
                g.drawText ("LAST 12 SECONDS", top.withY (top.getBottom() - 14.0f).withHeight (12.0f).reduced (8.0f, 0.0f), Justification::right);
            }
            g.saveState();
            g.reduceClipRegion (a.toNearestInt());
            ui::drawFrequencyGrid (g, a, 0.0f, -100.0f, 20.0f);
            auto sr = (float) proc.getSampleRateSafe();
            auto curve = [&] (std::array<std::atomic<float>, Denoise::bins>& v, bool filled)
            {
                Path p;
                p.startNewSubPath (a.getX(), a.getBottom());
                for (int i = 0; i < 300; ++i)
                {
                    auto hz = 20.0f * std::pow (1000.0f, (float) i / 299.0f);
                    // Average the bins within about a sixth of an octave, so the line reads smoothly.
                    auto b0 = jlimit (1, Denoise::bins - 1, roundToInt (hz / 1.06f / sr * (float) Denoise::size));
                    auto b1 = jlimit (b0, Denoise::bins - 1, roundToInt (hz * 1.06f / sr * (float) Denoise::size));
                    float sum = 0;
                    for (int k = b0; k <= b1; ++k) sum += v[(size_t) k].load();
                    auto mag = sum / (float) (b1 - b0 + 1);
                    auto db = Decibels::gainToDecibels (mag * 2.0f / (float) Denoise::size, -100.0f) + 4.5f * std::log2 (hz / 1000.0f);
                    auto y = jmap (jlimit (-100.0f, 0.0f, db), 0.0f, -100.0f, a.getY(), a.getBottom());
                    auto x = ui::freqToX (hz, a);
                    if (! filled && i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
                }
                if (filled) { p.lineTo (a.getRight(), a.getBottom()); p.closeSubPath(); }
                return p;
            };
            g.setColour (ui::dim().withAlpha (0.22f));
            g.fillPath (curve (proc.shownSignal, true));
            auto noisePath = curve (proc.shownNoise, true);
            g.setColour (Colour (0xffff5a5a).withAlpha (0.25f));
            g.fillPath (noisePath);
            g.setColour (Colour (0xffff5a5a));
            g.strokePath (curve (proc.shownNoise, false), PathStrokeType (1.6f));
            g.restoreState();
            g.setColour (ui::text());
            g.setFont (ui::font (12.0f, true));
            auto learning = proc.value ("learn") > 0.5f;
            g.drawText (learning ? "LEARNING THE NOISE... play a part with only noise, then switch Learn off"
                                 : "THE SOUND OVER TIME  -  RED: THE NOISE BEING REMOVED", full.reduced (16.0f, 8.0f).removeFromTop (16.0f), Justification::topLeft);
        }
    private:
        static constexpr int specW = 360, specH = 96;
        Denoise& proc;
        Image spectro;
        float dbAt (std::array<std::atomic<float>, Denoise::bins>& v, float hz) const
        {
            auto sr = (float) proc.getSampleRateSafe();
            auto b0 = jlimit (1, Denoise::bins - 1, roundToInt (hz / 1.06f / sr * (float) Denoise::size));
            auto b1 = jlimit (b0, Denoise::bins - 1, roundToInt (hz * 1.06f / sr * (float) Denoise::size));
            float sum = 0;
            for (int k = b0; k <= b1; ++k) sum += v[(size_t) k].load();
            return Decibels::gainToDecibels (sum / (float) (b1 - b0 + 1) * 2.0f / (float) Denoise::size, -100.0f) + 4.5f * std::log2 (hz / 1000.0f);
        }
    };

    AudioProcessorEditor* Denoise::createEditor()
    {
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::make_unique<DenoiseView> (*this), {
            { "Noise", { { K::segments, "mode", "Noise", false, "Follow: finds the noise by itself. Learned: uses what you taught it." },
                         { K::toggle, "learn", "Learn", false, "Switch on during a part with only noise (before the vocal starts), then off" } }, 1.4f },
            { "Reduction", { { K::bigKnob, "amount", "Amount" }, { K::knob, "floor", "Max reduction", false, "Don't go further than this: keeps it natural" },
                             { K::knob, "smooth", "Smoothing", false, "Higher: fewer watery artefacts, a little less removal" } }, 1.8f },
        }, 1100, 640);
    }

    //==========================================================================
    // KRD - Multiband: three bands, each with its own compressor.
    class Multiband final : public KordProcessor
    {
    public:
        Multiband() : KordProcessor ("KRD - Multiband", { false, true, true }) {}
        String tagline() const override   { return "Three-band compressor"; }
        Colour accent() const override    { return Colour (0xffffb84d); }
        AudioProcessorEditor* createEditor() override;
        std::atomic<float> bandGr[3];

        Presets factoryPresets() override
        {
            Presets l;
            addPreset (l, "Master: tame the lows", [] (KordProcessor& p) { dyn::put (p, "x1", 150); dyn::put (p, "x2", 3000); dyn::put (p, "t1", -20); dyn::put (p, "r1", 3); dyn::put (p, "t2", -18); dyn::put (p, "r2", 2); dyn::put (p, "t3", -18); dyn::put (p, "r3", 2); });
            addPreset (l, "Vocal: smooth the mids", [] (KordProcessor& p) { dyn::put (p, "x1", 250); dyn::put (p, "x2", 4000); dyn::put (p, "t2", -26); dyn::put (p, "r2", 3); dyn::put (p, "t1", 0); dyn::put (p, "t3", -22); dyn::put (p, "r3", 2.5f); });
            addPreset (l, "Beat: OTT-style squash", [] (KordProcessor& p) { dyn::put (p, "t1", -35); dyn::put (p, "t2", -35); dyn::put (p, "t3", -35); dyn::put (p, "r1", 8); dyn::put (p, "r2", 8); dyn::put (p, "r3", 8); dyn::put (p, "g1", 6); dyn::put (p, "g2", 6); dyn::put (p, "g3", 8); dyn::put (p, "mix", 40); });
            return l;
        }
        float thrOf (int b) const   { const char* t[] = { "t1", "t2", "t3" }; return value (t[b]); }

    protected:
        void addParameters (Layout& l) override
        {
            dyn::addFloat (l, "x1", "Low / mid", 40, 1000, 150, "Hz", 200.0f, 1.0f);
            dyn::addFloat (l, "x2", "Mid / high", 1000, 12000, 3000, "Hz", 3000.0f, 1.0f);
            const char* tid[] = { "t1", "t2", "t3" }; const char* rid[] = { "r1", "r2", "r3" }; const char* gid[] = { "g1", "g2", "g3" };
            const char* tn[] = { "Low threshold", "Mid threshold", "High threshold" };
            const char* rn[] = { "Low ratio", "Mid ratio", "High ratio" };
            const char* gn[] = { "Low gain", "Mid gain", "High gain" };
            for (int b = 0; b < 3; ++b)
            {
                dyn::addFloat (l, tid[b], tn[b], -60, 0, -18, "dB");
                dyn::addFloat (l, rid[b], rn[b], 1, 20, 3, ":1", 4.0f);
                dyn::addFloat (l, gid[b], gn[b], -12, 12, 0, "dB");
            }
            dyn::addFloat (l, "att", "Attack", 0.1f, 100, 10, "ms", 10.0f);
            dyn::addFloat (l, "rel", "Release", 10, 1000, 150, "ms", 150.0f);
        }
        void prepare (double rate, int, int) override
        {
            xo1.reset(); xo1.hz = 0; xo2.reset(); xo2.hz = 0; ap.reset(); ap.hz = 0;
            for (auto& c : comp) { c.sr = rate; c.reset(); c.scHz = -1; }
            for (auto& g : bandGr) g.store (0);
        }
        void process (AudioBuffer<float>& b, int n) override
        {
            xo1.set (value ("x1"), sr);
            xo2.set (jmax (value ("x2"), value ("x1") * 1.5f), sr);
            ap.set (xo2.hz, sr);
            auto att = value ("att"), rel = value ("rel");
            const char* rid[] = { "r1", "r2", "r3" }; const char* gid[] = { "g1", "g2", "g3" };
            float thr[3], ratio[3], gain[3], maxGr[3] = { 0, 0, 0 };
            for (int k = 0; k < 3; ++k) { thr[k] = thrOf (k); ratio[k] = value (rid[k]); gain[k] = Decibels::decibelsToGain (value (gid[k])); }
            auto chans = jmin (2, b.getNumChannels());
            for (int i = 0; i < n; ++i)
            {
                float band[3][2] = {};
                for (int c = 0; c < chans; ++c)
                {
                    float low, rest, mid, high, apLo, apHi;
                    xo1.split (c, b.getSample (c, i), low, rest);
                    xo2.split (c, rest, mid, high);
                    // The low band goes through the same phase turn as the mid/high split, so they add up flat.
                    ap.split (c, low, apLo, apHi);
                    band[0][c] = apLo + apHi; band[1][c] = mid; band[2][c] = high;
                }
                if (chans == 1) for (auto& bb : band) bb[1] = bb[0];
                float outL = 0, outR = 0;
                for (int k = 0; k < 3; ++k)
                {
                    auto g = comp[k].process (band[k][0], band[k][1], thr[k], ratio[k], 6.0f, att, rel, dyn::Compressor::clean, false);
                    maxGr[k] = jmax (maxGr[k], comp[k].g);
                    outL += band[k][0] * g * gain[k];
                    outR += band[k][1] * g * gain[k];
                }
                b.setSample (0, i, outL);
                if (chans > 1) b.setSample (1, i, outR);
            }
            for (int k = 0; k < 3; ++k) bandGr[k].store (maxGr[k]);
            reportGainReduction (jmax (maxGr[0], maxGr[1], maxGr[2]));
        }
    private:
        dyn::Crossover xo1, xo2, ap;
        dyn::Compressor comp[3];
    };

    class MultibandView final : public Component, public ui::Tickable
    {
    public:
        explicit MultibandView (Multiband& p) : proc (p), drag (p) {}
        void tick() override
        {
            spec.update (proc.postTap, proc.getSampleRateSafe(), 0.8f);
            for (int k = 0; k < 3; ++k) shown[k] = jmax (proc.bandGr[k].load(), shown[k] * 0.85f);
            repaint();
        }
        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            ui::drawCard (g, full, 10.0f);
            auto a = full.reduced (1.0f);
            g.saveState();
            g.reduceClipRegion (a.toNearestInt());
            ui::drawFrequencyGrid (g, a, 6.0f, -84.0f, 12.0f);
            auto x1 = ui::freqToX (proc.value ("x1"), a), x2 = ui::freqToX (proc.value ("x2"), a);
            float edges[4] = { a.getX(), x1, x2, a.getRight() };
            const Colour colours[] = { Colour (0xffff7a59), Colour (0xffffb84d), Colour (0xff59b8ff) };
            const char* names[] = { "LOW", "MID", "HIGH" };
            if (spec.hasData())
            {
                auto fill = spec.path (a, 6.0f, -84.0f, true);
                auto stroke = spec.path (a, 6.0f, -84.0f, false);
                for (int k = 0; k < 3; ++k)
                {
                    g.saveState();
                    g.reduceClipRegion (Rectangle<float> (edges[k], a.getY(), edges[k + 1] - edges[k], a.getHeight()).toNearestInt());
                    g.setGradientFill (ColourGradient (colours[k].withAlpha (0.38f), 0.0f, a.getY(), colours[k].withAlpha (0.04f), 0.0f, a.getBottom(), false));
                    g.fillPath (fill);
                    g.setColour (colours[k].withAlpha (0.8f));
                    g.strokePath (stroke, PathStrokeType (1.1f));
                    g.restoreState();
                }
            }
            for (int k = 0; k < 3; ++k)
            {
                auto band = Rectangle<float> (edges[k], a.getY(), edges[k + 1] - edges[k], a.getHeight());
                g.setColour (colours[k].withAlpha (0.05f + 0.10f * jlimit (0.0f, 1.0f, shown[k] / 6.0f)));
                g.fillRect (band);
                // Gain reduction hangs from the top of each band, glowing while it works.
                auto h = a.getHeight() * 0.6f * jlimit (0.0f, 1.0f, shown[k] / 24.0f);
                auto tower = band.withHeight (h).reduced (jmin (18.0f, band.getWidth() * 0.2f), 0.0f);
                g.setGradientFill (ColourGradient (colours[k].withAlpha (0.85f), 0.0f, tower.getY(), colours[k].withAlpha (0.25f), 0.0f, tower.getBottom(), false));
                g.fillRect (tower);
                g.setColour (colours[k]);
                g.fillRect (tower.removeFromBottom (2.0f));
                g.setColour (colours[k]);
                g.setFont (ui::font (12.0f, true));
                g.drawText (names[k] + String ("  -") + String (shown[k], 1) + " dB", band.reduced (10.0f, 8.0f).removeFromBottom (18.0f), Justification::centred);
                // Threshold as a line
                auto ty = jmap (jlimit (-84.0f, 6.0f, proc.thrOf (k)), 6.0f, -84.0f, a.getY(), a.getBottom());
                float dashes[] = { 5.0f, 4.0f };
                g.drawDashedLine ({ band.getX() + 4.0f, ty, band.getRight() - 4.0f, ty }, dashes, 2, 1.2f);
            }
            for (auto x : { x1, x2 })
            {
                g.setColour (ui::text().withAlpha (0.8f));
                g.drawLine (x, a.getY(), x, a.getBottom(), 1.4f);
                auto grip = Rectangle<float> (10.0f, 34.0f).withCentre ({ x, a.getCentreY() });
                g.setColour (Colour (0xff2b2d33));
                g.fillRoundedRectangle (grip, 3.0f);
                g.setColour (ui::text().withAlpha (0.8f));
                for (int i = -1; i <= 1; ++i) g.drawHorizontalLine ((int) (grip.getCentreY() + (float) i * 5.0f), grip.getX() + 2.0f, grip.getRight() - 2.0f);
            }
            g.restoreState();
            ui::drawHint (g, Rectangle<float> (a.getX() + 12.0f, a.getBottom() - 46.0f, a.getWidth() - 24.0f, 14.0f),
                          "Drag a split line sideways to move it. Drag up or down inside a band to set its threshold.");
        }

        void mouseMove (const MouseEvent& e) override
        {
            auto which = hit (e.position);
            setMouseCursor (which < 2 ? MouseCursor::LeftRightResizeCursor : MouseCursor::UpDownResizeCursor);
        }
        void mouseDown (const MouseEvent& e) override
        {
            dragging = hit (e.position);
            drag.begin (idOf (dragging));
            mouseDrag (e);
        }
        void mouseDrag (const MouseEvent& e) override
        {
            auto a = getLocalBounds().toFloat().reduced (1.0f);
            if (dragging < 2)
                drag.set (idOf (dragging), ui::xToFreq (jlimit (a.getX(), a.getRight(), e.position.x), a));
            else
                drag.set (idOf (dragging), jmap (jlimit (a.getY(), a.getBottom(), e.position.y), a.getY(), a.getBottom(), 6.0f, -84.0f));
            repaint();
        }
        void mouseUp (const MouseEvent&) override   { drag.end (idOf (dragging)); }
    private:
        Multiband& proc;
        ui::ParamDrag drag;
        ui::Spectrum spec;
        float shown[3] = { 0, 0, 0 };
        int dragging = 0;
        static const char* idOf (int which)   { const char* ids[] = { "x1", "x2", "t1", "t2", "t3" }; return ids[jlimit (0, 4, which)]; }
        int hit (Point<float> p) const
        {
            auto a = getLocalBounds().toFloat().reduced (1.0f);
            auto x1 = ui::freqToX (proc.value ("x1"), a), x2 = ui::freqToX (proc.value ("x2"), a);
            if (std::abs (p.x - x1) < 8.0f) return 0;
            if (std::abs (p.x - x2) < 8.0f) return 1;
            return p.x < x1 ? 2 : p.x < x2 ? 3 : 4;
        }
    };

    AudioProcessorEditor* Multiband::createEditor()
    {
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::make_unique<MultibandView> (*this), {
            { "Low", { { K::knob, "t1", "Threshold" }, { K::smallKnob, "r1", "Ratio" }, { K::smallKnob, "g1", "Gain", true } }, 1.3f },
            { "Mid", { { K::knob, "t2", "Threshold" }, { K::smallKnob, "r2", "Ratio" }, { K::smallKnob, "g2", "Gain", true } }, 1.3f },
            { "High", { { K::knob, "t3", "Threshold" }, { K::smallKnob, "r3", "Ratio" }, { K::smallKnob, "g3", "Gain", true } }, 1.3f },
            { "Split and timing", { { K::smallKnob, "x1", "Low / mid" }, { K::smallKnob, "x2", "Mid / high" }, { K::smallKnob, "att", "Attack" }, { K::smallKnob, "rel", "Release" } }, 1.7f },
        }, 1260, 660);
    }

    static Registration loudReg ({ "loudness", "KRD - Loudness", "Analyzer", [] { return std::make_unique<Loudness>(); } });
    static Registration phaseReg ({ "phase", "KRD - Phase", "Analyzer", [] { return std::make_unique<Phase>(); } });
    static Registration specReg ({ "spectrum", "KRD - Spectrum", "Analyzer", [] { return std::make_unique<Spectrum>(); } });
    static Registration denoiseReg ({ "denoise", "KRD - Denoise", "Restoration", [] { return std::make_unique<Denoise>(); } });
    static Registration mbReg ({ "multiband", "KRD - Multiband", "Dynamics", [] { return std::make_unique<Multiband>(); } });
}
