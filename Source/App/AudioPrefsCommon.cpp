#include "AudioPrefs.h"

// The parts of the audio preferences that are the same on every system.
namespace mixchive::audioprefs
{
    using namespace juce;

    Prefs& get()
    {
        static Prefs prefs;
        return prefs;
    }

    void load (PropertiesFile& s)
    {
        auto& p = get();
        p.audioThreads         = s.getIntValue ("audioThreads", 0);
        p.threadMode           = s.getIntValue ("audioThreadMode", 1);
        p.trackingBuffer       = s.getIntValue ("trackingBuffer", 128);
        p.trackingBypassMs     = s.getDoubleValue ("trackingBypassMs", 1.5);
        p.allowBluetoothInputs = s.getBoolValue ("allowBluetoothInputs", false);
        p.keepAudioAwake       = s.getBoolValue ("keepAudioAwake", true);
    }

    void save (PropertiesFile& s)
    {
        auto& p = get();
        s.setValue ("audioThreads", p.audioThreads);
        s.setValue ("audioThreadMode", p.threadMode);
        s.setValue ("trackingBuffer", p.trackingBuffer);
        s.setValue ("trackingBypassMs", p.trackingBypassMs);
        s.setValue ("allowBluetoothInputs", p.allowBluetoothInputs);
        s.setValue ("keepAudioAwake", p.keepAudioAwake);
        s.saveIfNeeded();
    }

    int physicalCores()   { return jmax (1, SystemStats::getNumPhysicalCpus()); }
    int logicalCores()    { return jmax (1, SystemStats::getNumCpus()); }
    String cpuName()      { return SystemStats::getCpuModel(); }

    int automaticAudioThreads()
    {
        // Leave two real cores for the plugins' own threads (Auto-Tune, Waves) and the screen.
        // Hyperthreads share a core, so counting them only adds contention and heat.
        return jlimit (2, 12, physicalCores() - 2);
    }

    int effectiveAudioThreads()
    {
        auto n = get().audioThreads;
        return n > 0 ? jlimit (1, logicalCores(), n) : automaticAudioThreads();
    }

}
