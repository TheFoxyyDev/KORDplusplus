#pragma once

#include "SessionController.h"
#include "MasterGuard.h"
#include "Theme.h"

namespace mixchive
{
    // Ear-break reminder. Counts the minutes the song actually plays (with sound on the master) and,
    // after the interval you choose (45, 60 or 90 minutes), suggests a 5-minute break and says how loud
    // you've been listening. Five minutes without playback count as a break by themselves.
    // KORD only knows the level it sends out, not your speaker or headphone volume, so the level is
    // shown in LUFS on the master, as a hint.
    class EarBreak : public juce::Component, private juce::Timer
    {
    public:
        EarBreak (SessionController& s, juce::PropertiesFile& p) : session (s), settings (p)
        {
            setAlwaysOnTop (true);
            for (auto* b : { &primary, &secondary, &more })
            {
                addAndMakeVisible (*b);
                b->setColour (juce::TextButton::buttonColourId, theme::raised);
            }
            primary.setColour (juce::TextButton::buttonColourId, theme::accent.withAlpha (0.85f));
            primary.setColour (juce::TextButton::textColourOffId, theme::bg);
            primary.onClick = [this] { if (onBreak) finishBreak(); else startBreak(); };
            secondary.onClick = [this] { if (onBreak) finishBreak(); else snooze(); };
            more.onClick = [this] { showOptions (&more); };
            setVisible (false);
            startTimer (1000);
        }

        //== Settings and figures (also used by the Session menu and tests) ======
        int intervalMinutes() const               { return settings.getIntValue ("earBreakMinutes", 60); }   // 0 = off
        void setIntervalMinutes (int m)           { settings.setValue ("earBreakMinutes", m); nextAt = (double) m * 60.0; }
        double listenedSeconds() const            { return listened; }
        float averageLufs() const                 { return count > 0 ? (float) (10.0 * std::log10 (energy / count)) : -70.0f; }
        float loudestLufs() const                 { return loudest; }

        // One second of the app's life: playing (with this master level) or not. Public for tests.
        void tick (bool playing, float shortTermLufs)
        {
            if (onBreak)
            {
                if (--breakLeft <= 0) finishBreak();
                else updateText();
                return;
            }
            if (playing && shortTermLufs > -45.0f)
            {
                listened += 1.0;
                quietFor = 0;
                energy += std::pow (10.0, shortTermLufs / 10.0);
                ++count;
                loudest = juce::jmax (loudest, shortTermLufs);
                auto every = intervalMinutes();
                if (every > 0 && nextAt <= 0) nextAt = every * 60.0;
                if (every > 0 && listened >= nextAt && ! isVisible())
                    showReminder();
            }
            else if (++quietFor >= 5 * 60)
            {
                reset();   // five quiet minutes are a break too
            }
        }

        void reset()
        {
            listened = 0; energy = 0; count = 0; loudest = -70.0f; quietFor = 0;
            nextAt = intervalMinutes() * 60.0;
            if (isVisible() && ! onBreak) setVisible (false);
        }

        bool reminderShowing() const   { return isVisible(); }

        void showOptions (juce::Component* target)
        {
            juce::PopupMenu m;
            m.addSectionHeader ("Ear-break reminder");
            for (auto mins : { 45, 60, 90 })
                m.addItem (mins, "Every " + juce::String (mins) + " minutes of playback", true, intervalMinutes() == mins);
            m.addItem (1, "Off", true, intervalMinutes() == 0);
            m.addSeparator();
            m.addItem (2, "Listened so far: " + juce::String (juce::roundToInt (listened / 60.0)) + " min" +
                          (count > 0 ? ", average " + juce::String (averageLufs(), 0) + " LUFS" : juce::String()), false);
            m.addItem (3, "Start the count again", listened > 0);
            auto opts = juce::PopupMenu::Options();
            if (target != nullptr) opts = opts.withTargetComponent (target);
            m.showMenuAsync (opts, [this] (int r)
            {
                if (r == 1) setIntervalMinutes (0);
                if (r == 45 || r == 60 || r == 90) setIntervalMinutes (r);
                if (r == 3) reset();
                if (r == 1 && isVisible() && ! onBreak) setVisible (false);
            });
        }

