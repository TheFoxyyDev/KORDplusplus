#pragma once

#include "SessionController.h"
#include <map>
#include <deque>

// Stem import: a folder of stems from an artist or producer becomes a ready-to-mix session.
//  - every file gets a role from its name (Beat, Lead vocal, Adlib, Kick, 808...), which you can change
//  - a checkup flags what was sent wrong (start points, sample rates, clipping, fake stereo, silence,
//    printed reverb or limiting, phase)
//  - import: tempo and key, lined up so the beat starts on bar 1, routed into the buses, the vocal
//    chain on the vocals, reverb/delay sends ready, faders matched to the artist's rough mix
namespace mixchive::stems
{
    enum class Role { beat, leadVocal, doubleVocal, adlib, harmony, fxVocal, kick, bass, drums, music, fx, roughMix, other, ignore, numRoles };

    const char* roleName (Role);
    Role roleFromName (const juce::String& fileName);
    bool isVocal (Role);
    bool isInstrument (Role);

    struct FileInfo
    {
        juce::File file;
        Role role = Role::other;
        bool import = true, chain = false;

        // From the checkup
        bool analysed = false, readable = true;
        double sampleRate = 0, seconds = 0, firstSound = 0;
        int bits = 0, channels = 0, clipSpots = 0;
        float peakDb = -100, rmsDb = -100, lrCorrelation = 1;
        bool silent = false, fakeStereo = false, wet = false, limited = false;
        juce::StringArray issues;                  // plain-language problems
        std::vector<float> lowRate;                // mono at about 4 kHz, for phase checks
        std::vector<std::array<float, 6>> bands;   // band energy every 0.25 s, for the rough-mix match

        juce::String summaryLine() const;          // "48 kHz / 24-bit / stereo / 3:12"
    };

    void analyse (FileInfo&, std::function<bool()> shouldStop = {});   // fills the checkup fields (slow: reads the file)
    void checkTogether (std::vector<FileInfo>&);                        // start points, sample rates, phase between stems

    // Fader levels (dB, loudest = 0) that make the stems' balance match the rough mix. Missing = not found.
    std::map<juce::String, float> matchRough (const std::vector<FileInfo>&, juce::StringArray& notFound);

    struct Options
    {
        bool newSession = false;      // start a new session (vocal template) first
        bool tempoAndKey = true;
        bool lineUp = true;
        bool vocalChain = true;
        bool sends = true;
        bool matchRoughMix = true;
        bool recTrack = false;        // off: an empty REC goes away (one with takes on it always stays)
        bool roughAsReference = true; // the rough mix on a muted track, to compare
    };

    // Runs the import a step at a time on the message thread (plugins load one by one, so the
    // window keeps updating). `progress` gets a line per step; `done` the summary.
    void runImport (SessionController&, PluginCatalog&, std::vector<FileInfo>, Options,
                    std::function<void (const juce::String&)> progress, std::function<void (const juce::String&)> done);

    // The vocal chain, in order: (vendor, plugin name)
    const std::vector<std::pair<const char*, const char*>>& vocalChain();
}
