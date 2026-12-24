#pragma once

#include "SignatureViews.h"

// More KRD signature displays: a sibilance lamp for the de-esser, an amber CRT for the clipper,
// bouncing echoes for the delay, a sound stage for the imager, an orbit around your head for the
// autopan and rising sparks for the exciter. Plus small shared pieces (piano keys, needle gauges)
// that the analysis and voice plugins use.
namespace kord::ui
{
    using namespace juce;

    inline bool isBlackKey (int midi)   { auto n = ((midi % 12) + 12) % 12; return n == 1 || n == 3 || n == 6 || n == 8 || n == 10; }

    // A half-round needle gauge: value from lo to hi, coloured zones underneath.
    struct GaugeZone { float from, to; Colour colour; };
    inline void drawNeedleGauge (Graphics& g, Rectangle<float> area, float value, float lo, float hi,
                                 const std::vector<GaugeZone>& zones, const String& lowLabel, const String& highLabel, const String& midLabel = {})
    {
        auto c = Point<float> (area.getCentreX(), area.getBottom() - 6.0f);
        auto r = jmin (area.getWidth() * 0.5f - 6.0f, area.getHeight() - 14.0f);
        auto angleOf = [&] (float v) { return jmap (jlimit (lo, hi, v), lo, hi, -MathConstants<float>::pi * 0.42f, MathConstants<float>::pi * 0.42f); };
        // Face
        g.setGradientFill (ColourGradient (Colour (0xff22252b), c.x, c.y - r, Colour (0xff111215), c.x, c.y, false));
        Path face;
        face.addPieSegment (Rectangle<float> (r * 2.0f + 12.0f, r * 2.0f + 12.0f).withCentre (c), -MathConstants<float>::halfPi, MathConstants<float>::halfPi, 0.0f);
        g.fillPath (face);
        for (auto& z : zones)
        {
            Path arc;
            arc.addCentredArc (c.x, c.y, r - 4.0f, r - 4.0f, 0.0f, angleOf (z.from), angleOf (z.to), true);
            g.setColour (z.colour);
            g.strokePath (arc, PathStrokeType (4.0f));
        }
        g.setColour (Colours::white.withAlpha (0.35f));
        for (int i = 0; i <= 10; ++i)
        {
            auto ang = angleOf (lo + (hi - lo) * (float) i / 10.0f);
            auto inner = r - (i % 5 == 0 ? 16.0f : 11.0f);
            g.drawLine (c.x + std::sin (ang) * inner, c.y - std::cos (ang) * inner, c.x + std::sin (ang) * (r - 8.0f), c.y - std::cos (ang) * (r - 8.0f), i % 5 == 0 ? 1.4f : 0.8f);
        }
        g.setFont (font (9.5f, true));
        g.setColour (dim());
        g.drawText (lowLabel, Rectangle<float> (c.x - r - 4.0f, c.y - 14.0f, 40.0f, 12.0f), Justification::left);
        g.drawText (highLabel, Rectangle<float> (c.x + r - 36.0f, c.y - 14.0f, 40.0f, 12.0f), Justification::right);
        if (midLabel.isNotEmpty())
            g.drawText (midLabel, Rectangle<float> (c.x - 20.0f, c.y - r + 18.0f, 40.0f, 12.0f), Justification::centred);
        // Needle
        auto ang = angleOf (value);
        auto tip = Point<float> (c.x + std::sin (ang) * (r - 6.0f), c.y - std::cos (ang) * (r - 6.0f));
        g.setColour (Colours::black.withAlpha (0.5f));
        g.drawLine (c.x + 1.5f, c.y + 1.5f, tip.x + 1.5f, tip.y + 1.5f, 2.2f);
        g.setColour (Colour (0xfff2f2f2));
        g.drawLine (c.x, c.y, tip.x, tip.y, 1.8f);
        g.setGradientFill (ColourGradient (Colour (0xff5b5e64), c.x - 6.0f, c.y - 6.0f, Colour (0xff1b1c1f), c.x + 6.0f, c.y + 6.0f, false));
        g.fillEllipse (Rectangle<float> (12.0f, 12.0f).withCentre (c));
    }

    //==========================================================================
    // KRD - De-esser: the S band on the spectrum with a handle (sideways: frequency, up/down:
    // threshold), a big S that lights up when it works, and the last 4 seconds of sibilance.
    class SibilanceView final : public Component, public Tickable, private ParamDrag
    {
    public:
        SibilanceView (KordProcessor& p, std::atomic<float>& bandLevelDb) : ParamDrag (p), band (bandLevelDb)
        {
            levels.fill (-100.0f);
            ducks.fill (0.0f);
        }

        void tick() override
        {
            pre.update (proc.preTap, proc.getSampleRateSafe(), 0.8f);
            post.update (proc.postTap, proc.getSampleRateSafe(), 0.8f);
            auto v = proc.gainReductionDb.load();
            shownGr = v > shownGr ? v : shownGr * 0.85f + v * 0.15f;
            head = (head + 1) % historySize;
            levels[(size_t) head] = band.load();
            ducks[(size_t) head] = v;
            lamp = jmax (jlimit (0.0f, 1.0f, v / jmax (2.0f, get ("range") * 0.6f)), lamp * 0.86f);
            repaint();
        }

        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            drawCard (g, full, 10.0f);
            auto accent = proc.accent();
            auto side = full.withLeft (full.getRight() - 150.0f).reduced (12.0f, 12.0f);
            auto body = full.withTrimmedRight (150.0f).reduced (1.0f);
            auto strip = body.removeFromBottom (72.0f).reduced (12.0f, 8.0f);
            auto a = body;

            // Spectrum with the S band
            g.saveState();
            g.reduceClipRegion (a.toNearestInt());
            drawFrequencyGrid (g, a, 6.0f, -84.0f, 12.0f);
            auto fx = freqToX (get ("freq"), a);
            auto wide = roundToInt (get ("mode")) == 1;
            g.setGradientFill (ColourGradient (accent.withAlpha (0.05f), fx - 60.0f, 0.0f, accent.withAlpha (0.22f + 0.25f * lamp), fx + 40.0f, 0.0f, false));
            g.fillRect (wide ? a : a.withLeft (fx));
            if (pre.hasData())
            {
                g.saveState();
                g.reduceClipRegion (a.withLeft (fx).toNearestInt());
                g.setColour (Colour (0xffff5a7a).withAlpha (0.75f));
                g.strokePath (pre.path (a, 6.0f, -84.0f, false), PathStrokeType (1.2f));   // what came in, where the S live
                g.restoreState();
                g.setColour (dim().withAlpha (0.35f));
                g.strokePath (pre.path (a.withRight (fx), 6.0f, -84.0f, false), PathStrokeType (1.0f));
                g.setGradientFill (ColourGradient (accent.withAlpha (0.45f), 0.0f, a.getY(), accent.withAlpha (0.04f), 0.0f, a.getBottom(), false));
                g.fillPath (post.path (a, 6.0f, -84.0f, true));
                g.setColour (accent);
                g.strokePath (post.path (a, 6.0f, -84.0f, false), PathStrokeType (1.4f));
            }
            // Detector level and threshold, on their own scale (-60 .. 0 dB)
            auto thrY = detY (get ("thr"), a);
            auto lvl = band.load();
            auto meter = Rectangle<float> (fx + 8.0f, a.getY() + 8.0f, 8.0f, a.getHeight() - 16.0f);
            g.setColour (Colours::black.withAlpha (0.5f));
            g.fillRoundedRectangle (meter, 3.0f);
            auto ly = detY (lvl, a);
            if (ly < meter.getBottom())
            {
                g.setColour (accent.withAlpha (0.9f));
                g.fillRoundedRectangle (meter.withTop (jmax (thrY, ly)), 3.0f);
                if (ly < thrY)
                {
                    g.setColour (Colour (0xffff5a7a));
                    g.fillRoundedRectangle (meter.withTop (ly).withBottom (thrY), 3.0f);
                }
            }
            float dashes[] = { 6.0f, 4.0f };
            g.setColour (text().withAlpha (0.8f));
            g.drawDashedLine ({ wide ? a.getX() : fx, thrY, a.getRight(), thrY }, dashes, 2, 1.2f);
            g.setColour (accent);
            g.drawVerticalLine ((int) fx, a.getY(), a.getBottom());
            g.restoreState();

