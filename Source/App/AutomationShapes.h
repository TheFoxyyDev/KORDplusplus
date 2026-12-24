#pragma once

#include "Common.h"

namespace mixchive
{
    struct AppContext;

    // Ready-made automation moves (FL Studio style "automation presets"): drawn onto any
    // parameter over a length you pick, repeating at a rate you pick.
    namespace autoshapes
    {
        enum class Shape
        {
            rampUp, rampDown, upDown, downUp,     // one move over the whole length (100% = full range)
            swell, drop,                          // exponential riser / falloff
            wobble, triangle, sawUp, sawDown,     // repeating at the rate
            square, gate, pump, randomSteps
        };

        constexpr int numShapes = 14;
        juce::String name (Shape);
        bool repeats (Shape);

        struct Options
        {
            Shape shape = Shape::rampUp;
            double startSeconds = 0.0;
            double lengthSeconds = 2.0;
            double cycleSeconds = 0.5;       // for repeating shapes
            float low = 0.0f, high = 1.0f;   // 0..1 of the parameter's range
            bool replace = true;             // clear existing points in that stretch first
            juce::uint32 seed = 1;
        };

        // Writes the shape into the parameter's automation curve. Returns the number of points.
        int apply (te::AutomatableParameter&, const Options&);

        // The shape as a 0..1 value (y up) at x in 0..1 of one length, for previews.
        juce::Path preview (Shape, juce::Rectangle<float>);
    }

    // A pop-up next to `anchor`: pick a shape, its length, rate and range, then Apply.
    void showAutomationPresets (AppContext&, te::AutomatableParameter::Ptr, juce::Component& anchor,
                                std::function<void()> onApplied = {});
}
