#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>

namespace mixchive
{
    // Keeps a window (a plugin window) floating above KORD's main window, so clicking the playlist
    // doesn't send it behind. It hides while another app is in front. No-op where not supported.
    void floatAboveMainWindow (juce::Component& window);

    // Plugin windows take the keyboard while they're in front, so Space never reached Mixchive.
    // This watches key presses app-wide: when a plugin window is the key window and you're not
    // typing into a text field, Space goes to `onSpace` (play / stop) instead of the plugin.
    // `isPluginWindow` decides which windows count. Call remove before the callbacks die.
    void installPluginWindowKeys (std::function<bool (juce::Component* window)> isPluginWindow,
                                  std::function<void()> onSpace);
    void removePluginWindowKeys();
}
