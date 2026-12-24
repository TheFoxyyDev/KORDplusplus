#pragma once

#include "Common.h"

namespace mixchive
{
    // Shown over the window at launch (and from Session > New session...): pick a template for a new
    // song, or open a recent session. Mixchive itself starts with a blank session underneath.
    class StartScreen : public juce::Component
    {
    public:
        struct Callbacks
        {
            std::function<void()> blank;                         // keep the blank session
            std::function<void (std::optional<juce::File>)> fromTemplate;   // File() = built-in vocal template
            std::function<void (const juce::File&)> open;        // a recent session
            std::function<void()> openOther;                     // file chooser
            std::function<void()> cancel;                        // set when opened over a session: Esc / outside / Cancel keep it
            std::function<void()> tour;                          // "New to KORD? Take the tour"
            std::function<void()> templates;                     // the template manager (recording, mixing, mastering)
        };

        StartScreen (Callbacks, juce::StringArray recentPaths);
        ~StartScreen() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseUp (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        class Card;
        class RecentRow;
        Callbacks callbacks;
        juce::OwnedArray<Card> cards;
        juce::OwnedArray<RecentRow> recents;
        juce::TextButton templatesButton { "All templates..." }, openOtherButton { "Open other session..." }, closeButton { "Start blank" }, tourButton { "New to KORD? Take the tour" };
        juce::Rectangle<int> panel;
    };
}
