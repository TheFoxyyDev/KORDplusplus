#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <vector>

// Local tools: extra windows that exist only in a machine's own build. Files in Source/Local/
// are compiled when the folder exists and KORD_LOCAL_TOOLS is ON (the everyday build); release
// builds leave it off. Each tool registers itself and shows up in the Session menu.
namespace mixchive
{
    struct AppContext;

    struct LocalTool
    {
        juce::String name, description;
        juce::KeyPress key;                                   // optional shortcut
        std::function<void (AppContext&)> open;
        std::function<void (AppContext&, const juce::File& png, const juce::File& sample)> preview;   // diagnostics image
        std::function<void()> closeAll;                       // before the session and engine go away
    };

    inline std::vector<LocalTool>& localTools()
    {
        static std::vector<LocalTool> tools;
        return tools;
    }

    struct LocalToolRegistration
    {
        explicit LocalToolRegistration (LocalTool t)   { localTools().push_back (std::move (t)); }
    };
}
