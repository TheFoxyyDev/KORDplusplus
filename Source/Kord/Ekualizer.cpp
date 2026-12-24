#include "KordRegistry.h"
#include "KordUI.h"
#include "Biquad.h"

// KRD - Ekualizer: a 6-band EQ. Every band can be a cut, shelf, bell or notch, and bells and
// shelves can be dynamic: they move only when that band gets loud (or quiet), like a de-esser or
// a resonance tamer. The display shows the spectrum before and after, with the curve on top.
namespace kord
{
    using namespace juce;
    using kord::dsp::Shape;

    namespace eq
    {
        constexpr int numBands = 6;
        const StringArray typeNames { "Low cut", "Low shelf", "Bell", "Notch", "High shelf", "High cut" };
        const StringArray typeShort { "LC", "LS", "Bell", "Notch", "HS", "HC" };
        const StringArray slopeNames { "12", "24", "48" };

        inline Shape shapeFor (int type)
        {
            switch (type)
            {
                case 0: return Shape::lowCut;   case 1: return Shape::lowShelf; case 2: return Shape::bell;
                case 3: return Shape::notch;    case 4: return Shape::highShelf; default: return Shape::highCut;
            }
        }
        inline bool hasGain (int type)    { return type == 1 || type == 2 || type == 4; }
        inline bool isCut (int type)      { return type == 0 || type == 5; }
        inline int stagesFor (int type, int slope)  { return isCut (type) ? (slope == 0 ? 1 : slope == 1 ? 2 : 4) : 1; }

        inline String id (int band, const char* what)   { return "b" + String (band + 1) + "_" + what; }

        // The coefficients of one band (all its stages), used by the audio and by the drawing.
        inline int coefficients (int type, int slope, double hz, double gainDb, double q, double sr, dsp::Coeffs* out)
        {
            auto stages = stagesFor (type, slope);
            for (int s = 0; s < stages; ++s)
            {
                auto stageQ = stages == 1 ? q : dsp::butterworthQ (stages, s) * (q / 0.70710678);
                out[s] = dsp::make (shapeFor (type), hz, gainDb, stageQ, sr);
            }
            return stages;
        }

        const Colour bandColours[numBands] = { Colour (0xffff6b6b), Colour (0xffffb84d), Colour (0xfff5e663),
                                               Colour (0xff5ee68a), Colour (0xff59b8ff), Colour (0xffb98cff) };
    }

    class Ekualizer final : public KordProcessor
    {
    public:
        Ekualizer() : KordProcessor ("KRD - Ekualizer", { true, true, false }) {}

        String tagline() const override   { return "6-band dynamic EQ"; }
        Colour accent() const override    { return Colour (0xff59b8ff); }

        // What each band is doing right now (dynamic bands move): read by the display.
        std::atomic<float> liveGain[eq::numBands] {};

        AudioProcessorEditor* createEditor() override;

        Array<std::pair<String, std::function<void (KordProcessor&)>>> factoryPresets() override
        {
            auto set = [] (KordProcessor& p, int band, bool on, int type, float hz, float gain, float q, float dyn = 0, float thr = -30)
            {
                auto put = [&p] (const String& pid, float v) { if (auto* x = p.param (pid.toRawUTF8())) x->setValueNotifyingHost (x->convertTo0to1 (v)); };
                put (eq::id (band, "on"), on ? 1.0f : 0.0f);
                put (eq::id (band, "type"), (float) type);
                put (eq::id (band, "freq"), hz);
                put (eq::id (band, "gain"), gain);
                put (eq::id (band, "q"), q);
                put (eq::id (band, "dyn"), dyn);
                put (eq::id (band, "thr"), thr);
            };
            Array<std::pair<String, std::function<void (KordProcessor&)>>> list;
            auto add = [&list] (const char* name, std::function<void (KordProcessor&)> fn) { list.add ({ String (name), std::move (fn) }); };
            add ("Vocal: clean and present", [set] (KordProcessor& p)
                    { set (p, 0, true, 0, 90, 0, 0.71f); set (p, 2, true, 2, 300, -2.5f, 1.2f);
                      set (p, 3, true, 2, 3200, 2.0f, 0.9f); set (p, 4, true, 4, 11000, 2.5f, 0.7f); });
            add ("Vocal: tame harshness (dynamic)", [set] (KordProcessor& p)
                    { set (p, 0, true, 0, 80, 0, 0.71f); set (p, 3, true, 2, 3000, 0, 2.5f, -6.0f, -32.0f);
                      set (p, 4, true, 2, 7000, 0, 3.0f, -5.0f, -34.0f); });
            add ("Vocal: air", [set] (KordProcessor& p)
                    { set (p, 0, true, 0, 100, 0, 0.71f); set (p, 4, true, 4, 12000, 3.5f, 0.6f); });
            add ("Beat: make room for vocals", [set] (KordProcessor& p)
                    { set (p, 3, true, 2, 2500, -2.5f, 0.8f); });
            add ("808: tighten the low end", [set] (KordProcessor& p)
                    { set (p, 0, true, 0, 28, 0, 0.71f); set (p, 2, true, 2, 250, -3.0f, 1.0f); set (p, 5, true, 5, 6000, 0, 0.71f); });
            add ("Telephone", [set] (KordProcessor& p)
                    { set (p, 0, true, 0, 400, 0, 0.71f); set (p, 2, true, 2, 1500, 6.0f, 1.0f); set (p, 5, true, 5, 3200, 0, 0.71f); });
            return list;
        }

