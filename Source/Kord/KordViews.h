#pragma once

#include "KordUI.h"

// Displays several KORD plugins share. Each has tick() for the editor's 30 Hz timer.
namespace kord::ui
{
    using namespace juce;

    struct Tickable
    {
        virtual ~Tickable() = default;
        virtual void tick() = 0;
    };

    //==========================================================================
    // A shaper's curve (input -> output, -1..1) with the live input level as a glowing band,
    // next to an oscilloscope of the output.
    class ShaperView final : public Component, public Tickable
    {
    public:
        ShaperView (KordProcessor& p, std::function<float (float)> f) : proc (p), shape (std::move (f)) {}
        void tick() override   { level = jmax (proc.inLevel.peakL.load(), proc.inLevel.peakR.load()) * 0.5f + level * 0.5f; repaint(); }

        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            drawCard (g, full, 10.0f);
            auto area = full.reduced (14.0f);
            auto curveBox = area.removeFromLeft (jmin (area.getHeight(), area.getWidth() * 0.36f));
            area.removeFromLeft (14.0f);
            auto accent = proc.accent();

            // Curve
            g.setColour (Colours::black.withAlpha (0.35f));
            g.fillRoundedRectangle (curveBox, 8.0f);
            auto box = curveBox.reduced (10.0f);
            g.setColour (line());
            g.drawHorizontalLine ((int) box.getCentreY(), box.getX(), box.getRight());
            g.drawVerticalLine ((int) box.getCentreX(), box.getY(), box.getBottom());
            g.setColour (dim().withAlpha (0.4f));
            g.drawLine (box.getX(), box.getBottom(), box.getRight(), box.getY(), 1.0f);
            auto lvl = jlimit (0.0f, 1.0f, level);
            g.setColour (accent.withAlpha (0.12f));
            g.fillRect (box.withSizeKeepingCentre (box.getWidth() * lvl, box.getHeight()));
            Path p;
            for (int i = 0; i <= 200; ++i)
            {
                auto x = -1.0f + 2.0f * (float) i / 200.0f;
                auto y = jlimit (-1.1f, 1.1f, shape (x));
                auto px = box.getCentreX() + x * box.getWidth() * 0.5f;
                auto py = box.getCentreY() - y * box.getHeight() * 0.5f;
                if (i == 0) p.startNewSubPath (px, py); else p.lineTo (px, py);
            }
            g.setColour (accent.withAlpha (0.25f));
            g.strokePath (p, PathStrokeType (6.0f));
            g.setColour (accent);
            g.strokePath (p, PathStrokeType (2.0f));
            g.setColour (dim());
            g.setFont (font (10.0f, true));
            g.drawText ("CURVE", curveBox.removeFromBottom (16.0f), Justification::centred);

