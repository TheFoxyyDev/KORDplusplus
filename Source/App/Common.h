#pragma once

#include <tracktion_engine/tracktion_engine.h>
#include <juce_audio_utils/juce_audio_utils.h>

namespace te = tracktion;
using namespace std::literals;

namespace mixchive
{
    // Folders and files Mixchive keeps outside your projects.
    namespace paths
    {
        juce::File appSupport();          // ~/Library/Application Support/Mixchive
        juce::File libraryDir();          // your templates and chains: appSupport(), except in tests
        void setLibraryDir (const juce::File&);   // tests only: they must never touch the real ones
        juce::File catalogFile();         // plugin catalog + blacklist
        juce::File acceptanceFile();      // last acceptance-test results
        juce::File crashJournalFile();
        juce::File scratchDir();          // temp job files for the scanner
        juce::File defaultProjectsDir();  // ~/Music/Mixchive
        juce::File testSignalFile();
        juce::File scannerExecutable();
        juce::StringArray vst3Folders();
        juce::File resourcesDir();         // bundled files: KORD.app/Contents/Resources, or Resources next to KORD.exe
        juce::File helpersDir();           // helper programs: KORD.app/Contents/Helpers, or next to KORD.exe
    }
}