    protected:
        void addParameters (Layout& layout) override
        {
            const float defaults[eq::numBands] = { 40, 120, 400, 2000, 8000, 18000 };
            const int types[eq::numBands] = { 0, 1, 2, 2, 4, 5 };
            NormalisableRange<float> freq (20.0f, 20000.0f, 0.0f, 1.0f);
            freq.setSkewForCentre (632.0f);
            NormalisableRange<float> q (0.1f, 18.0f, 0.0f, 1.0f);
            q.setSkewForCentre (1.0f);
            for (int b = 0; b < eq::numBands; ++b)
            {
                auto n = "Band " + String (b + 1) + " ";
                layout.add (std::make_unique<AudioParameterBool>   (ParameterID { eq::id (b, "on"), 1 }, n + "On", false));
                layout.add (std::make_unique<AudioParameterChoice> (ParameterID { eq::id (b, "type"), 1 }, n + "Type", eq::typeNames, types[b]));
                layout.add (std::make_unique<AudioParameterFloat>  (ParameterID { eq::id (b, "freq"), 1 }, n + "Freq", freq, defaults[b], AudioParameterFloatAttributes().withLabel ("Hz")));
                layout.add (std::make_unique<AudioParameterFloat>  (ParameterID { eq::id (b, "gain"), 1 }, n + "Gain", NormalisableRange<float> (-24.0f, 24.0f, 0.01f), 0.0f, AudioParameterFloatAttributes().withLabel ("dB")));
                layout.add (std::make_unique<AudioParameterFloat>  (ParameterID { eq::id (b, "q"), 1 }, n + "Q", q, 0.71f));
                layout.add (std::make_unique<AudioParameterChoice> (ParameterID { eq::id (b, "slope"), 1 }, n + "Slope", eq::slopeNames, 1));
                layout.add (std::make_unique<AudioParameterFloat>  (ParameterID { eq::id (b, "dyn"), 1 }, n + "Dynamic", NormalisableRange<float> (-24.0f, 24.0f, 0.01f), 0.0f, AudioParameterFloatAttributes().withLabel ("dB")));
                layout.add (std::make_unique<AudioParameterFloat>  (ParameterID { eq::id (b, "thr"), 1 }, n + "Threshold", NormalisableRange<float> (-60.0f, 0.0f, 0.1f), -30.0f, AudioParameterFloatAttributes().withLabel ("dB")));
            }
            layout.add (std::make_unique<AudioParameterBool> (ParameterID { "analyzer", 1 }, "Analyzer", true));
        }

        void prepare (double rate, int, int channels) override
        {
            numCh = jlimit (1, 2, channels);
            for (auto& b : bands)
            {
                for (auto& ch : b.filters) for (auto& f : ch) f.reset();
                b.detector.reset();
                b.env.setup (rate, 4.0, 90.0);
                b.env.env = 0;
                b.ready = false;
            }
        }

        void process (AudioBuffer<float>& buffer, int n) override
        {
            constexpr int chunk = 32;   // coefficients follow the knobs (and dynamics) every 32 samples
            for (int start = 0; start < n; start += chunk)
            {
                auto len = jmin (chunk, n - start);
                for (int b = 0; b < eq::numBands; ++b)
                    processBand (b, buffer, start, len);
            }
        }

    private:
        struct Band
        {
            dsp::Biquad filters[2][4];
            dsp::Biquad detector;
            dsp::Envelope env;
            int stages = 1;
            double hz = 1000, gain = 0, q = 0.71;   // smoothed
            int type = -1, slope = -1;
            bool ready = false, wasOn = false;
        };
        Band bands[eq::numBands];
        int numCh = 2;

