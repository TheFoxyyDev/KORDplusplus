#pragma once

#include "FitWindow.h"
#include "Views.h"

// Audio Preferences: a Mac-style settings window (sidebar + grouped rows) with everything that
// fixes crackles, CPU load and latency in one place: devices, buffer, threads, Tracking Mode
// and a live Troubleshoot page that checks the Mac (power, heat, Bluetooth) and fixes problems.
namespace mixchive
{
    class AudioPreferences : public juce::Component, private juce::ChangeListener, private juce::Timer
    {
    public:
        enum Section { devices, performance, troubleshoot };

        AudioPreferences (AppContext&, juce::PropertiesFile&);
        ~AudioPreferences() override;

        void showSection (int);
        void paint (juce::Graphics&) override;
        void resized() override;

        struct Page;   // one per section

    private:
        void changeListenerCallback (juce::ChangeBroadcaster*) override;
        void timerCallback() override;

        AppContext& ctx;
        juce::PropertiesFile& settings;
        juce::OwnedArray<juce::Button> sectionButtons;
        juce::OwnedArray<Page> pages;
        juce::Viewport viewport;
        int current = -1;
        static constexpr int sidebarWidth = 200;
    };

    class AudioPreferencesWindow : public FittedWindow
    {
    public:
        AudioPreferencesWindow (AppContext&, juce::PropertiesFile&, std::function<void()> onClose);
        void closeButtonPressed() override   { if (onClose) onClose(); }
        AudioPreferences& getPreferences()   { return *prefs; }

    private:
        AudioPreferences* prefs = nullptr;
        std::function<void()> onClose;
    };
}
