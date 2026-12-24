// Windows versions of the few parts of KORD that talk to the operating system directly.
// macOS uses AudioPrefs.mm, AudioUnitInfo.mm, TransportKeys.mm and QrCode.mm instead.
#include "AudioPrefs.h"
#include "AudioUnitInfo.h"
#include "TransportKeys.h"
#include <tracktion_engine/tracktion_engine.h>
#include <tracktion_graph/tracktion_graph.h>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#endif

namespace mixchive::audioprefs
{
    using namespace juce;

    void apply()
    {
        auto& p = get();
        tracktion::engine::EditPlaybackContext::setThreadPoolStrategy ((int) (p.threadMode == 0 ? tracktion::graph::ThreadPoolStrategy::semaphore
                                                                                                 : tracktion::graph::ThreadPoolStrategy::lightweightSemHybrid));
       #if JUCE_WINDOWS
        // Keep Windows from sleeping or dimming its timers while KORD plays (like App Nap on macOS).
        SetThreadExecutionState (p.keepAudioAwake ? (ES_CONTINUOUS | ES_SYSTEM_REQUIRED) : ES_CONTINUOUS);
       #endif
    }

    bool isOnBattery()
    {
       #if JUCE_WINDOWS
        SYSTEM_POWER_STATUS s {};
        return GetSystemPowerStatus (&s) && s.ACLineStatus == 0;
       #else
        return false;
       #endif
    }

    bool isLowPowerMode()
    {
       #if JUCE_WINDOWS
        SYSTEM_POWER_STATUS s {};
        return GetSystemPowerStatus (&s) && s.SystemStatusFlag == 1;   // battery saver on
       #else
        return false;
       #endif
    }

    int thermalState()   { return 0; }   // Windows doesn't report it to apps

    bool isBluetooth (const String& deviceName)
    {
        // Windows names Bluetooth headsets "Headset (AirPods Pro)", "Hands-Free AG Audio", etc.
        for (auto word : { "bluetooth", "airpods", "hands-free", "headset (", "beats" })
            if (deviceName.containsIgnoreCase (word))
                return true;
        return false;
    }

    std::vector<std::unique_ptr<AudioIODeviceType>> createDeviceTypes()
    {
        // JUCE's usual list for Windows: WASAPI (shared, exclusive, low latency), DirectSound,
        // and ASIO when KORD is built with Steinberg's ASIO SDK (JUCE_ASIO=1).
        AudioDeviceManager temp;
        OwnedArray<AudioIODeviceType> types;
        temp.createAudioDeviceTypes (types);
        std::vector<std::unique_ptr<AudioIODeviceType>> result;
        while (! types.isEmpty())
            result.emplace_back (types.removeAndReturn (0));
        return result;
    }
}

namespace mixchive::au
{
    std::vector<ComponentInfo> listEffects()   { return {}; }   // Audio Units exist only on macOS
}

namespace mixchive
{
    // On Windows, plugin windows don't take Space away from KORD the way macOS key windows do.
    void installPluginWindowKeys (std::function<bool (juce::Component*)>, std::function<void()>) {}
    void floatAboveMainWindow (juce::Component&) {}
    void removePluginWindowKeys() {}
}