        void processBand (int b, AudioBuffer<float>& buffer, int start, int len)
        {
            auto& band = bands[b];
            auto on = value (eq::id (b, "on").toRawUTF8()) > 0.5f;
            if (! on)
            {
                if (band.wasOn) { for (auto& ch : band.filters) for (auto& f : ch) f.reset(); band.wasOn = false; }
                liveGain[b].store (0.0f, std::memory_order_relaxed);
                return;
            }
            auto type  = roundToInt (value (eq::id (b, "type").toRawUTF8()));
            auto slope = roundToInt (value (eq::id (b, "slope").toRawUTF8()));
            auto hz    = (double) value (eq::id (b, "freq").toRawUTF8());
            auto gain  = (double) value (eq::id (b, "gain").toRawUTF8());
            auto q     = (double) value (eq::id (b, "q").toRawUTF8());
            auto dyn   = (double) value (eq::id (b, "dyn").toRawUTF8());
            auto thr   = (double) value (eq::id (b, "thr").toRawUTF8());

            if (! band.ready || type != band.type || slope != band.slope || ! band.wasOn)
            {
                if (type != band.type || slope != band.slope)
                    for (auto& ch : band.filters) for (auto& f : ch) f.reset();
                band.hz = hz; band.gain = gain; band.q = q;
                band.type = type; band.slope = slope; band.ready = true;
            }
            band.wasOn = true;

            // Glide toward the knob values (log for frequency), about 10 ms.
            auto k = 0.25;
            band.hz   = std::exp (std::log (band.hz) + k * (std::log (hz) - std::log (band.hz)));
            band.q    = std::exp (std::log (band.q) + k * (std::log (q) - std::log (band.q)));
            band.gain += k * (gain - band.gain);

            // Dynamic: how loud this band is right now, and how far past the threshold.
            auto effGain = band.gain;
            if (eq::hasGain (type) && std::abs (dyn) > 0.01)
            {
                band.detector.c = dsp::make (Shape::bandPass, band.hz, 0, jmax (0.5, band.q), sr);
                double peak = 0;
                auto* l = buffer.getReadPointer (0);
                auto* r = buffer.getReadPointer (numCh > 1 ? 1 : 0);
                for (int i = start; i < start + len; ++i)
                    peak = band.env.process (band.detector.process (0.5f * (l[i] + r[i])));
                auto levelDb = Decibels::gainToDecibels (peak, -100.0);
                auto amount = jlimit (0.0, 1.0, (levelDb - thr) / 10.0);   // full range 10 dB past the threshold
                effGain += dyn * amount;
            }
            liveGain[b].store ((float) effGain, std::memory_order_relaxed);

            dsp::Coeffs c[4];
            band.stages = eq::coefficients (type, slope, band.hz, effGain, band.q, sr, c);
            for (int ch = 0; ch < numCh && ch < buffer.getNumChannels(); ++ch)
            {
                auto* d = buffer.getWritePointer (ch, start);
                for (int s = 0; s < band.stages; ++s)
                {
                    auto& f = band.filters[ch][s];
                    f.c = c[s];
                    for (int i = 0; i < len; ++i)
                        d[i] = f.process (d[i]);
                }
            }
        }
    };

    //==========================================================================
    class EkualizerDisplay final : public Component, public SettableTooltipClient
    {
    public:
        EkualizerDisplay (Ekualizer& p) : proc (p) {}

        std::function<void (int)> onSelect;
        int selected = 0;

        void tick()
        {
            if (proc.value ("analyzer") > 0.5f)
            {
                pre.update (proc.preTap, proc.getSampleRateSafe(), 0.82f);
                post.update (proc.postTap, proc.getSampleRateSafe(), 0.82f);
            }
            repaint();
        }

        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            ui::drawCard (g, full, 10.0f);
            auto a = plotArea();
            g.saveState();
            g.reduceClipRegion (a.toNearestInt());

            ui::drawFrequencyGrid (g, a, range, -range, range >= 24.0f ? 6.0f : 3.0f);

            // Spectrum (analyzer dB is on its own scale: 0 dBFS near the top).
            if (proc.value ("analyzer") > 0.5f && post.hasData())
            {
                auto specArea = a;
                g.setColour (ui::dim().withAlpha (0.35f));
                g.strokePath (pre.path (specArea, 6.0f, -84.0f, false), PathStrokeType (1.0f));
                auto fill = post.path (specArea, 6.0f, -84.0f, true);
                g.setGradientFill (ColourGradient (proc.accent().withAlpha (0.30f), 0.0f, a.getY(), proc.accent().withAlpha (0.04f), 0.0f, a.getBottom(), false));
                g.fillPath (fill);
                g.setColour (proc.accent().withAlpha (0.55f));
                g.strokePath (post.path (specArea, 6.0f, -84.0f, false), PathStrokeType (1.1f));
            }

