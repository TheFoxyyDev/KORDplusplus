#include "AudioPrefs.h"
#include <tracktion_engine/tracktion_engine.h>
#include <tracktion_graph/tracktion_graph.h>

#import <Foundation/Foundation.h>
#include <CoreAudio/CoreAudio.h>
#include <IOKit/ps/IOPowerSources.h>
#include <IOKit/ps/IOPSKeys.h>
#include <sys/sysctl.h>

namespace mixchive::audioprefs
{
    using namespace juce;

    //==========================================================================
    static id appNapToken = nil;

    void apply()
    {
        auto& p = get();

        // Efficient: worker threads sleep on a semaphore between blocks (less heat on a hot i9).
        // Responsive: they spin briefly first, then sleep (Tracktion's default; lowest jitter).
        tracktion::engine::EditPlaybackContext::setThreadPoolStrategy ((int) (p.threadMode == 0 ? tracktion::graph::ThreadPoolStrategy::semaphore
                                                                                                 : tracktion::graph::ThreadPoolStrategy::lightweightSemHybrid));

        // App Nap and timer coalescing can delay audio work when Mixchive isn't the front app.
        if (p.keepAudioAwake && appNapToken == nil)
        {
            appNapToken = [[NSProcessInfo processInfo] beginActivityWithOptions: NSActivityUserInitiated | NSActivityLatencyCritical
                                                                         reason: @"KORD is processing audio"];
            [appNapToken retain];
        }
        else if (! p.keepAudioAwake && appNapToken != nil)
        {
            [[NSProcessInfo processInfo] endActivity: appNapToken];
            [appNapToken release];
            appNapToken = nil;
        }
    }

    bool isOnBattery()
    {
        bool battery = false;
        if (CFTypeRef info = IOPSCopyPowerSourcesInfo())
        {
            if (CFStringRef type = IOPSGetProvidingPowerSourceType (info))
                battery = CFStringCompare (type, CFSTR (kIOPMBatteryPowerKey), 0) == kCFCompareEqualTo;
            CFRelease (info);
        }
        return battery;
    }

    bool isLowPowerMode()
    {
        if (@available (macOS 12.0, *))
            return [[NSProcessInfo processInfo] isLowPowerModeEnabled];
        return false;
    }

    int thermalState()
    {
        return (int) [[NSProcessInfo processInfo] thermalState];
    }

    //==========================================================================
    namespace
    {
        template <typename T>
        bool getProperty (AudioObjectID obj, AudioObjectPropertySelector sel, T& out, AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal)
        {
            AudioObjectPropertyAddress addr { sel, scope, kAudioObjectPropertyElementMain };
            UInt32 size = sizeof (T);
            return AudioObjectGetPropertyData (obj, &addr, 0, nullptr, &size, &out) == noErr;
        }

        String nameOf (AudioObjectID dev)
        {
            CFStringRef cf = nullptr;
            if (! getProperty (dev, kAudioObjectPropertyName, cf) || cf == nullptr)
                return {};
            auto s = String::fromCFString (cf);
            CFRelease (cf);
            return s;
        }
    }

    bool isBluetooth (const String& deviceName)
    {
        if (deviceName.isEmpty())
            return false;

        AudioObjectPropertyAddress addr { kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
        UInt32 size = 0;
        if (AudioObjectGetPropertyDataSize (kAudioObjectSystemObject, &addr, 0, nullptr, &size) != noErr)
            return false;

        std::vector<AudioObjectID> ids (size / sizeof (AudioObjectID));
        if (AudioObjectGetPropertyData (kAudioObjectSystemObject, &addr, 0, nullptr, &size, ids.data()) != noErr)
            return false;

        for (auto dev : ids)
        {
            auto name = nameOf (dev);
            // JUCE may add a suffix to tell identically named devices apart.
            if (name.isEmpty() || ! (deviceName == name || deviceName.startsWith (name)))
                continue;

            UInt32 transport = 0;
            if (getProperty (dev, kAudioDevicePropertyTransportType, transport)
                 && (transport == kAudioDeviceTransportTypeBluetooth || transport == kAudioDeviceTransportTypeBluetoothLE))
                return true;
        }
        return false;
    }

    //==========================================================================
    namespace
    {
        class SafeCoreAudioType : public AudioIODeviceType, private AudioIODeviceType::Listener
        {
        public:
            SafeCoreAudioType() : AudioIODeviceType ("CoreAudio"), inner (AudioIODeviceType::createAudioIODeviceType_CoreAudio())
            {
                if (inner != nullptr)
                    inner->addListener (this);
            }

            ~SafeCoreAudioType() override
            {
                if (inner != nullptr)
                    inner->removeListener (this);
            }

            void scanForDevices() override
            {
                if (inner != nullptr)
                    inner->scanForDevices();
            }

            StringArray getDeviceNames (bool wantInputNames) const override
            {
                if (inner == nullptr) return {};
                auto names = inner->getDeviceNames (wantInputNames);
                if (wantInputNames && ! get().allowBluetoothInputs)
                    for (int i = names.size(); --i >= 0;)
                        if (isBluetooth (names[i]))
                            names.remove (i);
                return names;
            }

            int getDefaultDeviceIndex (bool forInput) const override
            {
                if (inner == nullptr) return -1;
                if (! forInput)
                    return inner->getDefaultDeviceIndex (false);

                // The input of the default output device (a Scarlett is both); otherwise the Mac's
                // default input if it isn't Bluetooth; never any input next to a Bluetooth output,
                // whose sample rate macOS may switch while it plays.
                auto names = getDeviceNames (true);
                auto macDefault = inner->getDeviceNames (true)[inner->getDefaultDeviceIndex (true)];
                auto output = inner->getDeviceNames (false)[inner->getDefaultDeviceIndex (false)];
                if (output.isNotEmpty() && names.contains (output))   return names.indexOf (output);
                if (! isBluetooth (output) && names.contains (macDefault)) return names.indexOf (macDefault);
                return -1;
            }

            int getIndexOfDevice (AudioIODevice* device, bool asInput) const override
            {
                if (inner == nullptr || device == nullptr) return -1;
                auto i = inner->getIndexOfDevice (device, asInput);
                auto name = inner->getDeviceNames (asInput)[i];
                return name.isEmpty() ? -1 : getDeviceNames (asInput).indexOf (name);
            }

            bool hasSeparateInputsAndOutputs() const override   { return true; }

            AudioIODevice* createDevice (const String& outputName, const String& inputName) override
            {
                if (inner == nullptr) return nullptr;
                auto in = inputName;
                if (! get().allowBluetoothInputs && isBluetooth (in))
                    in = {};   // never open a Bluetooth mic behind your back
                return inner->createDevice (outputName, in);
            }

        private:
            void audioDeviceListChanged() override   { callDeviceChangeListeners(); }

            std::unique_ptr<AudioIODeviceType> inner;
        };
    }

    std::unique_ptr<AudioIODeviceType> createSafeCoreAudioType()
    {
        return std::make_unique<SafeCoreAudioType>();
    }
}

namespace mixchive::audioprefs
{
    std::vector<std::unique_ptr<AudioIODeviceType>> createDeviceTypes()
    {
        std::vector<std::unique_ptr<AudioIODeviceType>> types;
        types.push_back (createSafeCoreAudioType());
        return types;
    }
}