            // Scope of the output (last 20 ms)
            const int n = jmin (AnalyzerTap::size, (int) (proc.getSampleRateSafe() * 0.02));
            std::vector<float> buf ((size_t) n);
            proc.postTap.read (buf.data(), n);
            g.setColour (line());
            g.drawHorizontalLine ((int) area.getCentreY(), area.getX(), area.getRight());
            Path w;
            for (int i = 0; i < n; ++i)
            {
                auto x = area.getX() + area.getWidth() * (float) i / (float) (n - 1);
                auto y = area.getCentreY() - jlimit (-1.0f, 1.0f, buf[(size_t) i]) * area.getHeight() * 0.48f;
                if (i == 0) w.startNewSubPath (x, y); else w.lineTo (x, y);
            }
            g.setColour (text().withAlpha (0.9f));
            g.strokePath (w, PathStrokeType (1.4f));
            g.setColour (dim());
            g.drawText ("OUTPUT", area.removeFromTop (14.0f), Justification::topLeft);
        }
    private:
        KordProcessor& proc;
        std::function<float (float)> shape;
        float level = 0;
    };

    //==========================================================================
    // The output spectrum with a response curve on top (dB at a frequency).
    class ResponseView final : public Component, public Tickable
    {
    public:
        ResponseView (KordProcessor& p, std::function<float (float)> r, float range = 24.0f) : proc (p), response (std::move (r)), rangeDb (range) {}
        std::function<float()> markerHz;   // optional vertical line (cutoff, crossover...)
        void tick() override   { post.update (proc.postTap, proc.getSampleRateSafe(), 0.8f); repaint(); }

        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            drawCard (g, full, 10.0f);
            auto a = full.reduced (1.0f);
            g.saveState();
            g.reduceClipRegion (a.toNearestInt());
            drawFrequencyGrid (g, a, rangeDb, -rangeDb, rangeDb / 2.0f);
            auto accent = proc.accent();
            if (post.hasData())
            {
                g.setColour (dim().withAlpha (0.16f));
                g.fillPath (post.path (a, 6.0f, -90.0f, true));
            }
            if (response)
            {
                Path p, fill;
                auto toY = [&] (float db) { return jmap (jlimit (-rangeDb * 1.5f, rangeDb * 1.5f, db), rangeDb, -rangeDb, a.getY(), a.getBottom()); };
                for (int i = 0; i <= 300; ++i)
                {
                    auto hz = 20.0f * std::pow (1000.0f, (float) i / 300.0f);
                    auto x = freqToX (hz, a);
                    auto y = toY (response (hz));
                    if (i == 0) { p.startNewSubPath (x, y); fill.startNewSubPath (x, a.getBottom()); }
                    else p.lineTo (x, y);
                    fill.lineTo (x, y);
                }
                fill.lineTo (a.getRight(), a.getBottom());
                fill.closeSubPath();
                g.setGradientFill (ColourGradient (accent.withAlpha (0.28f), 0.0f, a.getY(), accent.withAlpha (0.04f), 0.0f, a.getBottom(), false));
                g.fillPath (fill);
                g.setColour (accent.withAlpha (0.3f));
                g.strokePath (p, PathStrokeType (6.0f));
                g.setColour (accent);
                g.strokePath (p, PathStrokeType (2.2f));
            }
            if (markerHz)
            {
                auto x = freqToX (markerHz(), a);
                g.setColour (text().withAlpha (0.6f));
                float dashes[] = { 4.0f, 4.0f };
                g.drawDashedLine ({ x, a.getY(), x, a.getBottom() }, dashes, 2, 1.0f);
            }
            g.restoreState();
        }
    private:
        KordProcessor& proc;
        std::function<float (float)> response;
        float rangeDb;
        Spectrum post;
    };

    //==========================================================================
    // A moving LFO picture: the wave over two cycles with a dot at the current phase.
    class LfoView final : public Component, public Tickable
    {
    public:
        LfoView (KordProcessor& p, std::function<float (float)> wave, std::function<float()> phase, String caption)
            : proc (p), waveAt (std::move (wave)), phaseNow (std::move (phase)), title (std::move (caption)) {}
        void tick() override   { repaint(); }
        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            drawCard (g, full, 10.0f);
            auto a = full.reduced (18.0f, 22.0f);
            auto accent = proc.accent();
            g.setColour (line());
            g.drawHorizontalLine ((int) a.getCentreY(), a.getX(), a.getRight());
            g.setColour (dim());
            g.setFont (font (10.5f, true));
            g.drawText (title, full.reduced (16.0f, 8.0f).removeFromTop (14.0f), Justification::topLeft);
            Path p;
            for (int i = 0; i <= 400; ++i)
            {
                auto ph = 2.0f * (float) i / 400.0f;
                auto y = a.getCentreY() - jlimit (-1.0f, 1.0f, waveAt (std::fmod (ph, 1.0f))) * a.getHeight() * 0.45f;
                auto x = a.getX() + a.getWidth() * (float) i / 400.0f;
                if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
            }
            g.setColour (accent.withAlpha (0.25f));
            g.strokePath (p, PathStrokeType (6.0f));
            g.setColour (accent);
            g.strokePath (p, PathStrokeType (2.0f));
            auto ph = phaseNow();
            auto dot = Point<float> (a.getX() + a.getWidth() * ph * 0.5f, a.getCentreY() - waveAt (ph) * a.getHeight() * 0.45f);
            g.setColour (accent.withAlpha (0.3f));
            g.fillEllipse (Rectangle<float> (22.0f, 22.0f).withCentre (dot));
            g.setColour (Colours::white);
            g.fillEllipse (Rectangle<float> (9.0f, 9.0f).withCentre (dot));
        }
    private:
        KordProcessor& proc;
        std::function<float (float)> waveAt;
        std::function<float()> phaseNow;
        String title;
    };

    //==========================================================================
    // Stereo: a goniometer (mid up, side across) and a correlation bar underneath.
    class StereoView final : public Component, public Tickable
    {
    public:
        explicit StereoView (KordProcessor& p, bool usePre = false) : proc (p), pre (usePre) {}
        std::atomic<float>* correlation = nullptr;   // -1..1, from the processor
        void tick() override   { repaint(); }
        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            drawCard (g, full, 10.0f);
            auto area = full.reduced (16.0f);
            auto bar = area.removeFromBottom (34.0f);
            area.removeFromBottom (8.0f);
            auto sq = area.withSizeKeepingCentre (jmin (area.getWidth(), area.getHeight() * 1.6f), area.getHeight());
            auto accent = proc.accent();

            g.setColour (line());
            auto c = sq.getCentre();
            auto r = sq.getHeight() * 0.48f;
            g.drawLine (c.x - r, c.y, c.x + r, c.y, 1.0f);
            g.drawLine (c.x, c.y - r, c.x, c.y + r, 1.0f);
            g.drawLine (c.x - r * 0.7f, c.y - r * 0.7f, c.x + r * 0.7f, c.y + r * 0.7f, 0.6f);
            g.drawLine (c.x + r * 0.7f, c.y - r * 0.7f, c.x - r * 0.7f, c.y + r * 0.7f, 0.6f);
            g.setColour (dim());
            g.setFont (font (10.0f, true));
            g.drawText ("L", Rectangle<float> (c.x - r * 0.78f - 8.0f, c.y - r * 0.78f - 8.0f, 16.0f, 16.0f), Justification::centred);
            g.drawText ("R", Rectangle<float> (c.x + r * 0.78f - 8.0f, c.y - r * 0.78f - 8.0f, 16.0f, 16.0f), Justification::centred);
            g.drawText ("MONO", Rectangle<float> (c.x - 30.0f, sq.getY() - 2.0f, 60.0f, 12.0f), Justification::centred);

            const int n = 2048;
            std::vector<float> l ((size_t) n), rr ((size_t) n);
            auto& tl = pre ? proc.preTapL : proc.postTapL;
            auto& tr = pre ? proc.preTapR : proc.postTapR;
            tl.read (l.data(), n);
            tr.read (rr.data(), n);
            float peak = 0.0001f;
            for (int i = 0; i < n; ++i) peak = jmax (peak, std::abs (l[(size_t) i]), std::abs (rr[(size_t) i]));
            auto scale = r / jmax (0.25f, peak) * 0.7f;
            for (int i = 0; i < n; ++i)
            {
                auto m = (l[(size_t) i] + rr[(size_t) i]) * 0.7071f, s = (rr[(size_t) i] - l[(size_t) i]) * 0.7071f;
                auto x = c.x + s * scale, y = c.y - m * scale;
                g.setColour (accent.withAlpha (0.35f));
                g.fillRect (x, y, 1.6f, 1.6f);
            }

            // Correlation
            auto corr = correlation != nullptr ? correlation->load() : 0.0f;
            g.setColour (Colours::black.withAlpha (0.4f));
            g.fillRoundedRectangle (bar.withTrimmedTop (14.0f), 4.0f);
            auto track = bar.withTrimmedTop (14.0f).reduced (4.0f);
            auto mid = track.getCentreX();
            auto x = mid + corr * track.getWidth() * 0.5f;
            g.setColour (corr < 0 ? Colour (0xffff5a5a) : accent);
            g.fillRoundedRectangle (Rectangle<float> (jmin (mid, x), track.getY(), std::abs (x - mid) + 2.0f, track.getHeight()), 3.0f);
            g.setColour (text());
            g.setFont (font (10.0f, true));
            g.drawText ("-1", bar.removeFromTop (14.0f).removeFromLeft (30.0f), Justification::left);
            g.drawText ("CORRELATION " + String (corr, 2), Rectangle<float> (track.getX(), bar.getY() - 14.0f, track.getWidth(), 14.0f), Justification::centred);
            g.drawText ("+1", Rectangle<float> (track.getRight() - 30.0f, bar.getY() - 14.0f, 30.0f, 14.0f), Justification::right);
        }
    private:
        KordProcessor& proc;
        bool pre;
    };
}