        void paint (juce::Graphics& g) override
        {
            using namespace juce;
            auto r = getLocalBounds().toFloat().reduced (2.0f);
            DropShadow (Colours::black.withAlpha (0.6f), 18, { 0, 6 }).drawForRectangle (g, r.toNearestInt());
            g.setColour (theme::raised);
            g.fillRoundedRectangle (r, 12.0f);
            g.setColour (theme::accent.withAlpha (0.5f));
            g.drawRoundedRectangle (r.reduced (0.5f), 12.0f, 1.2f);

            auto inner = getLocalBounds().reduced (20, 16);
            // ear icon: a circle with a sound wave
            auto icon = inner.removeFromLeft (34).removeFromTop (34).toFloat();
            g.setColour (theme::accent.withAlpha (0.18f));
            g.fillEllipse (icon);
            g.setColour (theme::accent);
            Path p;
            p.addCentredArc (icon.getCentreX() - 2, icon.getCentreY(), 7, 9, 0, -0.6f, MathConstants<float>::pi + 0.2f, true);
            g.strokePath (p, PathStrokeType (2.0f, PathStrokeType::curved, PathStrokeType::rounded));
            for (int i = 1; i <= 2; ++i)
            {
                Path w;
                w.addCentredArc (icon.getCentreX() + 4, icon.getCentreY(), 4.0f * i, 5.0f * i, 0, 0.5f, MathConstants<float>::pi - 0.5f, true);
                g.setColour (theme::accent.withAlpha (0.9f - 0.3f * i));
                g.strokePath (w, PathStrokeType (1.5f));
            }
            inner.removeFromLeft (12);

            g.setColour (theme::text);
            g.setFont (theme::ui (16.0f, true));
            g.drawText (title, inner.removeFromTop (24), Justification::centredLeft);
            g.setColour (theme::dim);
            g.setFont (theme::ui (13.0f));
            g.drawFittedText (body, inner.removeFromTop (74), Justification::topLeft, 4);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (20, 14).removeFromBottom (30);
            r.removeFromLeft (46);
            more.setBounds (r.removeFromRight (30));
            r.removeFromRight (8);
            primary.setBounds (r.removeFromLeft (150));
            r.removeFromLeft (8);
            secondary.setBounds (r.removeFromLeft (110));
        }

        void place()
        {
            if (auto* p = getParentComponent())
                setBounds (p->getWidth() - 440 - 16, 96, 440, 170);
        }

    private:
        void timerCallback() override
        {
            auto* guard = session.masterGuard();
            tick (session.isPlaying(), guard != nullptr ? guard->meter().shortTerm() : -100.0f);
        }

        void showReminder()
        {
            title = "Time for an ear break";
            auto mins = juce::roundToInt (listened / 60.0);
            body = "You've been listening for " + juce::String (mins) + " minutes, on average " + juce::String (averageLufs(), 0)
                 + " LUFS on the master (loudest " + juce::String (loudest, 0) + "). Five minutes of quiet resets your ears, "
                   "and your mix calls are better after it.";
            primary.setButtonText ("Take a 5-min break");
            secondary.setButtonText ("Snooze 15 min");
            place();
            setVisible (true);
            toFront (false);
            repaint();
        }

        void startBreak()
        {
            if (session.isPlaying()) session.getEdit().getTransport().stop (false, false);
            onBreak = true;
            breakLeft = 5 * 60;
            primary.setButtonText ("I'm back");
            secondary.setButtonText ("End the break");
            updateText();
        }

        void updateText()
        {
            title = "Ear break: " + juce::String (breakLeft / 60) + ":" + juce::String (breakLeft % 60).paddedLeft ('0', 2) + " left";
            body = "Take your headphones off and step away from the speakers. Silence works best; quiet talk is fine. "
                   "When you come back, play the mix a little quieter first.";
            repaint();
        }

        void finishBreak()
        {
            onBreak = false;
            reset();
            setVisible (false);
            if (session.onMessage) session.onMessage ("Ears rested. The listening count starts again.");
        }

        void snooze()
        {
            nextAt = listened + 15 * 60.0;
            setVisible (false);
        }

        SessionController& session;
        juce::PropertiesFile& settings;
        juce::TextButton primary, secondary, more { "..." };
        juce::String title, body;
        double listened = 0, energy = 0, nextAt = 0;
        int count = 0, quietFor = 0, breakLeft = 0;
        float loudest = -70.0f;
        bool onBreak = false;
    };
}
