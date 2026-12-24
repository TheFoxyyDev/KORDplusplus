#pragma once

#include "SessionController.h"
#include "Theme.h"

namespace mixchive
{
    // Toolbar meter: is the lead vocal buried, sitting well, or too loud against the beat?
    // It compares the lead vocal with everything else in the voice's range (300 Hz - 4.5 kHz),
    // averaged over the last few seconds of singing. A guide for your ears, not a rule.
    class VocalMeter : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
    {
    public:
        struct Style { const char* name; const char* detail; float low, high; };
        static const std::array<Style, 3>& styles()
        {
            static const std::array<Style, 3> s { {
                { "Vocal forward", "rap, trap, drill: the vocal on top",       -1.0f, 7.0f },
                { "Balanced",      "pop, R&B: the vocal with the beat",        -3.0f, 4.0f },
                { "Blended",       "rock, dense or ambient mixes",              -6.0f, 1.0f } } };
            return s;
        }
        static inline int styleIndex = 0;   // kept while KORD runs

        explicit VocalMeter (SessionController& s) : session (s)
        {
            setOpaque (true);
            setTooltip ("Lead vocal against the beat, in the voice's range. Right-click to pick the style of mix.");
            startTimerHz (15);
        }

        void paint (juce::Graphics& g) override
        {
            using namespace juce;
            g.fillAll (theme::bg.darker (0.3f));
            auto r = getLocalBounds().reduced (4, 2);
            auto& st = styles()[(size_t) styleIndex];

            String word = "NO LEAD VOCAL";
            Colour col = theme::dim;
            if (hasLead && ! haveReading)  { word = "WAITING FOR THE VOCAL"; }
            else if (haveReading)
            {
                if (shown < st.low)        { word = "BURIED";       col = theme::warn; }
                else if (shown > st.high)  { word = "TOO LOUD";     col = theme::bad; }
                else                       { word = "SITTING WELL"; col = theme::good; }
                if (! singing) col = col.withAlpha (0.55f);
            }

            auto top = r.removeFromTop (r.getHeight() / 2);
            g.setFont (theme::ui (10.5f, true));
            g.setColour (col);
            g.drawText (word, top, Justification::centredLeft);
            if (haveReading)
            {
                g.setFont (theme::mono (10.5f));
                g.setColour (theme::text.withAlpha (singing ? 0.9f : 0.5f));
                g.drawText ((shown >= 0 ? "+" : "") + String (shown, 1) + " dB", top, Justification::centredRight);
            }

            // the scale: -12 .. +12 dB, with the good zone for this style
            auto bar = r.reduced (0, 3).toFloat();
            auto x = [&] (float db) { return bar.getX() + bar.getWidth() * jlimit (0.0f, 1.0f, (db + 12.0f) / 24.0f); };
            g.setColour (theme::warn.withAlpha (0.22f));
            g.fillRoundedRectangle (bar.withRight (x (st.low)), 2.0f);
            g.setColour (theme::bad.withAlpha (0.22f));
            g.fillRoundedRectangle (bar.withLeft (x (st.high)), 2.0f);
            g.setColour (theme::good.withAlpha (0.30f));
            g.fillRect (bar.withLeft (x (st.low)).withRight (x (st.high)));
            if (haveReading)
            {
                auto mx = x (shown);
                g.setColour (col.withAlpha (1.0f));
                g.fillRoundedRectangle (mx - 2.0f, bar.getY() - 2.0f, 4.0f, bar.getHeight() + 4.0f, 1.5f);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                juce::PopupMenu m;
                m.addSectionHeader ("Style of mix (sets the green zone)");
                for (int i = 0; i < (int) styles().size(); ++i)
                    m.addItem (i + 1, juce::String (styles()[(size_t) i].name) + "  -  " + styles()[(size_t) i].detail, true, i == styleIndex);
                m.addSeparator();
                m.addItem (10, "How it works", true, false);
                m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [this] (int r)
                {
                    if (r >= 1 && r <= (int) styles().size()) { styleIndex = r - 1; repaint(); }
                    if (r == 10 && session.onMessage)
                        session.onMessage ("The VOCAL meter compares your lead vocal (the LEAD VOCALS bus, or the bus your Main Vocal / Lead tracks go into, after its fader) "
                                           "with everything else, between 300 Hz and 4.5 kHz, where a voice is heard against a beat. "
                                           "It averages the last few seconds of singing. Green is where vocals usually sit in that style of mix.");
                });
                return;
            }
            forward (e, [] (Component& p, const juce::MouseEvent& ev) { p.mouseDown (ev); });
        }
        void mouseDrag (const juce::MouseEvent& e) override  { forward (e, [] (Component& p, const juce::MouseEvent& ev) { p.mouseDrag (ev); }); }
        void mouseUp (const juce::MouseEvent& e) override    { if (! e.mods.isPopupMenu()) forward (e, [] (Component& p, const juce::MouseEvent& ev) { p.mouseUp (ev); }); }

        // For tests: feed a reading as if it came from the session.
        void push (const SessionController::VocalReading& r, double now)
        {
            hasLead = r.hasLead;
            if (r.valid && r.vocalPresent)
            {
                recent.push_back ({ now, r.ratioDb });
                lastSinging = now;
            }
            while (! recent.empty() && recent.front().first < now - 3.0) recent.pop_front();
            singing = now - lastSinging < 1.0;
            if (! recent.empty())
            {
                double sum = 0;
                for (auto& v : recent) sum += v.second;
                shown = (float) (sum / (double) recent.size());
                haveReading = true;
            }
            if (! r.hasLead) haveReading = false;
        }

        float shownDb() const        { return shown; }
        bool hasReading() const      { return haveReading; }

    private:
        template <typename Fn> void forward (const juce::MouseEvent& e, Fn fn)
        {
            if (auto* p = getParentComponent())
                fn (*p, e.getEventRelativeTo (p));
        }

        void timerCallback() override
        {
            auto now = juce::Time::getMillisecondCounterHiRes() / 1000.0;
            if (now - lastEnsure > 2.0)
            {
                lastEnsure = now;
                session.ensureVocalSense();
            }
            auto before = std::make_tuple (haveReading, singing, juce::roundToInt (shown * 10.0f), hasLead);
            push (session.readVocalSense(), now);
            if (before != std::make_tuple (haveReading, singing, juce::roundToInt (shown * 10.0f), hasLead))
                repaint();
        }

        SessionController& session;
        std::deque<std::pair<double, float>> recent;
        double lastSinging = -100, lastEnsure = -100;
        float shown = 0;
        bool haveReading = false, singing = false, hasLead = false;
    };
}