            // Resonance flags: narrow peaks that stick out of their neighbourhood (harsh or boomy spots).
            if (proc.value ("analyzer") > 0.5f && post.hasData())
            {
                constexpr int n = 240;
                std::array<float, n> db {};
                for (int i = 0; i < n; ++i) db[(size_t) i] = post.magnitudeAt (40.0f * std::pow (400.0f, (float) i / (float) (n - 1)));
                struct Hit { int i; float above; };
                std::vector<Hit> hits;
                for (int i = 6; i < n - 6; ++i)
                {
                    float around = 0;
                    for (int k = -12; k <= 12; ++k) around += db[(size_t) jlimit (0, n - 1, i + k)];
                    around /= 25.0f;
                    auto above = db[(size_t) i] - around;
                    bool isPeak = true;
                    for (int k = -3; k <= 3 && isPeak; ++k) if (k != 0 && db[(size_t) (i + k)] > db[(size_t) i]) isPeak = false;
                    if (isPeak && above > 6.0f && db[(size_t) i] > -70.0f) hits.push_back ({ i, above });
                }
                std::sort (hits.begin(), hits.end(), [] (const Hit& x, const Hit& y) { return x.above > y.above; });
                for (size_t h = 0; h < jmin ((size_t) 3, hits.size()); ++h)
                {
                    auto hz = 40.0f * std::pow (400.0f, (float) hits[h].i / (float) (n - 1));
                    auto x = ui::freqToX (hz, a);
                    float dashes[] = { 2.0f, 4.0f };
                    g.setColour (Colour (0xffff5a5a).withAlpha (0.45f));
                    g.drawDashedLine ({ x, a.getY() + 16.0f, x, a.getBottom() }, dashes, 2, 1.0f);
                    Path flag;
                    flag.addTriangle (x - 6.0f, a.getY() + 4.0f, x + 6.0f, a.getY() + 4.0f, x, a.getY() + 14.0f);
                    g.setColour (Colour (0xffff5a5a));
                    g.fillPath (flag);
                    g.setFont (ui::mono (10.5f));
                    g.drawText (hz < 1000.0f ? String (roundToInt (hz)) : String (hz / 1000.0f, 1) + "k",
                                Rectangle<float> (x + 8.0f, a.getY() + 3.0f, 60.0f, 12.0f), Justification::left);
                }
            }

            // Each band's own curve, faint, in its colour.
            for (int b = 0; b < eq::numBands; ++b)
                if (isOn (b))
                {
                    auto curve = curvePath (a, b, false, true);
                    g.setColour (eq::bandColours[b].withAlpha (b == selected ? 0.22f : 0.10f));
                    g.fillPath (curve);
                }

            // The total curve: static (what you set) and live (with the dynamic bands moving).
            auto total = curvePath (a, -1, false, false);
            auto live  = curvePath (a, -1, true, false);
            g.setColour (Colours::white.withAlpha (0.35f));
            g.strokePath (total, PathStrokeType (1.2f));
            g.setColour (ui::text());
            g.strokePath (live, PathStrokeType (2.2f, PathStrokeType::curved, PathStrokeType::rounded));

            // Nodes
            for (int b = 0; b < eq::numBands; ++b)
            {
                auto pos = nodePos (b, a);
                auto on = isOn (b);
                if (! on && b != selected) continue;
                auto col = eq::bandColours[b];
                auto r = Rectangle<float> (b == selected ? 18.0f : 15.0f, b == selected ? 18.0f : 15.0f).withCentre (pos);
                if (on)
                {
                    g.setColour (col.withAlpha (b == hover ? 0.45f : 0.25f));
                    g.fillEllipse (r.expanded (5.0f));
                    g.setColour (col);
                    g.fillEllipse (r);
                    g.setColour (Colours::black.withAlpha (0.8f));
                }
                else
                {
                    g.setColour (col.withAlpha (0.6f));
                    g.drawEllipse (r, 1.5f);
                }
                g.setFont (ui::font (10.5f, true));
                g.drawText (String (b + 1), r, Justification::centred);

                // Dynamic bands: a line from the set gain to where it is now.
                if (on && std::abs (proc.value (eq::id (b, "dyn").toRawUTF8())) > 0.01f && eq::hasGain (type (b)))
                {
                    auto liveY = gainToY (proc.liveGain[b].load(), a);
                    g.setColour (col.withAlpha (0.9f));
                    g.drawLine (pos.x, pos.y, pos.x, liveY, 2.0f);
                    g.fillEllipse (Rectangle<float> (7.0f, 7.0f).withCentre ({ pos.x, liveY }));
                }
            }
            g.restoreState();

