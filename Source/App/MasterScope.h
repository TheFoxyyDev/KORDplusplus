#pragma once

#include "SessionController.h"
#include "Theme.h"

namespace mixchive
{
    // Two mini meters for the toolbar: the master's left and right channel as a scrolling waveform
    // (newest on the right), shaded with the theme's colours. Repaints only while there's sound.
    class MasterScope : public juce::Component, private juce::Timer
    {
    public:
        explicit MasterScope (SessionController& s) : session (s)
        {
            setOpaque (true);
            setInterceptsMouseClicks (false, false);   // the toolbar section underneath stays draggable
            for (auto& h : history) h.fill (0.0f);
            startTimerHz (40);
        }

        ~MasterScope() override { detach(); }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (theme::bg.darker (0.3f));
            auto r = getLocalBounds().toFloat();
            auto lane = r.getHeight() / 2.0f;
            for (int ch = 0; ch < 2; ++ch)
            {
                auto area = juce::Rectangle<float> (r.getX(), r.getY() + ch * lane, r.getWidth(), lane).reduced (0.0f, 1.0f);
                auto mid = area.getCentreY();

                g.setColour (theme::line.withAlpha (0.5f));
                g.drawHorizontalLine ((int) mid, area.getX(), area.getRight());

                juce::Path p;
                auto n = (int) history[(size_t) ch].size();
                auto dx = area.getWidth() / (float) (n - 1);
                p.startNewSubPath (area.getX(), mid);
                for (int i = 0; i < n; ++i)
                {
                    auto v = history[(size_t) ch][(size_t) ((head + i) % n)];
                    p.lineTo (area.getX() + i * dx, mid - v * area.getHeight() * 0.5f);
                }
                for (int i = n; --i >= 0;)
                {
                    auto v = history[(size_t) ch][(size_t) ((head + i) % n)];
                    p.lineTo (area.getX() + i * dx, mid + v * area.getHeight() * 0.5f);
                }
                p.closeSubPath();

                // Theme gradient: older audio fades into the background, the newest is the accent;
                // loud peaks (top/bottom) lean toward the warning colour.
                juce::ColourGradient grad (theme::accent.withAlpha (0.12f), area.getX(), mid,
                                           theme::accent, area.getRight(), mid, false);
                grad.addColour (0.7, theme::accent.interpolatedWith (theme::good, 0.35f).withAlpha (0.8f));
                g.setGradientFill (grad);
                g.fillPath (p);

                juce::ColourGradient hot (theme::warn.withAlpha (0.0f), 0.0f, mid,
                                          theme::warn.withAlpha (0.55f), 0.0f, area.getY(), false);
                hot.addColour (0.6, theme::warn.withAlpha (0.0f));
                g.setGradientFill (hot);
                g.fillPath (p);

                g.setColour (theme::dim.withAlpha (0.8f));
                g.setFont (theme::ui (8.0f, true));
                g.drawText (ch == 0 ? "L" : "R", area.withWidth (10.0f).translated (2.0f, 0.0f), juce::Justification::centredLeft);
            }
            g.setColour (theme::line);
            g.drawRect (getLocalBounds(), 1);
        }

    private:
        static constexpr int points = 96;
        SessionController& session;
        juce::ReferenceCountedObjectPtr<te::LevelMeterPlugin> meter;
        te::LevelMeasurer::Client client;
        std::array<std::array<float, points>, 2> history;
        int head = 0;
        bool quiet = true;

        void detach()
        {
            if (meter != nullptr) meter->measurer.removeClient (client);
            meter = nullptr;
        }

        void timerCallback() override
        {
            // Follow the session (a new session has a new master meter)
            auto now = session.meterFor (nullptr);
            if (now != meter)
            {
                detach();
                meter = now;
                if (meter != nullptr) meter->measurer.addClient (client);
            }
            if (meter == nullptr) return;

            bool any = false;
            for (int ch = 0; ch < 2; ++ch)
            {
                auto db = client.getAndClearAudioLevel (ch).dB;
                // dB -> 0..1 on a -48..0 dB scale, so quiet parts still show some shape
                auto v = juce::jlimit (0.0f, 1.0f, (db + 48.0f) / 48.0f);
                history[(size_t) ch][(size_t) head] = v;
                any |= v > 0.0f;
            }
            head = (head + 1) % points;
            if (any || ! quiet) repaint();
            quiet = ! any;
        }
    };
}
