#pragma once

#include "AudioPrefs.h"
#include "FakeAudioDevice.h"
#include "GainStage.h"
#include "MasterGuard.h"
#include "MediaWindows.h"
#include "PluginCatalog.h"
#include "PluginWindow.h"
#include "SessionController.h"
#include "VocalSense.h"
#include "../Kord/KordPlugin.h"
#include "../Kord/KordRegistry.h"

namespace mixchive
{
    inline std::unique_ptr<te::Engine> createEngine (PluginCatalog& catalog,
                                                     bool fakeDevice,
                                                     bool openAudioDevices,
                                                     std::unique_ptr<te::PropertyStorage> propertyStorage = {})
    {
        // KORD adds the audio device types itself (never Tracktion's automatic setup): the Mac's
        // CoreAudio list goes through a filter that hides Bluetooth microphones. With AirPods connected,
        // macOS makes their mic the default input; opening it next to the output switched the AirPods
        // into 16 kHz headset mode while running and crashed KORD at launch.
        installMediaFormats();   // Windows: .m4a
        auto uiBehaviour = std::make_unique<MixchiveUIBehaviour>();
        auto engineBehaviour = std::make_unique<MixchiveEngineBehaviour> (catalog, false, false);
        auto engine = propertyStorage != nullptr
            ? std::make_unique<te::Engine> (std::move (propertyStorage), std::move (uiBehaviour), std::move (engineBehaviour))
            : std::make_unique<te::Engine> (fakeDevice ? "Mixchive Diagnostics" : "Mixchive",
                                            std::move (uiBehaviour), std::move (engineBehaviour));
        if (std::unique_ptr<juce::AudioFormat> media { createMediaFormat() })
            engine->getAudioFileFormatManager().addFormat ([] { return createMediaFormat(); }, false, false);

        auto& devices = engine->getDeviceManager();
        if (fakeDevice)
        {
            devices.deviceManager.addAudioDeviceType (std::make_unique<FakeAudioDeviceType> (1, 1, 16000.0, 512));
            devices.initialise();
        }
        else if (openAudioDevices)
        {
            for (auto& type : audioprefs::createDeviceTypes())
                devices.deviceManager.addAudioDeviceType (std::move (type));
            devices.initialise();
        }
        return engine;
    }

    inline void registerBuiltIns (te::Engine& engine, PluginCatalog& catalog)
    {
        engine.getPluginManager().createBuiltInType<GainStagePlugin>();
        engine.getPluginManager().createBuiltInType<MasterGuardPlugin>();
        engine.getPluginManager().createBuiltInType<VocalSensePlugin>();

        // KORD's own stock plugins, served by an in-app plugin format.
        auto& formats = engine.getPluginManager().pluginFormatManager;
        bool hasKord = false;
        for (auto* f : formats.getFormats()) hasKord = hasKord || f->getName() == kord::KordFormat::formatName;
        if (! hasKord) formats.addFormat (new kord::KordFormat());
        catalog.setStockPlugins (kord::allDescriptions());

        catalog.updateKnownPluginList (engine.getPluginManager().knownPluginList);
    }
}