            // Readout of the band under the mouse or being dragged.
            auto show = dragging >= 0 ? dragging : hover;
            if (show >= 0 && isOn (show))
            {
                auto pos = nodePos (show, a);
                auto txt = describe (show);
                auto w = (float) GlyphArrangement::getStringWidthInt (ui::mono (12.0f), txt) + 16.0f;
                auto box = Rectangle<float> (w, 22.0f).withCentre ({ pos.x, pos.y - 26.0f });
                box = box.constrainedWithin (a.reduced (2.0f));
                g.setColour (Colours::black.withAlpha (0.8f));
                g.fillRoundedRectangle (box, 5.0f);
                g.setColour (eq::bandColours[show]);
                g.drawRoundedRectangle (box, 5.0f, 1.0f);
                g.setColour (ui::text());
                g.setFont (ui::mono (12.0f));
                g.drawText (txt, box, Justification::centred);
            }

            // Range switch in the corner
            g.setColour (ui::dim());
            g.setFont (ui::font (11.0f, true));
            g.drawText (String::charToString (0x00B1) + String ((int) range) + " dB", rangeButton().toFloat(), Justification::centred);
            g.setColour (ui::line());
            g.drawRoundedRectangle (rangeButton().toFloat(), 4.0f, 1.0f);
        }

        void mouseMove (const MouseEvent& e) override
        {
            auto h = nodeAt (e.position);
            if (h != hover) { hover = h; repaint(); }
            setMouseCursor (h >= 0 ? MouseCursor::DraggingHandCursor : MouseCursor::CrosshairCursor);
        }

        void mouseExit (const MouseEvent&) override   { hover = -1; repaint(); }

        void mouseDown (const MouseEvent& e) override
        {
            if (rangeButton().contains (e.getPosition()))
            {
                range = range >= 24.0f ? 12.0f : range >= 12.0f ? 6.0f : 24.0f;
                repaint();
                return;
            }
            auto b = nodeAt (e.position);
            if (b < 0) return;
            select (b);
            if (e.mods.isPopupMenu()) { showBandMenu (b); return; }
            dragging = b;
            dragStartQ = proc.value (eq::id (b, "q").toRawUTF8());
            dragStartY = e.position.y;
            for (auto* what : { "freq", "gain", "q" })
                if (auto* p = proc.param (eq::id (b, what).toRawUTF8())) p->beginChangeGesture();
        }

        void mouseDrag (const MouseEvent& e) override
        {
            if (dragging < 0) return;
            auto a = plotArea();
            auto b = dragging;
            if (e.mods.isAltDown())
            {
                // Option-drag up/down: width (Q)
                auto q = dragStartQ * std::pow (2.0f, (dragStartY - e.position.y) / 60.0f);
                setParam (eq::id (b, "q"), jlimit (0.1f, 18.0f, q));
                repaint();
                return;
            }
            auto x = jlimit (a.getX(), a.getRight(), e.position.x);
            setParam (eq::id (b, "freq"), jlimit (20.0f, 20000.0f, ui::xToFreq (x, a)));
            if (eq::hasGain (type (b)))
                setParam (eq::id (b, "gain"), jlimit (-range, range, yToGain (e.position.y, a)));
            repaint();
        }

        void mouseUp (const MouseEvent&) override
        {
            if (dragging >= 0)
                for (auto* what : { "freq", "gain", "q" })
                    if (auto* p = proc.param (eq::id (dragging, what).toRawUTF8())) p->endChangeGesture();
            dragging = -1;
        }

