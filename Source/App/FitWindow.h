#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace mixchive
{
    // Where a window goes so that all of it is on the screen, and how much its contents shrink to manage that.
    struct WindowFit
    {
        float scale = 1.0f;
        juce::Rectangle<int> bounds;   // of the contents, below the title bar, in the window's own (scaled) units

        // area: the part of the screen that's free. want: the size it opens at when there's room.
        // need: the size at which everything still shows; on a smaller screen than that it shrinks.
        static WindowFit find (juce::Rectangle<int> area, int titleBar, juce::Point<int> want, juce::Point<int> need)
        {
            WindowFit f;
            auto w = (float) juce::jmax (100, area.getWidth()), h = (float) juce::jmax (100, area.getHeight() - titleBar);
            f.scale = juce::jlimit (0.5f, 1.0f, juce::jmin (w / (float) juce::jmax (1, need.x), h / (float) juce::jmax (1, need.y)));
            auto roomW = (int) (w / f.scale), roomH = (int) (h / f.scale);
            auto bw = juce::jmin (want.x, roomW), bh = juce::jmin (want.y, roomH);
            f.bounds = { juce::roundToInt ((float) area.getX() / f.scale) + (roomW - bw) / 2,
                         juce::roundToInt ((float) (area.getY() + titleBar) / f.scale) + (roomH - bh) / 2, bw, bh };
            return f;
        }
    };

    // A window that never opens bigger than the screen. (Plugin windows don't use it: plugins draw at their own size.)
    class FittedWindow : public juce::DocumentWindow
    {
    public:
        using DocumentWindow::DocumentWindow;

        float getDesktopScaleFactor() const override   { return fit * DocumentWindow::getDesktopScaleFactor(); }

        // Call once the contents are in. smallest: how far it can be resized down (none: it can't be resized).
        // On the screen `around` is on, or the main one.
        void fitToScreen (juce::Point<int> want, juce::Point<int> need, juce::Point<int> smallest = {},
                          juce::Point<int> largest = { 10000, 10000 }, const juce::Component* around = nullptr)
        {
            auto& displays = juce::Desktop::getInstance().getDisplays();
            auto* d = around != nullptr ? displays.getDisplayForRect (around->getScreenBounds()) : displays.getPrimaryDisplay();
            if (d == nullptr) { centreWithSize (want.x, want.y); return; }
           #if JUCE_WINDOWS
            constexpr int titleBar = 40;   // with the frame around the window
           #else
            constexpr int titleBar = 28;
           #endif
            auto f = WindowFit::find (d->userArea, titleBar, want, need);
            fit = f.scale;
            if (! smallest.isOrigin())
                setResizeLimits (juce::jmin (smallest.x, f.bounds.getWidth()), juce::jmin (smallest.y, f.bounds.getHeight()), largest.x, largest.y);
            setBounds (f.bounds);
        }

    private:
        float fit = 1.0f;
    };
}
