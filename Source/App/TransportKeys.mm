#include "TransportKeys.h"
#import <Cocoa/Cocoa.h>

namespace mixchive
{
    namespace
    {
        id monitor = nil;
        std::function<bool (juce::Component*)> windowTest;
        std::function<void()> spaceAction;

        juce::Component* componentForWindow (NSWindow* w)
        {
            if (w == nil)
                return nullptr;
            for (int i = juce::ComponentPeer::getNumPeers(); --i >= 0;)
                if (auto* peer = juce::ComponentPeer::getPeer (i))
                    if ([(NSView*) peer->getNativeHandle() window] == w)
                        return &peer->getComponent();
            return nullptr;
        }
    }

    void installPluginWindowKeys (std::function<bool (juce::Component*)> isPluginWindow, std::function<void()> onSpace)
    {
        removePluginWindowKeys();
        windowTest = std::move (isPluginWindow);
        spaceAction = std::move (onSpace);

        monitor = [NSEvent addLocalMonitorForEventsMatchingMask: NSEventMaskKeyDown
                                                        handler: ^NSEvent* (NSEvent* e)
        {
            constexpr unsigned short spaceKeyCode = 49;
            auto mods = [e modifierFlags] & (NSEventModifierFlagCommand | NSEventModifierFlagOption
                                             | NSEventModifierFlagControl | NSEventModifierFlagShift);
            if ([e keyCode] != spaceKeyCode || mods != 0 || [e isARepeat])
                return e;

            auto* window = [e window];
            // Typing a preset name or a value in the plugin: let the space through.
            if ([[window firstResponder] isKindOfClass: [NSText class]])
                return e;

            auto* comp = componentForWindow (window);
            if (comp == nullptr || windowTest == nullptr || ! windowTest (comp))
                return e;

            if (spaceAction != nullptr)
                spaceAction();
            return nil;   // swallowed: the plugin doesn't also see it
        }];
    }

    void floatAboveMainWindow (juce::Component& w)
    {
        if (auto* peer = w.getPeer())
            if (auto* view = (NSView*) peer->getNativeHandle())
                if (auto* win = [view window])
                {
                    [win setLevel: NSFloatingWindowLevel];
                    [win setHidesOnDeactivate: YES];
                }
    }

    void removePluginWindowKeys()
    {
        if (monitor != nil)
        {
            [NSEvent removeMonitor: monitor];
            monitor = nil;
        }
        windowTest = nullptr;
        spaceAction = nullptr;
    }
}
