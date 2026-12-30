#pragma once

#include "Common.h"

namespace mixchive
{
    // Everything Mixchive knows about installed plugins: what each plugin file
    // contains, which files failed to scan (the blacklist), which plugins you
    // blocked yourself, and the last acceptance-test result for each plugin.
    // Stored as readable XML in ~/Library/Application Support/Mixchive.
    // Message thread only.
    class PluginCatalog : public juce::ChangeBroadcaster
    {
    public:
        struct FileEntry
        {
            juce::String format;       // "VST3" or "AudioUnit"
            juce::String id;           // bundle path, or AU identifier
            juce::String fingerprint;  // version + modification time; a change triggers a rescan
            juce::String status;       // ok | empty | crash | timeout | error
            juce::String message;      // shown to you when something went wrong
            juce::Time scannedAt;
            juce::Array<juce::PluginDescription> plugins;

            bool isProblem() const     { return status != "ok"; }
            juce::String displayName() const;
        };

        struct WorkItem
        {
            juce::String format, id, fingerprint, reason;
            bool isWaveShell() const;
        };

        // Defaults to the real files in Application Support; tests pass temporary ones.
        explicit PluginCatalog (juce::File catalogFile = paths::catalogFile(),
                                juce::File resultsFile = paths::acceptanceFile());

        void load();
        void save() const;

        //== Scanning ==========================================================
        // Compares what's on disk with the catalog and returns what needs scanning.
        // New and changed files are always returned; failed files only if `retryFailed`.
        std::vector<WorkItem> findWork (bool rescanEverything, bool retryFailed);
        WorkItem workItemFor (const FileEntry&) const;
        void applyScanResult (const WorkItem&, const juce::String& status, const juce::String& message,
                              const juce::Array<juce::PluginDescription>&);

        const std::vector<FileEntry>& getEntries() const   { return entries; }
        const FileEntry* findEntryFor (const juce::PluginDescription&) const;

        //== Plugins ===========================================================
        juce::Array<juce::PluginDescription> getAllPlugins() const;
        // KORD's own stock plugins: always there, never scanned or saved.
        void setStockPlugins (juce::Array<juce::PluginDescription> s)   { stock = std::move (s); }
        // One description per plugin: VST3 over AU, newest Waves shell over older ones.
        juce::Array<juce::PluginDescription> getPreferredPlugins (bool effectsOnly) const;
        juce::Array<juce::PluginDescription> getInstruments() const;
        std::optional<juce::PluginDescription> findByUid (const juce::String& uid) const;
        std::optional<juce::PluginDescription> findPreferred (const juce::String& vendorContains,
                                                              const juce::String& nameContains) const;

        bool isBlocked (const juce::String& uid) const     { return blockedUids.contains (uid); }
        void setBlocked (const juce::String& uid, bool shouldBlock);

        void updateKnownPluginList (juce::KnownPluginList&) const;

        //== Favourites and recently used (shown at the top of the plugin picker) ==
        bool isFavourite (const juce::String& uid) const   { return favourites.contains (uid); }
        void toggleFavourite (const juce::String& uid);
        void noteUsed (const juce::String& uid);
        const juce::StringArray& getFavourites() const     { return favourites; }
        const juce::StringArray& getRecents() const        { return recents; }

        //== Waves =============================================================
        juce::StringArray installedWaveShellVersions() const;   // newest first
        int countWavesPlugins() const;

        //== Acceptance results ================================================
        void setTestResult (const juce::XmlElement& result);
        const juce::XmlElement* getTestResult (const juce::String& uid) const;
        void clearTestResults();

        // Every VST3 in a folder and the folders inside it. singleFilesToo: also the ones that are one file (Windows).
       #if JUCE_WINDOWS
        static constexpr bool vst3CanBeOneFile = true;
       #else
        static constexpr bool vst3CanBeOneFile = false;
       #endif
        static juce::Array<juce::File> findVst3Files (const juce::File& folder, bool singleFilesToo = vst3CanBeOneFile);

        static juce::String fingerprintFor (const juce::String& format, const juce::String& id, const juce::String& auVersion = {});

    private:
        juce::Array<juce::PluginDescription> stock;
        FileEntry* findEntry (const juce::String& format, const juce::String& id);
        juce::File catalogPath, resultsPath;
        std::vector<FileEntry> entries;
        juce::StringArray blockedUids, favourites, recents;
        juce::XmlElement testResults { "ACCEPTANCE_RESULTS" };
    };
}