        void mouseDoubleClick (const MouseEvent& e) override
        {
            auto a = plotArea();
            auto b = nodeAt (e.position);
            if (b >= 0)
            {
                // Double-click a band: turn it off.
                setParam (eq::id (b, "on"), 0.0f);
                repaint();
                return;
            }
            if (! a.contains (e.position)) return;
            // Double-click empty space: add a band there (the first one that's off).
            for (int i = 0; i < eq::numBands; ++i)
                if (! isOn (i))
                {
                    auto hz = ui::xToFreq (e.position.x, a);
                    auto t = hz < 35.0f ? 0 : hz > 16000.0f ? 5 : 2;
                    setParam (eq::id (i, "type"), (float) t);
                    setParam (eq::id (i, "freq"), hz);
                    setParam (eq::id (i, "gain"), t == 2 ? jlimit (-range, range, yToGain (e.position.y, a)) : 0.0f);
                    setParam (eq::id (i, "q"), 0.71f);
                    setParam (eq::id (i, "on"), 1.0f);
                    select (i);
                    repaint();
                    return;
                }
        }

        void select (int b)
        {
            if (selected == b) return;
            selected = b;
            if (onSelect) onSelect (b);
            repaint();
        }

    private:
        Ekualizer& proc;
        ui::Spectrum pre, post;
        float range = 12.0f;
        int hover = -1, dragging = -1;
        float dragStartQ = 0.71f, dragStartY = 0;

        Rectangle<float> plotArea() const   { return getLocalBounds().toFloat().reduced (1.0f); }
        Rectangle<int> rangeButton() const  { return { getWidth() - 64, 8, 54, 20 }; }

        bool isOn (int b) const  { return proc.value (eq::id (b, "on").toRawUTF8()) > 0.5f; }
        int type (int b) const   { return roundToInt (proc.value (eq::id (b, "type").toRawUTF8())); }

        float gainToY (float db, Rectangle<float> a) const   { return jmap (jlimit (-range * 1.5f, range * 1.5f, db), -range, range, a.getBottom() - 18.0f, a.getY() + 18.0f); }
        float yToGain (float y, Rectangle<float> a) const    { return jmap (y, a.getBottom() - 18.0f, a.getY() + 18.0f, -range, range); }

        Point<float> nodePos (int b, Rectangle<float> a) const
        {
            auto x = ui::freqToX (proc.value (eq::id (b, "freq").toRawUTF8()), a);
            auto t = type (b);
            auto y = eq::hasGain (t) ? gainToY (proc.value (eq::id (b, "gain").toRawUTF8()), a) : gainToY (0.0f, a);
            return { x, y };
        }

        int nodeAt (Point<float> p) const
        {
            auto a = plotArea();
            int best = -1;
            float bestD = 14.0f;
            for (int b = 0; b < eq::numBands; ++b)
            {
                if (! isOn (b) && b != selected) continue;
                auto d = nodePos (b, a).getDistanceFrom (p);
                if (d < bestD) { bestD = d; best = b; }
            }
            return best;
        }

        String describe (int b) const
        {
            auto hz = proc.value (eq::id (b, "freq").toRawUTF8());
            auto f = hz >= 1000.0f ? String (hz / 1000.0f, 2) + " kHz" : String (roundToInt (hz)) + " Hz";
            auto t = type (b);
            String s = eq::typeShort[t] + "  " + f;
            if (eq::hasGain (t)) s << "  " << (proc.value (eq::id (b, "gain").toRawUTF8()) >= 0 ? "+" : "") << String (proc.value (eq::id (b, "gain").toRawUTF8()), 1) << " dB";
            if (! eq::isCut (t)) s << "  Q " << String (proc.value (eq::id (b, "q").toRawUTF8()), 2);
            return s;
        }

        void setParam (const String& pid, float v)
        {
            if (auto* p = proc.param (pid.toRawUTF8()))
                p->setValueNotifyingHost (p->convertTo0to1 (v));
        }

        // One band (b >= 0, filled toward 0 dB) or the sum of all bands (b < 0).
        Path curvePath (Rectangle<float> a, int only, bool live, bool filled) const
        {
            Path p;
            auto sr = proc.getSampleRateSafe();
            const int points = jmax (80, (int) a.getWidth() / 3);
            dsp::Coeffs c[eq::numBands][4];
            int stages[eq::numBands] {};
            for (int b = 0; b < eq::numBands; ++b)
            {
                if (! isOn (b) || (only >= 0 && b != only)) continue;
                auto t = type (b);
                auto gain = live ? (double) proc.liveGain[b].load() : (double) proc.value (eq::id (b, "gain").toRawUTF8());
                stages[b] = eq::coefficients (t, roundToInt (proc.value (eq::id (b, "slope").toRawUTF8())),
                                              proc.value (eq::id (b, "freq").toRawUTF8()), gain,
                                              proc.value (eq::id (b, "q").toRawUTF8()), sr, c[b]);
            }
            for (int i = 0; i <= points; ++i)
            {
                auto x = a.getX() + a.getWidth() * (float) i / (float) points;
                auto hz = (double) ui::xToFreq (x, a);
                double db = 0;
                for (int b = 0; b < eq::numBands; ++b)
                    for (int s = 0; s < stages[b]; ++s)
                        db += c[b][s].magnitudeDb (hz, sr);
                auto y = gainToY ((float) db, a);
                if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
            }
            if (filled)
            {
                p.lineTo (a.getRight(), gainToY (0.0f, a));
                p.lineTo (a.getX(), gainToY (0.0f, a));
                p.closeSubPath();
            }
            return p;
        }

