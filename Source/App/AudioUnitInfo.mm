#include "AudioUnitInfo.h"
#include <AudioToolbox/AudioToolbox.h>

namespace mixchive::au
{
    static juce::String fourCC (OSType t)
    {
        char c[5] = { (char) ((t >> 24) & 0xff), (char) ((t >> 16) & 0xff), (char) ((t >> 8) & 0xff), (char) (t & 0xff), 0 };
        return juce::String (juce::CharPointer_UTF8 (c));
    }

    std::vector<ComponentInfo> listEffects()
    {
        std::vector<ComponentInfo> result;

        for (OSType type : { kAudioUnitType_Effect, kAudioUnitType_MusicEffect })
        {
            AudioComponentDescription desc {};
            desc.componentType = type;
            AudioComponent comp = nullptr;

            while ((comp = AudioComponentFindNext (comp, &desc)) != nullptr)
            {
                AudioComponentDescription d {};
                if (AudioComponentGetDescription (comp, &d) != noErr)
                    continue;

                // Skip Apple's built-in units; they're not part of anyone's mix chain here.
                if (d.componentManufacturer == kAudioUnitManufacturer_Apple)
                    continue;

                ComponentInfo info;
                info.identifier = "AudioUnit:Effects/" + fourCC (d.componentType) + ","
                                  + fourCC (d.componentSubType) + "," + fourCC (d.componentManufacturer);

                CFStringRef cfName = nullptr;
                if (AudioComponentCopyName (comp, &cfName) == noErr && cfName != nullptr)
                {
                    auto full = juce::String::fromCFString (cfName);
                    CFRelease (cfName);
                    info.manufacturer = full.upToFirstOccurrenceOf (":", false, false).trim();
                    info.name = full.fromFirstOccurrenceOf (":", false, false).trim();
                    if (info.name.isEmpty())
                        info.name = full;
                }

                UInt32 v = 0;
                if (AudioComponentGetVersion (comp, &v) == noErr)
                    info.version = juce::String ((v >> 16) & 0xffff) + "." + juce::String ((v >> 8) & 0xff) + "." + juce::String (v & 0xff);

                info.isWaves = info.manufacturer.startsWithIgnoreCase ("Waves");
                result.push_back (info);
            }
        }

        return result;
    }
}
