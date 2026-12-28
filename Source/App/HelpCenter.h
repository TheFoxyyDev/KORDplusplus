#pragma once

#include "Common.h"

// The KORD Guide: shortcuts (drawn as keycaps), the feature list (what's where), and a guided
// tour that lights up one part of the window at a time with a short explanation.
namespace mixchive::help
{
    // Opens the guide (or brings it to the front). tab: 0 shortcuts, 1 features.
    void showGuide (juce::Component* centreAround, std::unique_ptr<juce::DocumentWindow>& holder, int tab,
                    std::function<void()> startTour);

    // Draws the guide to an image (previews and checks).
    juce::Image renderGuide (int tab, int width, int height, const juce::String& filter = {});

    struct TourStep
    {
        juce::String title, body;
        std::function<juce::Rectangle<int>()> target;   // in the overlay's parent coordinates; empty = centre card only
        std::function<void()> before;                    // e.g. switch to the Edit page first
    };

    // Dims everything except the step's target, draws a glow around it and a card that explains
    // it, with Back / Next / Done. Esc or "Skip" ends it. Arrow keys step through.
    class TourOverlay : public juce::Component, private juce::Timer
    {
    public:
        TourOverlay (std::vector<TourStep>, std::function<void()> onFinished);
        ~TourOverlay() override;
        void paint (juce::Graphics&) override;
        void resized() override;
        bool keyPressed (const juce::KeyPress&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void parentSizeChanged() override;
        juce::StringArray problems (size_t expectedSteps);   // steps whose highlight or card is wrong (0: any number of steps)
        void jumpTo (int step)   { go (step); hole = holeTo; stopTimer(); repaint(); }   // no animation (previews)

    private:
        std::vector<TourStep> steps;
        std::function<void()> finished;
        int index = 0;
        juce::Rectangle<float> hole, holeFrom, holeTo;
        double animStart = 0;
        juce::TextButton back { "Back" }, next { "Next" }, skip { "Skip tour" };
        juce::Rectangle<int> card;

        void go (int i);
        juce::Rectangle<float> targetOf (const TourStep&) const;
        void finish();
        void layoutCard();
        void timerCallback() override;
    };
}