            // The handle
            auto hp = Point<float> (fx, thrY);
            g.setColour (accent.withAlpha (dragging ? 0.45f : 0.25f));
            g.fillEllipse (Rectangle<float> (30.0f, 30.0f).withCentre (hp));
            g.setColour (accent.brighter (0.3f));
            g.fillEllipse (Rectangle<float> (16.0f, 16.0f).withCentre (hp));
            g.setColour (Colours::black.withAlpha (0.8f));
            g.drawEllipse (Rectangle<float> (16.0f, 16.0f).withCentre (hp), 1.0f);
            auto f = get ("freq");
            auto label = (f >= 1000.0f ? String (f / 1000.0f, 2) + " kHz" : String (roundToInt (f)) + " Hz") + "   " + String (get ("thr"), 1) + " dB";
            auto box = Rectangle<float> (150.0f, 20.0f).withPosition (hp.x + 16.0f, hp.y - 30.0f);
            if (box.getRight() > a.getRight() - 4.0f) box.setX (hp.x - 166.0f);
            box = box.withY (jlimit (a.getY() + 4.0f, a.getBottom() - 24.0f, box.getY()));
            g.setColour (Colours::black.withAlpha (0.7f));
            g.fillRoundedRectangle (box, 4.0f);
            g.setColour (text());
            g.setFont (mono (11.5f));
            g.drawText (label, box, Justification::centred);
            drawHint (g, Rectangle<float> (a.getX() + 12.0f, a.getY() + 6.0f, a.getWidth() - 24.0f, 14.0f),
                      "Drag the dot: sideways for where the S sounds are, up and down for the threshold. Double-click: back to the default.");

            // Timeline: the last 4 seconds of the S band
            g.setColour (Colours::black.withAlpha (0.35f));
            g.fillRoundedRectangle (strip, 6.0f);
            auto sa = strip.reduced (8.0f, 6.0f);
            auto toY = [&] (float db) { return jmap (jlimit (-60.0f, 0.0f, db), -60.0f, 0.0f, sa.getBottom(), sa.getY()); };
            Path lvlPath;
            for (int i = 0; i < historySize; ++i)
            {
                auto idx = (size_t) ((head + 1 + i) % historySize);
                auto x = sa.getX() + sa.getWidth() * (float) i / (float) (historySize - 1);
                if (ducks[idx] > 0.3f)
                {
                    g.setColour (Colour (0xffff5a7a).withAlpha (jlimit (0.15f, 0.6f, ducks[idx] / 10.0f)));
                    g.fillRect (x - 1.5f, sa.getY(), 3.0f, sa.getHeight());
                }
                auto y = toY (levels[idx]);
                if (i == 0) lvlPath.startNewSubPath (x, y); else lvlPath.lineTo (x, y);
            }
            g.setColour (accent);
            g.strokePath (lvlPath, PathStrokeType (1.4f));
            g.setColour (text().withAlpha (0.6f));
            g.drawDashedLine ({ sa.getX(), toY (get ("thr")), sa.getRight(), toY (get ("thr")) }, dashes, 2, 1.0f);
            g.setColour (dim());
            g.setFont (font (9.5f, true));
            g.drawText ("S SOUNDS, LAST 4 SECONDS  -  RED: TURNED DOWN", sa.removeFromTop (12.0f), Justification::topLeft);

            // The S lamp and the reduction ladder
            g.setColour (Colours::black.withAlpha (0.4f));
            g.fillRoundedRectangle (side, 8.0f);
            auto lampArea = side.removeFromTop (side.getHeight() * 0.52f);
            auto glyph = lampArea.reduced (10.0f);
            if (lamp > 0.02f)
            {
                g.setGradientFill (ColourGradient (accent.withAlpha (0.45f * lamp), glyph.getCentreX(), glyph.getCentreY(),
                                                   accent.withAlpha (0.0f), glyph.getCentreX() + glyph.getWidth() * 0.6f, glyph.getCentreY(), true));
                g.fillEllipse (glyph.expanded (10.0f));
            }
            g.setFont (Font (FontOptions (glyph.getHeight() * 0.95f, Font::bold)));
            g.setColour (Colour (0xff2a2b31).interpolatedWith (accent.brighter (0.4f), lamp));
            g.drawText ("S", glyph, Justification::centred);
            g.setColour (dim());
            g.setFont (font (9.5f, true));
            g.drawText (lamp > 0.05f ? "TAMING" : "LISTENING", lampArea.removeFromBottom (14.0f), Justification::centred);

            auto ladder = side.reduced (16.0f, 10.0f);
            auto readout = ladder.removeFromBottom (22.0f);
            auto range = jmax (1.0f, get ("range"));
            const int segs = 14;
            auto segH = ladder.getHeight() / (float) segs;
            for (int i = 0; i < segs; ++i)
            {
                auto seg = Rectangle<float> (ladder.getX(), ladder.getY() + segH * (float) i, ladder.getWidth(), segH).reduced (0.0f, 1.5f);
                auto on = shownGr >= range * (float) (i + 1) / (float) segs - 0.01f;
                auto col = i < segs / 2 ? accent : Colour (0xffff5a7a);
                g.setColour (on ? col : col.withAlpha (0.10f));
                g.fillRoundedRectangle (seg, 2.0f);
            }
            g.setColour (text());
            g.setFont (mono (13.0f));
            g.drawText (shownGr > 0.05f ? "-" + String (shownGr, 1) + " dB" : String ("0.0 dB"), readout, Justification::centred);
        }

        void mouseDown (const MouseEvent& e) override
        {
            dragging = true;
            begin ("freq"); begin ("thr");
            mouseDrag (e);
        }
        void mouseDrag (const MouseEvent& e) override
        {
            auto a = plotArea();
            auto fine = e.mods.isShiftDown();
            auto x = jlimit (a.getX(), a.getRight(), e.position.x), y = jlimit (a.getY(), a.getBottom(), e.position.y);
            if (fine)
            {
                auto d = e.position - last;
                set ("freq", get ("freq") * std::pow (2.0f, d.x * 0.002f));
                set ("thr", get ("thr") - d.y * 0.05f);
            }
            else
            {
                set ("freq", xToFreq (x, a));
                set ("thr", jmap (y, a.getBottom(), a.getY(), -60.0f, 0.0f));
            }
            last = e.position;
            repaint();
        }
        void mouseUp (const MouseEvent&) override   { dragging = false; end ("freq"); end ("thr"); }
        void mouseDoubleClick (const MouseEvent&) override
        {
            begin ("freq"); set ("freq", 6500.0f); end ("freq");
            begin ("thr"); set ("thr", -30.0f); end ("thr");
        }

    private:
        static constexpr int historySize = 120;
        std::atomic<float>& band;
        Spectrum pre, post;
        std::array<float, historySize> levels {}, ducks {};
        int head = 0;
        float shownGr = 0, lamp = 0;
        bool dragging = false;
        Point<float> last;