        void showBandMenu (int b)
        {
            PopupMenu m, types, slopes;
            for (int i = 0; i < eq::typeNames.size(); ++i)
                types.addItem (10 + i, eq::typeNames[i], true, type (b) == i);
            for (int i = 0; i < eq::slopeNames.size(); ++i)
                slopes.addItem (20 + i, eq::slopeNames[i] + " dB/oct", eq::isCut (type (b)), roundToInt (proc.value (eq::id (b, "slope").toRawUTF8())) == i);
            m.addSectionHeader ("Band " + String (b + 1));
            m.addSubMenu ("Shape", types);
            m.addSubMenu ("Slope", slopes, eq::isCut (type (b)));
            m.addItem (1, "Reset gain and width");
            m.addItem (2, "Turn off");
            m.showMenuAsync (PopupMenu::Options(), [this, b, safe = SafePointer<EkualizerDisplay> (this)] (int r)
            {
                if (safe == nullptr || r == 0) return;
                if (r >= 10 && r < 20) setParam (eq::id (b, "type"), (float) (r - 10));
                else if (r >= 20 && r < 30) setParam (eq::id (b, "slope"), (float) (r - 20));
                else if (r == 1) { setParam (eq::id (b, "gain"), 0.0f); setParam (eq::id (b, "q"), 0.71f); }
                else if (r == 2) setParam (eq::id (b, "on"), 0.0f);
                repaint();
            });
        }
    };

    //==========================================================================
    // The controls for the selected band. Rebuilt when you pick another band.
    class EkualizerEditor final : public ui::KordEditor
    {
    public:
        explicit EkualizerEditor (Ekualizer& p) : ui::KordEditor (p), eq (p), display (p)
        {
            addAndMakeVisible (display);
            display.onSelect = [this] (int b) { showBand (b); };
            display.setTooltip ("Drag a point to move it. Option-drag up/down for width. Double-click empty space to add a band, "
                                "double-click a point to turn it off, right-click for its shape.");
            for (int b = 0; b < eq::numBands; ++b)
            {
                auto* t = bandTabs.add (new TextButton (String (b + 1)));
                t->setClickingTogglesState (false);
                t->onClick = [this, b] { display.select (b); };
                t->setColour (TextButton::buttonOnColourId, eq::bandColours[b].withAlpha (0.85f));
                addAndMakeVisible (t);
            }
            analyzer = std::make_unique<ui::Switch> (p, "analyzer", "Analyzer");
            addAndMakeVisible (*analyzer);
            int first = 0;
            for (int b = eq::numBands; --b >= 0;)
                if (p.value (eq::id (b, "on").toRawUTF8()) > 0.5f) first = b;
            display.selected = first;
            showBand (first);
            setSize (1000, 640);
        }

        void tick() override
        {
            display.tick();
            for (int b = 0; b < eq::numBands; ++b)
            {
                auto on = eq.value (eq::id (b, "on").toRawUTF8()) > 0.5f;
                bandTabs[b]->setToggleState (b == display.selected, dontSendNotification);
                bandTabs[b]->setAlpha (on || b == display.selected ? 1.0f : 0.55f);
            }
            auto t = roundToInt (eq.value (eq::id (display.selected, "type").toRawUTF8()));
            if (t != shownType) { shownType = t; updateVisibility(); }
        }

    private:
        Ekualizer& eq;
        EkualizerDisplay display;
        OwnedArray<TextButton> bandTabs;
        std::unique_ptr<ui::Switch> onSwitch, analyzer;
        std::unique_ptr<ui::Segments> typeSeg, slopeSeg;
        std::unique_ptr<ui::Knob> freq, gain, q, dyn, thr;
        Rectangle<int> controls, dynArea;
        int shownType = -1;

        void showBand (int b)
        {
            auto colour = eq::bandColours[b];
            onSwitch = std::make_unique<ui::Switch> (eq, eq::id (b, "on").toRawUTF8(), "Band " + String (b + 1));
            typeSeg  = std::make_unique<ui::Segments> (eq, eq::id (b, "type").toRawUTF8(), "Shape");
            slopeSeg = std::make_unique<ui::Segments> (eq, eq::id (b, "slope").toRawUTF8(), "dB/oct");
            typeSeg->setItemLabels ({ "Lo cut", "Lo shelf", "Bell", "Notch", "Hi shelf", "Hi cut" });
            freq = std::make_unique<ui::Knob> (eq, eq::id (b, "freq").toRawUTF8(), "Freq");
            gain = std::make_unique<ui::Knob> (eq, eq::id (b, "gain").toRawUTF8(), "Gain");
            q    = std::make_unique<ui::Knob> (eq, eq::id (b, "q").toRawUTF8(), "Width (Q)");
            dyn  = std::make_unique<ui::Knob> (eq, eq::id (b, "dyn").toRawUTF8(), "Dynamic");
            thr  = std::make_unique<ui::Knob> (eq, eq::id (b, "thr").toRawUTF8(), "Threshold");
            gain->setBipolar (true);
            dyn->setBipolar (true);
            onSwitch->setAccent (colour);
            typeSeg->setAccent (colour);
            slopeSeg->setAccent (colour);
            for (auto* k : { freq.get(), gain.get(), q.get(), dyn.get(), thr.get() }) { k->setAccent (colour); addAndMakeVisible (*k); }
            for (Component* c : { (Component*) onSwitch.get(), (Component*) typeSeg.get(), (Component*) slopeSeg.get() }) addAndMakeVisible (c);
            dyn->setTooltip ("How far this band moves when it gets loud: minus to cut harshness or boom only when it's there, plus to lift.");
            thr->setTooltip ("Level of this band where the dynamic movement starts. The band moves fully 10 dB above it.");
            shownType = -1;
            resized();
            repaint();
        }

        void updateVisibility()
        {
            if (gain == nullptr) return;
            gain->setVisible (eq::hasGain (shownType));
            dyn->setVisible (eq::hasGain (shownType));
            thr->setVisible (eq::hasGain (shownType));
            slopeSeg->setVisible (eq::isCut (shownType));
            q->setVisible (true);
            repaint();
        }

        void layoutContent (Rectangle<int> r) override
        {
            controls = r.removeFromBottom (128);
            r.removeFromBottom (10);
            display.setBounds (r);

            if (freq == nullptr) return;
            auto c = controls.reduced (14, 10);
            auto tabs = c.removeFromLeft (150);
            tabs.removeFromTop (18);
            auto row1 = tabs.removeFromTop (30);
            for (int b = 0; b < eq::numBands; ++b)
                bandTabs[b]->setBounds (row1.removeFromLeft (24).reduced (1, 2));
            tabs.removeFromTop (12);
            onSwitch->setBounds (tabs.removeFromTop (24));

            c.removeFromLeft (16);
            auto shape = c.removeFromLeft (360);
            typeSeg->setBounds (shape.removeFromTop (48).withSizeKeepingCentre (shape.getWidth(), 44));
            shape.removeFromTop (8);
            slopeSeg->setBounds (shape.removeFromTop (48).withSizeKeepingCentre (150, 44));

            c.removeFromLeft (16);
            for (auto* k : { freq.get(), gain.get(), q.get() })
                k->setBounds (c.removeFromLeft (84));
            c.removeFromLeft (16);
            dynArea = c;
            for (auto* k : { dyn.get(), thr.get() })
                k->setBounds (c.removeFromLeft (84));

            if (analyzer) analyzer->setBounds (footerSpace.withSizeKeepingCentre (120, 24).withX (footerSpace.getX() + 20));
            updateVisibility();
        }

        void paintContent (Graphics& g, Rectangle<int>) override
        {
            ui::drawCard (g, controls.toFloat(), 10.0f);
            auto c = controls.reduced (14, 8);
            ui::drawSectionTitle (g, c.removeFromTop (14).withWidth (150), "Bands", eq::bandColours[display.selected]);
            if (dynArea.getWidth() > 0 && dyn != nullptr && dyn->isVisible())
            {
                g.setColour (ui::line());
                g.drawVerticalLine (dynArea.getX() - 8, (float) controls.getY() + 14.0f, (float) controls.getBottom() - 14.0f);
            }
        }
    };

    AudioProcessorEditor* Ekualizer::createEditor()   { return new EkualizerEditor (*this); }

    static Registration ekualizerReg ({ "ekualizer", "KRD - Ekualizer", "EQ", [] { return std::make_unique<Ekualizer>(); } });
}
