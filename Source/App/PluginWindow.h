#pragma once

#include "PluginCatalog.h"
#include "AudioPrefs.h"

namespace mixchive
{
    // Opens plugin UIs in their own windows. Tracktion calls this through UIBehaviour.
    bool isPluginWindow (juce::Component*);   // one of the windows that show a plugin's own UI

    class MixchiveUIBehaviour : public te::UIBehaviour
    {
    public:
        std::unique_ptr<juce::Component> createPluginWindow (te::PluginWindowState&) override;
        void recreatePluginWindowContentAsync (te::Plugin&) override;
        void runTaskWithProgressBar (te::ThreadPoolJobWithProgress&) override;   // renders (commit, freeze)
    };

    // Hooks into plugin loading: blocks plugins you blocked, and keeps the crash
    // journal so a crash during loading can be traced to the plugin responsible.
    class MixchiveEngineBehaviour : public te::EngineBehaviour
    {
    public:
        MixchiveEngineBehaviour (PluginCatalog& c, bool openAudioDevice = true, bool systemDevices = true)
            : catalog (c), openDevice (openAudioDevice), useSystemDevices (systemDevices) {}
        bool addSystemAudioIODeviceTypes() override { return useSystemDevices; }
        bool shouldLoadPlugin (te::ExternalPlugin&) override;
        void doAdditionalInitialisation (te::ExternalPlugin&) override;
        // Command-line runs (tests, level checks) never open the audio device: nothing reaches your speakers.
        bool autoInitialiseDeviceManager() override { return openDevice; }
        // Bypassed plugins leave the audio graph: no CPU, no latency (freeze, Tracking Mode).
        bool shouldBypassedPluginsBeRemovedFromPlaybackGraph() override { return true; }
        // Tracktion would use every logical core (16 on the i9). Hyperthread pairs fight over one
        // core and the plugins' own threads, so the default is physical cores - 2 (Audio Preferences).
        int getNumberOfCPUsToUseForAudio() override { return audioprefs::effectiveAudioThreads(); }

        // Every insert has a trim before and after it, so a channel needs ~3 plugin slots per insert
        // (Tracktion's defaults of 16 per track and 4 on the master would allow only a few).
        te::EditLimits getEditLimits() override
        {
            te::EditLimits limits;
            limits.maxPluginsOnTrack = 128;
            limits.maxNumMasterPlugins = 128;
            return limits;
        }

    private:
        PluginCatalog& catalog;
        bool openDevice, useSystemDevices;
    };
}