        Rectangle<float> plotArea() const
        {
            auto body = getLocalBounds().toFloat().withTrimmedRight (150.0f).reduced (1.0f);
            body.removeFromBottom (72.0f);
            return body;
        }
        static float detY (float db, Rectangle<float> a)   { return jmap (jlimit (-60.0f, 0.0f, db), -60.0f, 0.0f, a.getBottom() - 8.0f, a.getY() + 24.0f); }
    };

    //==========================================================================
    // KRD - Klipper: an amber oscilloscope. What gets shaved off glows red outside the ceiling
    // lines; drag up or down on the screen to move the ceiling. Beside it the clip curve and an
    // OVER lamp.
    class CrtClipView final : public Component, public Tickable, private ParamDrag
    {
    public:
        CrtClipView (KordProcessor& p, std::function<float (float, float)> shapeFn) : ParamDrag (p), shape (std::move (shapeFn)) {}

        void tick() override
        {
            auto over = proc.gainReductionDb.load();
            lamp = over > 0.05f ? 1.0f : lamp * 0.85f;
            overShown = over > overShown ? over : overShown * 0.92f;
            repaint();
        }

        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            drawCard (g, full, 10.0f);
            auto accent = proc.accent();
            auto phosphor = accent.interpolatedWith (Colour (0xffffd08a), 0.35f);
            auto side = full.withLeft (full.getRight() - 230.0f).reduced (12.0f, 14.0f);
            auto bezel = full.withTrimmedRight (230.0f).reduced (14.0f, 14.0f);
            for (auto c : { bezel.getTopLeft(), bezel.getTopRight(), bezel.getBottomLeft(), bezel.getBottomRight() })
                drawScrew (g, c + Point<float> (c.x < bezel.getCentreX() ? 9.0f : -9.0f, c.y < bezel.getCentreY() ? 9.0f : -9.0f), 3.5f);
            auto screen = bezel.reduced (22.0f, 18.0f);
            // Bezel and glass
            g.setGradientFill (ColourGradient (Colour (0xff2a2c31), 0.0f, bezel.getY(), Colour (0xff141518), 0.0f, bezel.getBottom(), false));
            g.fillRoundedRectangle (screen.expanded (8.0f), 14.0f);
            g.setGradientFill (ColourGradient (Colour (0xff17130d), screen.getCentreX(), screen.getCentreY(), Colour (0xff050403), screen.getX(), screen.getY(), true));
            g.fillRoundedRectangle (screen, 12.0f);

            g.saveState();
            Path clip;
            clip.addRoundedRectangle (screen, 12.0f);
            g.reduceClipRegion (clip);
            auto a = screen.reduced (10.0f, 12.0f);
            // Graticule
            g.setColour (phosphor.withAlpha (0.10f));
            for (int i = 1; i < 10; ++i) g.drawVerticalLine ((int) (a.getX() + a.getWidth() * (float) i / 10.0f), a.getY(), a.getBottom());
            for (int i = 1; i < 8; ++i)  g.drawHorizontalLine ((int) (a.getY() + a.getHeight() * (float) i / 8.0f), a.getX(), a.getRight());
            g.setColour (phosphor.withAlpha (0.22f));
            g.drawHorizontalLine ((int) a.getCentreY(), a.getX(), a.getRight());
            for (int i = 0; i <= 50; ++i)
            {
                auto x = a.getX() + a.getWidth() * (float) i / 50.0f;
                g.drawVerticalLine ((int) x, a.getCentreY() - 3.0f, a.getCentreY() + 3.0f);
            }

            // Signals (the output is late by the oversampling delay)
            const int n = jmin (AnalyzerTap::size, (int) (proc.getSampleRateSafe() * 0.04));
            auto lat = jlimit (0, AnalyzerTap::size - n, proc.getLatencySamples());
            std::vector<float> preAll ((size_t) (n + lat)), post ((size_t) n);
            proc.preTap.read (preAll.data(), n + lat);
            proc.postTap.read (post.data(), n);
            auto drive = Decibels::decibelsToGain (get ("drive"));
            auto ceiling = Decibels::decibelsToGain (get ("ceil"));
            auto scale = dragScale > 0 ? dragScale : 1.0f / jmax (ceiling * 1.6f, 0.05f);
            auto toY = [&] (float v) { return a.getCentreY() - jlimit (-1.1f, 1.1f, v * scale) * a.getHeight() * 0.5f; };
            auto top = toY (ceiling), bottom = toY (-ceiling);
            maxIn = 0;
            Path in, inFill, out;
            inFill.startNewSubPath (a.getX(), a.getCentreY());
            for (int i = 0; i < n; ++i)
            {
                auto x = a.getX() + a.getWidth() * (float) i / (float) (n - 1);
                auto vi = preAll[(size_t) i] * drive;
                maxIn = jmax (maxIn, std::abs (vi));
                auto yi = toY (vi), yo = toY (post[(size_t) i]);
                inFill.lineTo (x, yi);
                if (i == 0) { in.startNewSubPath (x, yi); out.startNewSubPath (x, yo); }
                else        { in.lineTo (x, yi); out.lineTo (x, yo); }
            }
            inFill.lineTo (a.getRight(), a.getCentreY());
            inFill.closeSubPath();
            // Outside the ceiling: a red zone, and what got shaved off glowing in it
            g.setColour (Colour (0xffff4a3d).withAlpha (0.06f));
            g.fillRect (a.withBottom (top));
            g.fillRect (a.withTop (bottom));
            {
                g.saveState();
                g.excludeClipRegion (Rectangle<float> (a.getX() - 20.0f, top, a.getWidth() + 40.0f, bottom - top).toNearestInt());
                g.setColour (Colour (0xffff4a3d).withAlpha (0.55f));
                g.fillPath (inFill);
                g.setColour (Colour (0xffff6a50));
                g.strokePath (in, PathStrokeType (1.0f));
                g.restoreState();
            }
            // Phosphor trace: a wide soft glow, then the bright line
            g.setColour (phosphor.withAlpha (0.10f));
            g.strokePath (out, PathStrokeType (7.0f, PathStrokeType::curved, PathStrokeType::rounded));
            g.setColour (phosphor.withAlpha (0.28f));
            g.strokePath (out, PathStrokeType (3.2f, PathStrokeType::curved, PathStrokeType::rounded));
            g.setColour (phosphor.brighter (0.5f));
            g.strokePath (out, PathStrokeType (1.3f));
            // Ceiling lines
            for (auto y : { top, bottom })
            {
                g.setColour (Colour (0xffff6a50).withAlpha (dragging ? 1.0f : 0.8f));
                g.drawLine (a.getX(), y, a.getRight(), y, dragging ? 2.0f : 1.4f);
            }
            g.setColour (Colour (0xffff8a70));
            g.setFont (mono (11.0f));
            g.drawText ("CEILING " + String (get ("ceil"), 1) + " dB", Rectangle<float> (a.getRight() - 160.0f, top - 16.0f, 154.0f, 14.0f), Justification::right);
            // Scanlines and glass
            g.setColour (Colours::black.withAlpha (0.20f));
            for (auto y = screen.getY(); y < screen.getBottom(); y += 3.0f)
                g.drawHorizontalLine ((int) y, screen.getX(), screen.getRight());
            g.setGradientFill (ColourGradient (Colours::white.withAlpha (0.07f), screen.getX(), screen.getY(),
                                               Colours::transparentWhite, screen.getX(), screen.getCentreY(), false));
            g.fillRect (screen.withHeight (screen.getHeight() * 0.45f));
            g.restoreState();
            g.setColour (Colours::black);
            g.drawRoundedRectangle (screen, 12.0f, 2.0f);
            g.setColour (dim());
            g.setFont (font (9.5f, true));
            g.drawText ("Drag up or down on the screen to move the ceiling", bezel.withTop (screen.getBottom() + 4.0f), Justification::centred);

            // Side: the clip curve, the OVER lamp
            auto curveBox = side.removeFromTop (side.getWidth());
            g.setColour (Colours::black.withAlpha (0.45f));
            g.fillRoundedRectangle (curveBox, 8.0f);
            auto cb = curveBox.reduced (12.0f);
            g.setColour (line());
            g.drawHorizontalLine ((int) cb.getCentreY(), cb.getX(), cb.getRight());
            g.drawVerticalLine ((int) cb.getCentreX(), cb.getY(), cb.getBottom());
            g.setColour (Colour (0xffff6a50).withAlpha (0.35f));
            float dashes[] = { 4.0f, 3.0f };
            g.drawDashedLine ({ cb.getX(), cb.getY() + cb.getHeight() * 0.25f, cb.getRight(), cb.getY() + cb.getHeight() * 0.25f }, dashes, 2, 1.0f);
            g.drawDashedLine ({ cb.getX(), cb.getY() + cb.getHeight() * 0.75f, cb.getRight(), cb.getY() + cb.getHeight() * 0.75f }, dashes, 2, 1.0f);
            auto soft = get ("soft") * 0.01f;
            Path curve, ident;
            for (int i = 0; i <= 80; ++i)
            {
                auto x = jmap ((float) i, 0.0f, 80.0f, -2.0f, 2.0f);
                auto y = shape (x, soft);
                auto px = jmap (x, -2.0f, 2.0f, cb.getX(), cb.getRight());
                auto py = jmap (y, -2.0f, 2.0f, cb.getBottom(), cb.getY());
                if (i == 0) curve.startNewSubPath (px, py); else curve.lineTo (px, py);
            }
            ident.startNewSubPath (cb.getBottomLeft());
            ident.lineTo (cb.getTopRight());
            g.setColour (dim().withAlpha (0.4f));
            g.strokePath (ident, PathStrokeType (1.0f));
            g.setColour (accent);
            g.strokePath (curve, PathStrokeType (2.2f));
            auto xin = jlimit (0.0f, 2.0f, maxIn / jmax (ceiling, 0.001f));
            auto dot = Point<float> (jmap (xin, -2.0f, 2.0f, cb.getX(), cb.getRight()), jmap (shape (xin, soft), -2.0f, 2.0f, cb.getBottom(), cb.getY()));
            g.setColour (accent.withAlpha (0.35f));
            g.fillEllipse (Rectangle<float> (16.0f, 16.0f).withCentre (dot));
            g.setColour (Colours::white);
            g.fillEllipse (Rectangle<float> (7.0f, 7.0f).withCentre (dot));
            g.setColour (dim());
            g.setFont (font (9.5f, true));
            g.drawText (soft < 0.05f ? "HARD CLIP" : "SOFTNESS " + String (roundToInt (soft * 100.0f)) + "%", curveBox.reduced (8.0f, 4.0f).removeFromBottom (12.0f), Justification::centred);

            side.removeFromTop (14.0f);
            auto lampBox = side.removeFromTop (58.0f);
            g.setColour (Colours::black.withAlpha (0.45f));
            g.fillRoundedRectangle (lampBox, 8.0f);
            auto led = Rectangle<float> (22.0f, 22.0f).withCentre ({ lampBox.getX() + 26.0f, lampBox.getCentreY() });
            if (lamp > 0.02f)
            {
                g.setColour (Colour (0xffff3b2f).withAlpha (0.35f * lamp));
                g.fillEllipse (led.expanded (8.0f));
            }
            g.setGradientFill (ColourGradient (Colour (0xff3a1210).interpolatedWith (Colour (0xffff6a50), lamp), led.getCentreX(), led.getY(),
                                               Colour (0xff1a0807).interpolatedWith (Colour (0xffc0261d), lamp), led.getCentreX(), led.getBottom(), false));
            g.fillEllipse (led);
            g.setColour (Colours::black);
            g.drawEllipse (led, 1.0f);
            g.setColour (text());
            g.setFont (font (11.0f, true));
            g.drawText ("OVER", lampBox.withTrimmedLeft (48.0f).removeFromTop (lampBox.getHeight() * 0.5f), Justification::bottomLeft);
            g.setFont (mono (15.0f));
            g.drawText ("+" + String (overShown, 1) + " dB", lampBox.withTrimmedLeft (48.0f).withTrimmedTop (lampBox.getHeight() * 0.5f), Justification::topLeft);
            side.removeFromTop (10.0f);
            g.setColour (dim());
            g.setFont (font (10.0f, true));
            const char* osNames[] = { "OVERSAMPLING OFF", "OVERSAMPLING 2X", "OVERSAMPLING 4X" };
            g.drawText (osNames[jlimit (0, 2, roundToInt (get ("os")))], side.removeFromTop (14.0f), Justification::centred);
        }

        void mouseDown (const MouseEvent& e) override
        {
            dragging = true;
            dragScale = 1.0f / jmax (Decibels::decibelsToGain (get ("ceil")) * 1.6f, 0.05f);
            begin ("ceil");
            mouseDrag (e);
        }
        void mouseDrag (const MouseEvent& e) override
        {
            auto bezel = getLocalBounds().toFloat().withTrimmedRight (230.0f).reduced (14.0f, 14.0f);
            auto a = bezel.reduced (22.0f, 18.0f).reduced (10.0f, 12.0f);
            auto dist = std::abs (e.position.y - a.getCentreY()) / (a.getHeight() * 0.5f);
            auto gain = jmax (0.001f, dist / dragScale);
            set ("ceil", Decibels::gainToDecibels (gain));
            repaint();
        }
        void mouseUp (const MouseEvent&) override   { dragging = false; dragScale = 0; end ("ceil"); }
        void mouseDoubleClick (const MouseEvent&) override   { begin ("ceil"); set ("ceil", -0.3f); end ("ceil"); }

    private:
        std::function<float (float, float)> shape;
        float lamp = 0, overShown = 0, maxIn = 0, dragScale = 0;
        bool dragging = false;
    };

    //==========================================================================
    // KRD - Delay: the echoes as blips on two bars of the song. With ping-pong they bounce between
    // the left and right lanes; a ball follows them in time. Drag the first echo sideways for the
    // time, drag anywhere else up or down for feedback.
    class EchoView final : public Component, public Tickable, private ParamDrag
    {
    public:
        EchoView (KordProcessor& p, std::function<float()> delaySeconds, std::function<double()> tempo)
            : ParamDrag (p), seconds (std::move (delaySeconds)), bpm (std::move (tempo)) {}

        void tick() override
        {
            auto level = proc.inLevel.takeViewPeak();
            auto now = Time::getMillisecondCounterHiRes() * 0.001;
            if (level > 0.05f && level > envelope * 1.5f && now - lastHit > 0.15) lastHit = now;
            envelope = jmax (level, envelope * 0.9f);
            repaint();
        }

        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            drawCard (g, full, 10.0f);
            auto accent = proc.accent();
            auto a = timeline();
            auto beat = (float) (60.0 / jmax (20.0, bpm()));
            auto span = beat * 8.0f;
            auto t = jmax (0.001f, seconds());
            auto fb = get ("fb") * 0.01f;
            auto pp = get ("pp") > 0.5f;
            auto duck = get ("duck") * 0.01f;
            auto darken = jlimit (0.0f, 1.0f, 1.0f - (std::log2 (get ("lp")) - std::log2 (1000.0f)) / (std::log2 (20000.0f) - std::log2 (1000.0f)));

            // Bars and beats
            g.setFont (font (10.0f, true));
            for (int bt = 0; bt <= 8; ++bt)
            {
                auto x = a.getX() + a.getWidth() * (float) bt / 8.0f;
                g.setColour (line().withAlpha (bt % 4 == 0 ? 1.0f : 0.45f));
                g.drawVerticalLine ((int) x, a.getY(), a.getBottom());
                g.setColour (dim());
                if (bt < 8) g.drawText (bt % 4 == 0 ? "BAR " + String (bt / 4 + 1) : String (bt % 4 + 1),
                                        Rectangle<float> (x + 4.0f, a.getBottom() + 3.0f, 60.0f, 12.0f), Justification::left);
            }
            auto laneL = a.getY() + a.getHeight() * 0.27f, laneR = a.getY() + a.getHeight() * 0.73f, laneC = a.getCentreY();
            g.setColour (Colours::black.withAlpha (0.25f));
            if (pp)
            {
                g.fillRoundedRectangle (a.withY (laneL - a.getHeight() * 0.2f).withHeight (a.getHeight() * 0.4f).reduced (0.0f, 4.0f), 6.0f);
                g.fillRoundedRectangle (a.withY (laneR - a.getHeight() * 0.2f).withHeight (a.getHeight() * 0.4f).reduced (0.0f, 4.0f), 6.0f);
                g.setColour (dim());
                g.setFont (font (11.0f, true));
                g.drawText ("L", Rectangle<float> (a.getX() - 16.0f, laneL - 7.0f, 12.0f, 14.0f), Justification::centred);
                g.drawText ("R", Rectangle<float> (a.getX() - 16.0f, laneR - 7.0f, 12.0f, 14.0f), Justification::centred);
            }
            else
                g.fillRoundedRectangle (a.reduced (0.0f, a.getHeight() * 0.18f), 6.0f);

            // Echo positions
            struct Echo { Point<float> p; float level; };
            std::vector<Echo> echoes;
            auto duckNow = 1.0f - duck * jlimit (0.0f, 1.0f, envelope * 2.5f);
            echoes.push_back ({ { a.getX(), pp ? laneC : laneC }, 1.0f });
            float level = 1.0f;
            for (int k = 1; k < 64; ++k)
            {
                level *= (k == 1 ? 1.0f : jmax (0.0001f, fb));
                if (level < 0.015f) break;
                auto x = a.getX() + a.getWidth() * (t * (float) k) / span;
                if (x > a.getRight()) break;
                echoes.push_back ({ { x, pp ? (k % 2 == 1 ? laneL : laneR) : laneC }, level * duckNow });
            }
            // Arcs between echoes
            for (size_t i = 1; i < echoes.size(); ++i)
            {
                auto p0 = echoes[i - 1].p, p1 = echoes[i].p;
                Path arc;
                arc.startNewSubPath (p0);
                auto lift = pp ? 0.0f : -jmin (a.getHeight() * 0.32f, (p1.x - p0.x) * 0.6f);
                arc.quadraticTo ((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f + lift, p1.x, p1.y);
                float dashes[] = { 3.0f, 4.0f };
                Path dashed;
                PathStrokeType (1.0f).createDashedStroke (dashed, arc, dashes, 2);
                g.setColour (accent.withAlpha (0.3f * echoes[i].level + 0.1f));
                g.fillPath (dashed);
            }
            // Blips: a little burst, quieter and duller each time
            auto blipH = a.getHeight() * (pp ? 0.36f : 0.62f);
            for (size_t i = 0; i < echoes.size(); ++i)
            {
                auto e = echoes[i];
                auto h = blipH * jmax (0.05f, e.level);
                auto w = jmin (46.0f, jmax (10.0f, a.getWidth() * t / span * 0.6f)) * (1.0f + 0.04f * (float) i * darken);
                Path blip;
                for (int s = 0; s <= 40; ++s)
                {
                    auto u = (float) s / 40.0f;
                    auto env = std::exp (-u * 4.0f) * (1.0f - std::exp (-u * 60.0f));
                    auto wob = std::sin (u * (26.0f - 14.0f * darken * jmin (1.0f, (float) i * 0.25f))) * env;
                    auto x = e.p.x + u * w;
                    auto y = e.p.y - wob * h * 0.5f;
                    if (s == 0) blip.startNewSubPath (x, y); else blip.lineTo (x, y);
                }
                auto col = i == 0 ? text() : accent.interpolatedWith (dim(), jmin (0.7f, darken * (float) i * 0.12f));
                g.setColour (col.withAlpha (0.18f));
                g.strokePath (blip, PathStrokeType (5.0f));
                g.setColour (col.withAlpha (i == 0 ? 1.0f : jlimit (0.25f, 1.0f, e.level + 0.2f)));
                g.strokePath (blip, PathStrokeType (1.6f));
                g.fillEllipse (Rectangle<float> (i == 1 ? 9.0f : 6.0f, i == 1 ? 9.0f : 6.0f).withCentre (e.p));
            }
            if (echoes.size() > 1)
            {
                auto p1 = echoes[1].p;
                g.setColour (accent.withAlpha (dragTime ? 0.5f : 0.25f));
                g.fillEllipse (Rectangle<float> (24.0f, 24.0f).withCentre (p1));
            }
            // The ball: travels the echoes in real time after each hit (or loops when it's quiet)
            {
                auto now = Time::getMillisecondCounterHiRes() * 0.001;
                auto since = (float) (now - lastHit);
                auto pos = since < span ? since : std::fmod (since, span);
                auto k = (int) std::floor (pos / t);
                if (k + 1 < (int) echoes.size())
                {
                    auto u = (pos - (float) k * t) / t;
                    auto p0 = echoes[(size_t) k].p, p1 = echoes[(size_t) k + 1].p;
                    auto lift = pp ? 0.0f : -jmin (a.getHeight() * 0.32f, (p1.x - p0.x) * 0.6f);
                    auto mid = Point<float> ((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f + lift);
                    auto q = p0 * ((1 - u) * (1 - u)) + mid * (2 * (1 - u) * u) + p1 * (u * u);
                    auto alpha = jlimit (0.2f, 1.0f, echoes[(size_t) k + 1].level + 0.2f);
                    g.setColour (accent.withAlpha (0.3f * alpha));
                    g.fillEllipse (Rectangle<float> (22.0f, 22.0f).withCentre (q));
                    g.setColour (Colours::white.withAlpha (alpha));
                    g.fillEllipse (Rectangle<float> (8.0f, 8.0f).withCentre (q));
                }
            }

            // Header
            auto head = full.reduced (18.0f, 8.0f).removeFromTop (16.0f);
            g.setFont (mono (12.0f));
            g.setColour (text());
            auto note = get ("sync") > 0.5f ? proc.param ("time")->getCurrentValueAsText() + "  " : String();
            g.drawText (note + String (roundToInt (t * 1000.0f)) + " ms   " + String (bpm(), 1) + " BPM   feedback " + String (roundToInt (fb * 100.0f)) + "%",
                        head, Justification::topRight);
            if (duck > 0.01f)
            {
                g.setColour (envelope > 0.1f ? accent : dim());
                g.setFont (font (10.0f, true));
                g.drawText (envelope > 0.1f ? "DUCKING: echoes wait for the gap" : "DUCKING ON", head, Justification::topLeft);
            }
            else
                drawHint (g, head, "Drag the first echo sideways for the time, anywhere else up or down for feedback.");
        }

        void mouseDown (const MouseEvent& e) override
        {
            auto a = timeline();
            auto beat = (float) (60.0 / jmax (20.0, bpm()));
            auto x1 = a.getX() + a.getWidth() * seconds() / (beat * 8.0f);
            dragTime = std::abs (e.position.x - x1) < 18.0f;
            startFb = get ("fb");
            begin (dragTime ? (get ("sync") > 0.5f ? "time" : "ms") : "fb");
            mouseDrag (e);
        }
        void mouseDrag (const MouseEvent& e) override
        {
            auto a = timeline();
            if (dragTime)
            {
                auto beat = (float) (60.0 / jmax (20.0, bpm()));
                auto secs = jmax (0.001f, (e.position.x - a.getX()) / a.getWidth() * beat * 8.0f);
                if (get ("sync") > 0.5f)
                {
                    const float beats[] = { 0.25f, 1.0f / 3.0f, 0.375f, 0.5f, 2.0f / 3.0f, 0.75f, 1.0f, 1.5f, 2.0f, 4.0f };
                    int best = 0;
                    for (int i = 1; i < 10; ++i)
                        if (std::abs (std::log (beats[i] * beat / secs)) < std::abs (std::log (beats[best] * beat / secs))) best = i;
                    set ("time", (float) best);
                }
                else
                    set ("ms", secs * 1000.0f);
            }
            else
                set ("fb", startFb - (float) e.getDistanceFromDragStartY() * (e.mods.isShiftDown() ? 0.05f : 0.3f));
            repaint();
        }
        void mouseUp (const MouseEvent&) override
        {
            end (dragTime ? (get ("sync") > 0.5f ? "time" : "ms") : "fb");
            dragTime = false;
        }
        void mouseDoubleClick (const MouseEvent&) override   { begin ("fb"); set ("fb", 30.0f); end ("fb"); }

    private:
        std::function<float()> seconds;
        std::function<double()> bpm;
        double lastHit = -100.0;
        float envelope = 0, startFb = 0;
        bool dragTime = false;
        Rectangle<float> timeline() const   { return getLocalBounds().toFloat().reduced (34.0f, 30.0f).withTrimmedBottom (8.0f); }
    };

    //==========================================================================
    // KRD - Imager: a sound stage seen from above. The fan is the width (drag its edges), the top
    // handle the balance; dots are the sound itself. Mono bass shows as a narrow core.
    class StageView final : public Component, public Tickable, private ParamDrag
    {
    public:
        StageView (KordProcessor& p, std::atomic<float>& corr) : ParamDrag (p), correlation (corr) {}

        void tick() override
        {
            proc.postTapL.read (bufL.data(), points);
            proc.postTapR.read (bufR.data(), points);
            shownCorr += 0.2f * (correlation.load() - shownCorr);
            repaint();
        }

        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            drawCard (g, full, 10.0f);
            auto accent = proc.accent();
            auto geo = geometry();
            auto c = geo.first;
            auto R = geo.second;
            auto pi = MathConstants<float>::pi;
            auto at = [&] (float ang, float r) { return Point<float> (c.x - std::sin (ang) * r, c.y - std::cos (ang) * r); };   // + angle = left

            // Floor: rings and rays
            for (int i = 1; i <= 4; ++i)
            {
                Path ring;
                ring.addCentredArc (c.x, c.y, R * (float) i / 4.0f, R * (float) i / 4.0f, 0.0f, -pi * 0.5f, pi * 0.5f, true);
                g.setColour (line().withAlpha (i == 4 ? 0.9f : 0.45f));
                g.strokePath (ring, PathStrokeType (1.0f));
            }
            for (int d = -90; d <= 90; d += 15)
            {
                auto ang = (float) d * pi / 180.0f;
                g.setColour (line().withAlpha (d % 45 == 0 ? 0.6f : 0.25f));
                g.drawLine (Line<float> (c, at (ang, R)), 1.0f);
            }

            // The width fan
            auto width = get ("width") / 100.0f;
            auto bal = get ("pan") / 100.0f * pi * 0.25f;
            auto half = jmin (pi * 0.5f, width * pi * 0.25f);
            auto lo = jlimit (-pi * 0.5f, pi * 0.5f, -bal - half), hi = jlimit (-pi * 0.5f, pi * 0.5f, -bal + half);
            Path fan;
            fan.startNewSubPath (c);
            for (int i = 0; i <= 40; ++i) fan.lineTo (at (jmap ((float) i, 0.0f, 40.0f, lo, hi), R));
            fan.closeSubPath();
            g.setGradientFill (ColourGradient (accent.withAlpha (0.38f), c.x, c.y, accent.withAlpha (0.05f), c.x, c.y - R, true));
            g.fillPath (fan);
            g.setColour (accent.withAlpha (0.8f));
            g.strokePath (fan, PathStrokeType (1.2f));

            // Mono bass core
            auto monoBass = get ("monobass") > 0.5f;
            {
                auto r = R * 0.3f;
                Path core;
                if (monoBass)
                {
                    core.startNewSubPath (c);
                    for (int i = 0; i <= 10; ++i) core.lineTo (at (jmap ((float) i, 0.0f, 10.0f, -0.06f, 0.06f) - bal, r));
                    core.closeSubPath();
                    g.setColour (Colour (0xffffb84d).withAlpha (0.55f));
                    g.fillPath (core);
                    g.setColour (Colour (0xffffb84d));
                    g.setFont (font (10.0f, true));
                    g.drawText ("BASS BELOW " + String (roundToInt (get ("bassHz"))) + " HZ: MONO", Rectangle<float> (c.x + 12.0f, c.y - r - 4.0f, 200.0f, 14.0f), Justification::left);
                }
            }

            // Speakers
            for (auto side : { -1.0f, 1.0f })
            {
                auto p = at (side * pi * 0.25f, R + 18.0f);
                auto box = Rectangle<float> (26.0f, 34.0f).withCentre (p);
                g.setGradientFill (ColourGradient (Colour (0xff34373d), box.getX(), box.getY(), Colour (0xff17181b), box.getRight(), box.getBottom(), false));
                g.fillRoundedRectangle (box, 4.0f);
                g.setColour (Colours::black);
                g.fillEllipse (Rectangle<float> (14.0f, 14.0f).withCentre (box.getCentre().translated (0.0f, 5.0f)));
                g.fillEllipse (Rectangle<float> (7.0f, 7.0f).withCentre (box.getCentre().translated (0.0f, -9.0f)));
                g.setColour (dim());
                g.setFont (font (10.0f, true));
                g.drawText (side > 0 ? "L" : "R", box.translated (side > 0 ? -24.0f : 24.0f, 0.0f), Justification::centred);
            }

            // The sound: every sample as a dot on the stage
            float maxAmp = 0.0001f;
            for (int i = 0; i < points; ++i) maxAmp = jmax (maxAmp, std::abs (bufL[(size_t) i]), std::abs (bufR[(size_t) i]));
            auto norm = 1.0f / jmax (0.25f, maxAmp * 1.2f);
            for (int i = 0; i < points; i += 2)
            {
                auto l = bufL[(size_t) i] * norm, r = bufR[(size_t) i] * norm;
                auto m = 0.5f * (l + r), s = 0.5f * (l - r);
                if (m < 0) { m = -m; s = -s; }
                auto amp = std::sqrt (l * l + r * r) * 0.75f;
                if (amp < 0.02f) continue;
                auto ang = std::atan2 (s, m);
                g.setColour (accent.brighter (0.5f).withAlpha (0.35f));
                g.fillEllipse (Rectangle<float> (2.6f, 2.6f).withCentre (at (ang, jmin (1.0f, amp) * R)));
            }

            // Handles: fan edges (width) and the top (balance)
            for (auto ang : { lo, hi })
            {
                auto p = at (ang, R * 0.82f);
                g.setColour (accent.withAlpha (0.3f));
                g.fillEllipse (Rectangle<float> (22.0f, 22.0f).withCentre (p));
                g.setColour (accent.brighter (0.3f));
                g.fillEllipse (Rectangle<float> (11.0f, 11.0f).withCentre (p));
            }
            auto top = at (-bal, R * 0.55f);
            g.setColour (Colours::white.withAlpha (0.9f));
            g.fillEllipse (Rectangle<float> (10.0f, 10.0f).withCentre (top));
            g.setColour (Colours::black);
            g.drawEllipse (Rectangle<float> (10.0f, 10.0f).withCentre (top), 1.0f);

            // Listener
            auto headBox = Rectangle<float> (30.0f, 34.0f).withCentre (c.translated (0.0f, 6.0f));
            g.setColour (Colour (0xff2c2f35));
            g.fillEllipse (headBox.withSizeKeepingCentre (8.0f, 14.0f).translated (-15.0f, 0.0f));
            g.fillEllipse (headBox.withSizeKeepingCentre (8.0f, 14.0f).translated (15.0f, 0.0f));
            g.setGradientFill (ColourGradient (Colour (0xff4a4e56), headBox.getX(), headBox.getY(), Colour (0xff1f2125), headBox.getRight(), headBox.getBottom(), false));
            g.fillEllipse (headBox);
            Path nose;
            nose.addTriangle (c.x - 4.0f, headBox.getY() + 2.0f, c.x + 4.0f, headBox.getY() + 2.0f, c.x, headBox.getY() - 5.0f);
            g.fillPath (nose);

            // Readouts and correlation
            auto info = full.reduced (18.0f, 10.0f);
            g.setColour (text());
            g.setFont (mono (12.0f));
            g.drawText ("WIDTH " + String (roundToInt (get ("width"))) + "%   BALANCE " + String (roundToInt (get ("pan"))), info.removeFromTop (16.0f), Justification::topRight);
            drawHint (g, Rectangle<float> (full.getX() + 18.0f, full.getY() + 10.0f, 420.0f, 14.0f), "Drag the fan's edges for width, the white dot for balance.");
            auto bar = Rectangle<float> (full.getX() + 18.0f, full.getBottom() - 26.0f, full.getWidth() - 36.0f, 8.0f);
            g.setColour (Colours::black.withAlpha (0.45f));
            g.fillRoundedRectangle (bar, 4.0f);
            auto cx = bar.getCentreX(), vx = jmap (jlimit (-1.0f, 1.0f, shownCorr), -1.0f, 1.0f, bar.getX(), bar.getRight());
            g.setColour (shownCorr < 0 ? Colour (0xffff5a5a) : accent);
            g.fillRoundedRectangle (Rectangle<float> (jmin (cx, vx), bar.getY(), std::abs (vx - cx), bar.getHeight()), 4.0f);
            g.setColour (dim());
            g.setFont (font (9.5f, true));
            g.drawText ("-1  OUT OF PHASE", bar.translated (0.0f, -13.0f).withHeight (12.0f), Justification::left);
            g.drawText ("CORRELATION " + String (shownCorr, 2), bar.translated (0.0f, -13.0f).withHeight (12.0f), Justification::centred);
            g.drawText ("MONO  +1", bar.translated (0.0f, -13.0f).withHeight (12.0f), Justification::right);
        }

        void mouseDown (const MouseEvent& e) override
        {
            auto geo = geometry();
            auto bal = get ("pan") / 100.0f * MathConstants<float>::pi * 0.25f;
            auto top = Point<float> (geo.first.x + std::sin (bal) * geo.second * 0.55f, geo.first.y - std::cos (bal) * geo.second * 0.55f);
            dragBalance = e.position.getDistanceFrom (top) < 16.0f;
            begin (dragBalance ? "pan" : "width");
            mouseDrag (e);
        }
        void mouseDrag (const MouseEvent& e) override
        {
            auto geo = geometry();
            auto d = e.position - geo.first;
            auto ang = std::atan2 (-d.x, -d.y);   // + is left
            auto quarter = MathConstants<float>::pi * 0.25f;
            if (dragBalance)
                set ("pan", -ang / quarter * 100.0f);
            else
            {
                auto bal = get ("pan") / 100.0f * quarter;
                set ("width", std::abs (ang + bal) / quarter * 100.0f);
            }
            repaint();
        }
        void mouseUp (const MouseEvent&) override   { end (dragBalance ? "pan" : "width"); }
        void mouseDoubleClick (const MouseEvent&) override
        {
            begin ("width"); set ("width", 100.0f); end ("width");
            begin ("pan"); set ("pan", 0.0f); end ("pan");
        }

    private:
        static constexpr int points = 1024;
        std::atomic<float>& correlation;
        std::array<float, points> bufL {}, bufR {};
        float shownCorr = 1.0f;
        bool dragBalance = false;

        std::pair<Point<float>, float> geometry() const
        {
            auto a = getLocalBounds().toFloat().reduced (20.0f, 26.0f).withTrimmedBottom (40.0f);
            auto R = jmin (a.getWidth() * 0.5f - 50.0f, a.getHeight() - 26.0f);
            return { Point<float> (a.getCentreX(), a.getBottom()), R };
        }
    };

    //==========================================================================
    // KRD - Autopan: seen from above, the sound circles in front of your head from ear to ear.
    // The lit arc is the depth (drag sideways on it); the speakers glow with what each side gets.
    class OrbitView final : public Component, public Tickable, private ParamDrag
    {
    public:
        OrbitView (KordProcessor& p, std::function<float (float)> wave, std::function<float()> phaseNow)
            : ParamDrag (p), waveAt (std::move (wave)), phase (std::move (phaseNow)) {}

        void tick() override
        {
            auto pan = waveAt (phase()) * get ("depth") * 0.01f;
            trail[(size_t) head] = pan;
            head = (head + 1) % trailSize;
            level = jmax (proc.inLevel.takeViewPeak(), level * 0.9f);
            repaint();
        }

        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            drawCard (g, full, 10.0f);
            auto accent = proc.accent();
            auto pi = MathConstants<float>::pi;
            auto geo = geometry();
            auto c = geo.first;
            auto R = geo.second;
            auto stretch = stretchOf (R);
            auto at = [&] (float pan, float r) { auto ang = pan * pi * 0.5f; return Point<float> (c.x + std::sin (ang) * r * stretch, c.y - std::cos (ang) * r); };
            auto depth = get ("depth") * 0.01f;

            // The orbit track and the depth arc
            Path track, lit;
            track.addCentredArc (c.x, c.y, R * stretch, R, 0.0f, -pi * 0.5f, pi * 0.5f, true);
            g.setColour (line());
            g.strokePath (track, PathStrokeType (10.0f, PathStrokeType::curved, PathStrokeType::rounded));
            lit.addCentredArc (c.x, c.y, R * stretch, R, 0.0f, -pi * 0.5f * depth, pi * 0.5f * depth, true);
            g.setColour (accent.withAlpha (0.35f));
            g.strokePath (lit, PathStrokeType (10.0f, PathStrokeType::curved, PathStrokeType::rounded));
            for (int i = -4; i <= 4; ++i)
            {
                auto p0 = at ((float) i / 4.0f, R - 12.0f), p1 = at ((float) i / 4.0f, R - (i % 2 == 0 ? 20.0f : 16.0f));
                g.setColour (dim().withAlpha (0.5f));
                g.drawLine (Line<float> (p0, p1), 1.0f);
            }

            // Speakers left and right, glowing with their share
            auto pan = trail[(size_t) ((head + trailSize - 1) % trailSize)];
            auto angle = (pan + 1.0f) * pi * 0.25f;
            float gains[2] = { std::cos (angle), std::sin (angle) };
            for (int s = 0; s < 2; ++s)
            {
                auto p = Point<float> (c.x + (s == 0 ? -1.0f : 1.0f) * (R * stretch + 58.0f), c.y - 18.0f);
                auto box = Rectangle<float> (30.0f, 40.0f).withCentre (p);
                auto glow = gains[s] * jlimit (0.3f, 1.0f, level * 2.0f + 0.3f);
                g.setColour (accent.withAlpha (0.35f * glow));
                g.fillEllipse (box.expanded (14.0f));
                g.setGradientFill (ColourGradient (Colour (0xff34373d), box.getX(), box.getY(), Colour (0xff17181b), box.getRight(), box.getBottom(), false));
                g.fillRoundedRectangle (box, 5.0f);
                g.setColour (Colours::black);
                g.fillEllipse (Rectangle<float> (18.0f, 18.0f).withCentre (box.getCentre().translated (0.0f, 6.0f)));
                g.setColour (accent.withAlpha (glow));
                g.drawEllipse (Rectangle<float> (18.0f, 18.0f).withCentre (box.getCentre().translated (0.0f, 6.0f)), 1.5f);
                g.setColour (Colours::black);
                g.fillEllipse (Rectangle<float> (7.0f, 7.0f).withCentre (box.getCentre().translated (0.0f, -11.0f)));
                g.setColour (text());
                g.setFont (mono (11.0f));
                g.drawText (String (roundToInt (gains[s] * gains[s] * 100.0f)) + "%", Rectangle<float> (box.getX() - 14.0f, box.getBottom() + 6.0f, box.getWidth() + 28.0f, 14.0f), Justification::centred);
                g.setColour (dim());
                g.setFont (font (10.0f, true));
                g.drawText (s == 0 ? "L" : "R", Rectangle<float> (box.getX() - 14.0f, box.getY() - 18.0f, box.getWidth() + 28.0f, 12.0f), Justification::centred);
            }

            // Head
            auto headBox = Rectangle<float> (54.0f, 62.0f).withCentre (c);
            g.setColour (Colour (0xff2c2f35));
            g.fillEllipse (headBox.withSizeKeepingCentre (12.0f, 22.0f).translated (-28.0f, 2.0f));
            g.fillEllipse (headBox.withSizeKeepingCentre (12.0f, 22.0f).translated (28.0f, 2.0f));
            g.setGradientFill (ColourGradient (Colour (0xff50545c), headBox.getX(), headBox.getY(), Colour (0xff1d1f23), headBox.getRight(), headBox.getBottom(), false));
            g.fillEllipse (headBox);
            Path nose;
            nose.addTriangle (c.x - 6.0f, headBox.getY() + 3.0f, c.x + 6.0f, headBox.getY() + 3.0f, c.x, headBox.getY() - 8.0f);
            g.fillPath (nose);

            // Trail and orb
            for (int i = 0; i < trailSize; ++i)
            {
                auto idx = (size_t) ((head + i) % trailSize);
                auto u = (float) i / (float) trailSize;
                g.setColour (accent.withAlpha (u * u * 0.6f));
                g.fillEllipse (Rectangle<float> (4.0f + 8.0f * u, 4.0f + 8.0f * u).withCentre (at (trail[idx], R)));
            }
            auto orb = at (pan, R);
            g.setColour (Colours::white.withAlpha (0.12f));
            g.drawLine (Line<float> (orb, c.translated (-26.0f, 2.0f)), 1.0f + 3.0f * gains[0]);
            g.drawLine (Line<float> (orb, c.translated (26.0f, 2.0f)), 1.0f + 3.0f * gains[1]);
            g.setGradientFill (ColourGradient (accent.withAlpha (0.6f), orb.x, orb.y, accent.withAlpha (0.0f), orb.x + 30.0f, orb.y, true));
            g.fillEllipse (Rectangle<float> (60.0f, 60.0f).withCentre (orb));
            g.setColour (accent.brighter (0.6f));
            g.fillEllipse (Rectangle<float> (18.0f, 18.0f).withCentre (orb));
            g.setColour (Colours::white);
            g.fillEllipse (Rectangle<float> (7.0f, 7.0f).withCentre (orb.translated (-2.0f, -2.0f)));

            // The wave below, with where it is now
            auto strip = Rectangle<float> (full.getX() + 18.0f, full.getBottom() - 54.0f, full.getWidth() - 36.0f, 40.0f);
            g.setColour (Colours::black.withAlpha (0.3f));
            g.fillRoundedRectangle (strip, 6.0f);
            Path wave;
            for (int i = 0; i <= 200; ++i)
            {
                auto u = (float) i / 200.0f;
                auto y = strip.getCentreY() - waveAt (std::fmod (u * 2.0f, 1.0f)) * depth * strip.getHeight() * 0.42f;
                auto x = strip.getX() + u * strip.getWidth();
                if (i == 0) wave.startNewSubPath (x, y); else wave.lineTo (x, y);
            }
            g.setColour (accent.withAlpha (0.8f));
            g.strokePath (wave, PathStrokeType (1.5f));
            for (int rep = 0; rep < 2; ++rep)
            {
                auto x = strip.getX() + (phase() + (float) rep) * 0.5f * strip.getWidth();
                g.setColour (Colours::white.withAlpha (0.5f));
                g.drawVerticalLine ((int) x, strip.getY(), strip.getBottom());
            }
            g.setColour (dim());
            g.setFont (font (9.5f, true));
            g.drawText ("RIGHT", strip.reduced (6.0f, 2.0f), Justification::topRight);
            g.drawText ("LEFT", strip.reduced (6.0f, 2.0f), Justification::bottomRight);

            auto headline = full.reduced (18.0f, 8.0f).removeFromTop (16.0f);
            g.setColour (text());
            g.setFont (mono (12.0f));
            g.drawText (proc.param ("rate")->getCurrentValueAsText() + "   " + proc.param ("wave")->getCurrentValueAsText().toUpperCase()
                        + "   DEPTH " + String (roundToInt (depth * 100.0f)) + "%", headline, Justification::topRight);
            drawHint (g, headline, "Drag sideways on the arc to set how far it swings. Double-click: back to 50%.");
        }

        void mouseDown (const MouseEvent& e) override   { begin ("depth"); mouseDrag (e); }
        void mouseDrag (const MouseEvent& e) override
        {
            auto geo = geometry();
            auto d = e.position - geo.first;
            auto ang = std::atan2 (d.x / stretchOf (geo.second), -d.y);
            set ("depth", std::abs (ang) / (MathConstants<float>::pi * 0.5f) * 100.0f);
            repaint();
        }
        void mouseUp (const MouseEvent&) override   { end ("depth"); }
        void mouseDoubleClick (const MouseEvent&) override   { begin ("depth"); set ("depth", 50.0f); end ("depth"); }

    private:
        static constexpr int trailSize = 36;
        std::function<float (float)> waveAt;
        std::function<float()> phase;
        std::array<float, trailSize> trail {};
        int head = 0;
        float level = 0;

        std::pair<Point<float>, float> geometry() const
        {
            auto a = getLocalBounds().toFloat().reduced (20.0f, 30.0f).withTrimmedBottom (54.0f);
            auto R = jmin (a.getWidth() * 0.5f - 70.0f, a.getHeight() - 30.0f);
            return { Point<float> (a.getCentreX(), a.getBottom() - 22.0f), R };
        }
        float stretchOf (float R) const   { return jlimit (1.0f, 2.2f, (getWidth() * 0.5f - 130.0f) / jmax (1.0f, R)); }
    };

    //==========================================================================
    // KRD - Exciter: above the frequency line the spectrum glows and sparks rise from it, as many
    // as the amount; on the right the harmonics it adds, odd and even. Drag the line sideways for
    // the frequency, up and down for the amount.
    class SparkView final : public Component, public Tickable, private ParamDrag
    {
    public:
        SparkView (KordProcessor& p, std::function<float (float)> responseDb) : ParamDrag (p), response (std::move (responseDb)) {}

        void tick() override
        {
            post.update (proc.postTap, proc.getSampleRateSafe(), 0.8f);
            auto level = proc.outLevel.takeViewPeak();
            auto a = plotArea();
            auto amount = get ("amount") * 0.01f;
            auto fx = freqToX (get ("freq"), a);
            auto count = (int) (amount * jlimit (0.0f, 1.0f, level * 3.0f) * 6.0f + (rng.nextFloat() < amount * level * 6.0f ? 1 : 0));
            for (int i = 0; i < count && sparks.size() < 220; ++i)
            {
                auto x = fx + rng.nextFloat() * (a.getRight() - fx);
                auto db = post.hasData() ? post.magnitudeAt (xToFreq (x, a)) : -60.0f;
                auto y = jmap (jlimit (-84.0f, 6.0f, db), 6.0f, -84.0f, a.getY(), a.getBottom());
                sparks.push_back ({ { x, y }, { (rng.nextFloat() - 0.5f) * 0.6f, -1.0f - rng.nextFloat() * 2.5f }, 1.0f });
            }
            for (auto& s : sparks) { s.p += s.v; s.v.y *= 0.98f; s.life -= 0.025f; }
            sparks.erase (std::remove_if (sparks.begin(), sparks.end(), [&] (const Spark& s) { return s.life <= 0 || s.p.y < a.getY(); }), sparks.end());
            repaint();
        }

        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            drawCard (g, full, 10.0f);
            auto accent = proc.accent();
            auto a = plotArea();
            g.saveState();
            g.reduceClipRegion (a.toNearestInt());
            drawFrequencyGrid (g, a, 6.0f, -84.0f, 12.0f);
            auto fx = freqToX (get ("freq"), a);
            auto amount = get ("amount") * 0.01f;
            g.setGradientFill (ColourGradient (accent.withAlpha (0.0f), fx, 0.0f, accent.withAlpha (0.08f + 0.18f * amount), a.getRight(), 0.0f, false));
            g.fillRect (a.withLeft (fx));
            if (post.hasData())
            {
                auto fill = post.path (a, 6.0f, -84.0f, true);
                g.saveState();
                g.reduceClipRegion (a.withRight (fx).toNearestInt());
                g.setColour (dim().withAlpha (0.22f));
                g.fillPath (fill);
                g.restoreState();
                g.saveState();
                g.reduceClipRegion (a.withLeft (fx).toNearestInt());
                g.setGradientFill (ColourGradient (Colour (0xfffff3c4).withAlpha (0.7f), 0.0f, a.getY(), accent.withAlpha (0.15f), 0.0f, a.getBottom(), false));
                g.fillPath (fill);
                g.setColour (Colour (0xfffff3c4));
                g.strokePath (post.path (a, 6.0f, -84.0f, false), PathStrokeType (1.3f));
                g.restoreState();
            }
            // Sparks
            for (auto& s : sparks)
            {
                g.setColour (accent.withAlpha (0.25f * s.life));
                g.fillEllipse (Rectangle<float> (8.0f, 8.0f).withCentre (s.p));
                g.setColour (Colour (0xfffff6d8).withAlpha (s.life));
                g.fillEllipse (Rectangle<float> (2.6f, 2.6f).withCentre (s.p));
            }
            // Response (what it adds), on a +-12 dB scale
            Path resp;
            for (int i = 0; i <= 200; ++i)
            {
                auto x = a.getX() + a.getWidth() * (float) i / 200.0f;
                auto y = jmap (jlimit (-12.0f, 12.0f, response (xToFreq (x, a))), 12.0f, -12.0f, a.getY(), a.getBottom());
                if (i == 0) resp.startNewSubPath (x, y); else resp.lineTo (x, y);
            }
            g.setColour (accent);
            g.strokePath (resp, PathStrokeType (2.0f));
            g.restoreState();

            // Frequency line with handle
            g.setColour (accent.withAlpha (0.9f));
            g.drawLine (fx, a.getY(), fx, a.getBottom(), dragging ? 2.0f : 1.2f);
            auto hp = Point<float> (fx, jmap (amount, 0.0f, 1.0f, a.getBottom() - 20.0f, a.getY() + 28.0f));
            g.setColour (accent.withAlpha (0.3f));
            g.fillEllipse (Rectangle<float> (28.0f, 28.0f).withCentre (hp));
            g.setColour (accent.brighter (0.4f));
            g.fillEllipse (Rectangle<float> (14.0f, 14.0f).withCentre (hp));
            g.setColour (Colours::black.withAlpha (0.7f));
            g.drawEllipse (Rectangle<float> (14.0f, 14.0f).withCentre (hp), 1.0f);
            auto f = get ("freq");
            g.setColour (text());
            g.setFont (mono (11.5f));
            g.drawText ((f >= 1000.0f ? String (f / 1000.0f, 2) + " kHz" : String (roundToInt (f)) + " Hz") + "  " + String (roundToInt (amount * 100.0f)) + "%",
                        Rectangle<float> (hp.x + 16.0f, hp.y - 8.0f, 140.0f, 16.0f), Justification::left);
            drawHint (g, Rectangle<float> (a.getX() + 12.0f, a.getY() + 6.0f, a.getWidth() - 24.0f, 14.0f),
                      "Drag the dot: sideways for where the air starts, up and down for how much.");

            // Harmonics panel
            auto side = full.withLeft (full.getRight() - 170.0f).reduced (12.0f, 14.0f);
            g.setColour (Colours::black.withAlpha (0.4f));
            g.fillRoundedRectangle (side, 8.0f);
            auto odd = get ("odd") * 0.01f;
            auto drive = get ("drive") / 24.0f;
            g.setColour (dim());
            g.setFont (font (10.0f, true));
            g.drawText ("HARMONICS ADDED", side.removeFromTop (24.0f), Justification::centred);
            auto labels = side.removeFromBottom (36.0f);
            auto bars = side.reduced (10.0f, 6.0f);
            auto bw = bars.getWidth() / 7.0f;
            for (int h = 2; h <= 8; ++h)
            {
                auto isOdd = h % 2 == 1;
                auto v = (isOdd ? odd : 1.0f - odd) * (0.6f + 0.4f * drive) / std::pow ((float) h - 1.0f, 0.45f) * (0.45f + 0.55f * amount) * 1.2f;
                auto col = Rectangle<float> (bars.getX() + bw * (float) (h - 2), bars.getY(), bw, bars.getHeight()).reduced (3.0f, 0.0f);
                g.setColour (Colours::black.withAlpha (0.3f));
                g.fillRoundedRectangle (col, 3.0f);
                auto barCol = isOdd ? Colour (0xffffa94d) : Colour (0xfffff3c4);
                g.setGradientFill (ColourGradient (barCol, 0.0f, col.getY(), barCol.withAlpha (0.3f), 0.0f, col.getBottom(), false));
                g.fillRoundedRectangle (col.withTop (col.getBottom() - col.getHeight() * jlimit (0.0f, 1.0f, v)), 3.0f);
                g.setColour (dim());
                g.setFont (font (9.0f, true));
                g.drawText (String (h), col.withY (col.getBottom() + 2.0f).withHeight (11.0f), Justification::centred);
            }
            labels.removeFromTop (12.0f);
            g.setFont (font (10.0f, true));
            g.setColour (Colour (0xfffff3c4));
            g.drawText ("EVEN " + String (roundToInt ((1.0f - odd) * 100.0f)) + "%", labels.removeFromLeft (labels.getWidth() * 0.5f), Justification::centred);
            g.setColour (Colour (0xffffa94d));
            g.drawText ("ODD " + String (roundToInt (odd * 100.0f)) + "%", labels, Justification::centred);
        }

        void mouseDown (const MouseEvent& e) override
        {
            dragging = true;
            startAmount = get ("amount");
            begin ("freq"); begin ("amount");
            mouseDrag (e);
        }
        void mouseDrag (const MouseEvent& e) override
        {
            auto a = plotArea();
            set ("freq", xToFreq (jlimit (a.getX(), a.getRight(), e.position.x), a));
            set ("amount", jmap (jlimit (a.getY() + 28.0f, a.getBottom() - 20.0f, e.position.y), a.getBottom() - 20.0f, a.getY() + 28.0f, 0.0f, 100.0f));
            repaint();
        }
        void mouseUp (const MouseEvent&) override   { dragging = false; end ("freq"); end ("amount"); }
        void mouseDoubleClick (const MouseEvent&) override
        {
            begin ("freq"); set ("freq", 5000.0f); end ("freq");
            begin ("amount"); set ("amount", 25.0f); end ("amount");
        }

    private:
        struct Spark { Point<float> p, v; float life; };
        std::function<float (float)> response;
        Spectrum post;
        std::vector<Spark> sparks;
        Random rng;
        bool dragging = false;
        float startAmount = 0;
        Rectangle<float> plotArea() const   { return getLocalBounds().toFloat().withTrimmedRight (170.0f).reduced (1.0f); }
    };
}
