#include "Common.h"

namespace mixchive::paths
{
    juce::File appSupport()
    {
       #if JUCE_MAC
        auto d = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                    .getChildFile ("Application Support/Mixchive");
       #else
        auto d = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Mixchive");   // %APPDATA%\Mixchive
       #endif
        d.createDirectory();
        return d;
    }

    static juce::File& libraryOverride()   { static juce::File f; return f; }
    void setLibraryDir (const juce::File& f)   { libraryOverride() = f; }
    juce::File libraryDir()   { return libraryOverride() != juce::File() ? libraryOverride() : appSupport(); }

    juce::File catalogFile()       { return appSupport().getChildFile ("PluginCatalog.xml"); }
    juce::File acceptanceFile()    { return appSupport().getChildFile ("AcceptanceResults.xml"); }
    juce::File crashJournalFile()  { return appSupport().getChildFile ("CrashJournal.txt"); }

    juce::File scratchDir()
    {
        auto d = appSupport().getChildFile ("Scratch");
        d.createDirectory();
        return d;
    }

    juce::File defaultProjectsDir()
    {
        auto d = juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Mixchive");
        d.createDirectory();
        return d;
    }

    juce::File testSignalFile()    { return appSupport().getChildFile ("Mixchive Test Signal.wav"); }

    juce::File resourcesDir()
    {
        auto exeDir = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
       #if JUCE_MAC
        return exeDir.getParentDirectory().getChildFile ("Resources");    // KORD.app/Contents/Resources
       #else
        return exeDir.getChildFile ("Resources");
       #endif
    }

    juce::File helpersDir()
    {
        auto exeDir = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
       #if JUCE_MAC
        return exeDir.getParentDirectory().getChildFile ("Helpers");      // KORD.app/Contents/Helpers
       #else
        return exeDir;
       #endif
    }

    juce::File scannerExecutable()
    {
       #if JUCE_MAC
        // Inside the app bundle: KORD.app/Contents/Helpers/MixchiveScanner.app
        return helpersDir().getChildFile ("MixchiveScanner.app/Contents/MacOS/MixchiveScanner");
       #elif JUCE_WINDOWS
        return helpersDir().getChildFile ("MixchiveScanner.exe");
       #else
        return helpersDir().getChildFile ("MixchiveScanner");
       #endif
    }

    juce::StringArray vst3Folders()
    {
       #if JUCE_MAC
        return { "/Library/Audio/Plug-Ins/VST3",
                 juce::File ("~/Library/Audio/Plug-Ins/VST3").getFullPathName() };
       #elif JUCE_WINDOWS
        // Windows: the standard VST3 folder (Program Files\Common Files\VST3), plus the per-user one.
        auto common = juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory).getChildFile ("Common Files/VST3");
        auto user = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getParentDirectory()
                        .getChildFile ("Local/Programs/Common/VST3");
        return { common.getFullPathName(), user.getFullPathName() };
       #else
        return { juce::File ("~/.vst3").getFullPathName(),
                 "/usr/local/lib/vst3",
                 "/usr/lib/vst3" };
       #endif
    }
}
