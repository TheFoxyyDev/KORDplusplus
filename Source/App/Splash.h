#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "Theme.h"

namespace mixchive
{
    // The boot screen: a black card (about the size of Adobe's) with the KORD logo, a sweeping
    // loading bar and what's loading right now. It stays up at least `minimumMs`, longer if loading
    // takes longer, then fades out and calls onFinished. Pure JUCE, so it's the same on macOS and Windows.
    class SplashScreenWindow : public juce::Component, private juce::Timer
    {
    public:
        static constexpr int cardW = 620, cardH = 380, shadow = 28;

        SplashScreenWindow (const juce::Image& logoImage, const juce::String& versionText, int minimumMs = 3000, bool onDesktop = true)
            : logo (logoImage), version (versionText), minimum (minimumMs)
        {
            setOpaque (false);
            setSize (cardW + shadow * 2, cardH + shadow * 2);
            started = juce::Time::getMillisecondCounterHiRes();
            if (! onDesktop)
                return;   // previews: drawn to an image, never shown
            addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresKeyPresses);
            centreWithSize (getWidth(), getHeight());
            setAlwaysOnTop (true);
            setVisible (true);
            toFront (false);
            startTimerHz (60);
        }

        // What's loading now ("Opening your audio interface..."), with progress 0..1.
        void setStatus (const juce::String& text, float progress)
        {
            status = text;
            target = juce::jlimit (0.0f, 1.0f, progress);
            repaint();
        }

        // Loading is done: close once the minimum time has passed (or right away if it has).
        void finish (std::function<void()> whenClosed)
        {
            onFinished = std::move (whenClosed);
            loaded = true;
            target = 1.0f;
            status = "Ready";
        }

        double elapsedMs() const { return frozenMs >= 0 ? frozenMs : juce::Time::getMillisecondCounterHiRes() - started; }

        // Previews: draw it as it looks this far into loading.
        void freezeAt (double ms, float progress)   { frozenMs = ms; shown = progress; }

        void paint (juce::Graphics& g) override
        {
            using namespace juce;
            auto card = getLocalBounds().reduced (shadow).toFloat();
            auto alpha = fadeAlpha;
            g.setOpacity (alpha);

            // Soft shadow around the card
            for (int i = shadow; i > 0; i -= 2)
            {
                g.setColour (Colours::black.withAlpha (0.035f * alpha * (1.0f - (float) i / (float) shadow) * 3.0f));
                g.fillRoundedRectangle (card.expanded ((float) i * 0.5f).translated (0, (float) i * 0.25f), 14.0f + (float) i * 0.5f);
            }

            // The card: black with a faint lift at the top and a hairline edge
            Path shape;
            shape.addRoundedRectangle (card, 12.0f);
            g.setGradientFill (ColourGradient (Colour (0xff141416).withMultipliedAlpha (alpha), card.getCentreX(), card.getY(),
                                               Colour (0xff000000).withMultipliedAlpha (alpha), card.getCentreX(), card.getY() + card.getHeight() * 0.6f, false));
            g.fillPath (shape);
            g.setColour (Colours::white.withAlpha (0.08f * alpha));
            g.strokePath (shape, PathStrokeType (1.0f));

            // A slow light sweeping across the logo
            auto t = (float) std::fmod (elapsedMs() / 2600.0, 1.0);
            auto logoArea = card.withSizeKeepingCentre (card.getWidth() * 0.62f, card.getHeight() * 0.30f).translated (0, -18.0f);
            if (logo.isValid())
            {
                auto placed = RectanglePlacement (RectanglePlacement::centred).appliedTo (logo.getBounds().toFloat(), logoArea);
                // Gentle rise-in during the first half second
                auto intro = jlimit (0.0f, 1.0f, (float) (elapsedMs() / 500.0));
                g.setOpacity (alpha * intro);
                g.drawImage (logo, placed.translated (0, (1.0f - intro) * 8.0f));
                g.setOpacity (alpha);

                // The sheen only lights the letters: the logo's own shape filled with a moving gradient.
                auto x = placed.getX() - placed.getWidth() * 0.4f + t * placed.getWidth() * 1.8f;
                auto clear = Colours::white.withAlpha (0.0f);
                ColourGradient sheen (clear, x - 70.0f, placed.getY(), clear, x + 70.0f, placed.getBottom(), false);
                sheen.addColour (0.5, Colours::white.withAlpha (0.35f * alpha * intro));
                g.setGradientFill (sheen);
                g.drawImage (logo, placed.translated (0, (1.0f - intro) * 8.0f), RectanglePlacement::stretchToFit, true);
            }

            // Loading bar: fills with progress, with a bright pulse travelling along it
            auto bar = Rectangle<float> (card.getX() + 56.0f, card.getBottom() - 74.0f, card.getWidth() - 112.0f, 3.0f);
            g.setColour (Colours::white.withAlpha (0.08f * alpha));
            g.fillRoundedRectangle (bar, 1.5f);
            auto filled = bar.withWidth (bar.getWidth() * shown);
            g.setColour (Colours::white.withAlpha (0.55f * alpha));
            g.fillRoundedRectangle (filled, 1.5f);
            auto pulseX = bar.getX() + (float) std::fmod (elapsedMs() / 1100.0, 1.0) * bar.getWidth();
            ColourGradient pulse (Colours::transparentWhite, pulseX - 70.0f, 0, Colours::transparentWhite, pulseX + 70.0f, 0, false);
            pulse.addColour (0.5, Colours::white.withAlpha (0.9f * alpha));
            g.setGradientFill (pulse);
            g.fillRoundedRectangle (bar.expanded (0, 0.5f), 1.5f);

            // Status and version
            g.setColour (Colour (0xff8d8d96).withMultipliedAlpha (alpha));
            g.setFont (theme::ui (12.0f));
            g.drawText (status, bar.getX(), bar.getBottom() + 12.0f, bar.getWidth() * 0.7f, 16.0f, Justification::centredLeft, true);
            g.drawText (version, bar.getRight() - 160.0f, bar.getBottom() + 12.0f, 160.0f, 16.0f, Justification::centredRight, false);

            g.setColour (Colour (0xff55555d).withMultipliedAlpha (alpha));
            g.setFont (theme::ui (10.5f));
            g.drawText ("Record. Comp. Mix.  Made for vocals.", card.withTrimmedTop (card.getHeight() - 36.0f).reduced (56.0f, 0), Justification::centredLeft, false);
        }

    private:
        void timerCallback() override
        {
            // The bar eases toward the real progress, and never sits still at the very end before closing.
            auto minProgress = (float) juce::jlimit (0.0, 1.0, elapsedMs() / (double) minimum);
            auto goal = loaded ? juce::jmin (1.0f, juce::jmax (target, minProgress)) : juce::jmin (target, juce::jmax (0.08f, minProgress * 0.95f));
            shown += (goal - shown) * 0.12f;

            if (loaded && elapsedMs() >= minimum && shown > 0.985f)
            {
                fadeAlpha -= 0.08f;
                if (fadeAlpha <= 0.0f)
                {
                    stopTimer();
                    setVisible (false);
                    if (auto cb = std::move (onFinished)) cb();
                    return;
                }
            }
            repaint();
        }

        juce::Image logo;
        juce::String version, status { "Starting KORD..." };
        int minimum;
        double started = 0, frozenMs = -1;
        float target = 0.0f, shown = 0.0f, fadeAlpha = 1.0f;
        bool loaded = false;
        std::function<void()> onFinished;
    };
}
