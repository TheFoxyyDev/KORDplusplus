#pragma once

#include "Common.h"
#include "Theme.h"

namespace mixchive
{
    // "Save before closing?": a small window in the middle of the screen, above everything (plugin windows too).
    // Return saves, Esc keeps KORD open.
    class SaveQuestion final : public juce::Component
    {
    public:
        enum class Answer { save, dontSave, cancel };

        SaveQuestion (const juce::String& sessionName, const juce::String& detailText, std::function<void (Answer)> f)
            : name (sessionName), detail (detailText), onAnswer (std::move (f))
        {
            save.setButtonText ("Save");
            dont.setButtonText ("Don't save");
            cancel.setButtonText ("Cancel");
            save.setColour (juce::TextButton::buttonColourId, theme::accent.darker (0.5f));
            save.onClick   = [this] { answer (Answer::save); };
            dont.onClick   = [this] { answer (Answer::dontSave); };
            cancel.onClick = [this] { answer (Answer::cancel); };
            for (auto* b : { &save, &dont, &cancel }) { b->setWantsKeyboardFocus (false); addAndMakeVisible (b); }
            setWantsKeyboardFocus (true);
            setOpaque (true);
            setSize (440, 196);
        }

        void open()
        {
            setAlwaysOnTop (true);
            addToDesktop (juce::ComponentPeer::windowHasDropShadow);
            if (auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForPoint (juce::Desktop::getMousePosition()))
                setCentrePosition (d->userArea.getCentre());
            setVisible (true);
            toFront (true);
            enterModalState (true);
        }

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();
            g.setGradientFill (juce::ColourGradient (theme::raised.brighter (0.05f), 0, 0, theme::panel, 0, r.getHeight(), false));
            g.fillRect (r);
            g.setColour (theme::line.brighter (0.2f));
            g.drawRect (r, 1.0f);
            auto in = getLocalBounds().reduced (24, 22);
            g.setColour (theme::text);
            g.setFont (theme::ui (19.0f, true));
            g.drawText ("Save before closing?", in.removeFromTop (26), juce::Justification::centredLeft);
            in.removeFromTop (8);
            g.setColour (theme::text.withAlpha (0.9f));
            g.setFont (theme::ui (14.0f, true));
            g.drawText (name, in.removeFromTop (20), juce::Justification::centredLeft, true);
            g.setColour (theme::dim);
            g.setFont (theme::ui (13.0f));
            g.drawFittedText (detail, in.removeFromTop (38), juce::Justification::topLeft, 2);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (24, 20).removeFromBottom (34);
            save.setBounds (r.removeFromRight (120)); r.removeFromRight (10);
            cancel.setBounds (r.removeFromRight (100));
            dont.setBounds (r.removeFromLeft (120));
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey) { answer (Answer::save); return true; }
            if (k == juce::KeyPress::escapeKey) { answer (Answer::cancel); return true; }
            return false;
        }

        void inputAttemptWhenModal() override   { toFront (true); }

    private:
        void answer (Answer a)
        {
            if (answered) return;
            answered = true;
            exitModalState (0);
            setVisible (false);
            // Never delete this window from inside its own click.
            juce::MessageManager::callAsync ([f = onAnswer, a] { f (a); });
        }

        juce::String name, detail;
        std::function<void (Answer)> onAnswer;
        juce::TextButton save, dont, cancel;
        bool answered = false;
    };
}
