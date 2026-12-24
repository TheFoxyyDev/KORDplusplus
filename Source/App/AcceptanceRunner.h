#pragma once

#include "PluginCatalog.h"

namespace mixchive
{
    // Runs the automated part of the plugin acceptance test in MixchiveScanner
    // helpers: load, process noise, report latency, automate a parameter, save
    // state and recall it into a fresh instance. If a plugin crashes or hangs,
    // it's marked as failed and the run continues with the next plugin.
    class AcceptanceRunner : private juce::Thread
    {
    public:
        explicit AcceptanceRunner (PluginCatalog&);
        ~AcceptanceRunner() override;

        void start (juce::Array<juce::PluginDescription>, double sampleRate, int blockSize);
        void cancel()                  { stopThread (10000); }
        bool isRunning() const         { return isThreadRunning(); }

        std::function<void (const juce::String& message, int done, int total)> onProgress;
        std::function<void()> onFinished;

        static constexpr int perPluginTimeoutMs = 180 * 1000;
        static constexpr int maxParallel = 2;

    private:
        void run() override;
        void post (std::function<void()>);

        PluginCatalog& catalog;
        juce::Array<juce::PluginDescription> plugins;
        double rate = 48000.0;
        int block = 512;
        std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
    };
}
