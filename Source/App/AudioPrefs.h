#pragma once

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_data_structures/juce_data_structures.h>
#include <atomic>

// Audio preferences that tune Mixchive for a hot, hyperthreaded Intel MacBook (i9-9880H:
// 8 cores, 16 threads) and the guard that keeps Bluetooth microphones from being opened.
namespace mixchive::audioprefs
{
    struct Prefs
    {
        int audioThreads = 0;           // threads processing the mix; 0 = automatic (physical cores - 2)
        int threadMode = 1;             // 0 = efficient (threads sleep), 1 = responsive (short spin, then sleep)
        int trackingBuffer = 128;       // buffer Tracking Mode switches to
        double trackingBypassMs = 1.5;  // Tracking Mode bypasses plugins adding more latency than this
        bool allowBluetoothInputs = false;
        bool keepAudioAwake = true;     // stop macOS App Nap / timer throttling from starving audio
    };

    Prefs& get();                                   // process-wide (read on any thread only for ints/bools)
    void load (juce::PropertiesFile&);
    void save (juce::PropertiesFile&);
    void apply();                                   // thread mode + App Nap; call after changing prefs

    int automaticAudioThreads();                    // physical cores - 2, at least 2
    int effectiveAudioThreads();                    // the setting, or automatic

    //== System state (for the Troubleshoot page) ==========================================
    int physicalCores();
    int logicalCores();
    juce::String cpuName();
    bool isOnBattery();
    bool isLowPowerMode();
    int thermalState();                             // 0 nominal, 1 fair, 2 serious, 3 critical

    //== Devices ==========================================================================
    // True for Bluetooth / Bluetooth LE devices (AirPods, Beats, Bluetooth speakers and headsets).
    // Opening a Bluetooth microphone drops the headset to 8-24 kHz "headset mode", which sounds bad,
    // and the resulting sample-rate change while running crashed Mixchive.
    bool isBluetooth (const juce::String& deviceName);

    // Wraps macOS's CoreAudio device list and hides Bluetooth microphones (unless allowed), so no
    // code path, not even JUCE falling back to the Mac's default input, can open one. Same type name
    // as CoreAudio, so saved settings keep working.
    std::unique_ptr<juce::AudioIODeviceType> createSafeCoreAudioType();

    // The audio device types KORD offers on this system: the Bluetooth-safe CoreAudio list on macOS;
    // on Windows, JUCE's usual list (WASAPI, DirectSound, and ASIO when built with the ASIO SDK).
    std::vector<std::unique_ptr<juce::AudioIODeviceType>> createDeviceTypes();
}
