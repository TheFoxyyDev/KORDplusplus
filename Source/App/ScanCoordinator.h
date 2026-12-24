#pragma once

#include "PluginCatalog.h"

namespace mixchive
{
    // Runs MixchiveScanner helper processes (up to 3 at once), one per plugin
    // file. A crash or hang only kills the helper; the file is then recorded in
    // the catalog as blacklisted with a readable reason.
    class ScanCoordinator : private juce::Thread
    {
    public:
        explicit ScanCoordinator (PluginCatalog&);
        ~ScanCoordinator() override;

        void start (std::vector<PluginCatalog::WorkItem>);
        void cancel();
        bool isScanning() const       { return isThreadRunning(); }

        // Called on the message thread.
        std::function<void (const juce::String& message, int done, int total)> onProgress;
        std::function<void (int numProblems)> onFinished;

        static constexpr int maxParallel = 3;
        static int timeoutMsFor (const PluginCatalog::WorkItem&);

    private:
        void run() override;

        struct Result
        {
            PluginCatalog::WorkItem item;
            juce::String status, message;
            juce::Array<juce::PluginDescription> found;
        };

        Result runOne (const PluginCatalog::WorkItem&, juce::ChildProcess&, const juce::File& out, juce::uint32 startMs);
        void post (std::function<void()>);

        PluginCatalog& catalog;
        std::vector<PluginCatalog::WorkItem> queue;
        std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
    };
}
