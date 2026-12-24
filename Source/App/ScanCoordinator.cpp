#include "ScanCoordinator.h"
#include "Shared/PluginNaming.h"

namespace mixchive
{
    using namespace juce;

    ScanCoordinator::ScanCoordinator (PluginCatalog& c) : Thread ("Mixchive plugin scan"), catalog (c) {}

    ScanCoordinator::~ScanCoordinator()
    {
        alive->store (false);
        cancel();
    }

    int ScanCoordinator::timeoutMsFor (const PluginCatalog::WorkItem& item)
    {
        // A WaveShell holds hundreds of plugins and can take many minutes.
        return item.isWaveShell() ? 30 * 60 * 1000 : 3 * 60 * 1000;
    }

    void ScanCoordinator::start (std::vector<PluginCatalog::WorkItem> work)
    {
        if (isThreadRunning() || work.empty())
            return;

        queue = std::move (work);
        startThread();
    }

    void ScanCoordinator::cancel()
    {
        stopThread (10000);
    }

    void ScanCoordinator::post (std::function<void()> fn)
    {
        MessageManager::callAsync ([a = alive, fn = std::move (fn)] { if (a->load()) fn(); });
    }

    void ScanCoordinator::run()
    {
        struct Running
        {
            PluginCatalog::WorkItem item;
            std::unique_ptr<ChildProcess> process;
            File out;
            uint32 startMs = 0;
        };

        auto exe = paths::scannerExecutable();
        std::vector<Running> running;
        size_t next = 0;
        int done = 0, problems = 0;
        const int total = (int) queue.size();

        auto finish = [&] (Result r)
        {
            ++done;
            if (r.status != "ok")
                ++problems;

            auto label = r.item.format == "VST3" ? File (r.item.id).getFileNameWithoutExtension() : r.item.id;
            auto msg = r.status == "ok" ? label + ": " + String (r.found.size()) + " plugin(s)"
                                        : label + ": " + r.message;

            post ([this, r = std::move (r), msg, done, total]
            {
                catalog.applyScanResult (r.item, r.status, r.message, r.found);
                if (onProgress) onProgress (msg, done, total);
            });
        };

        while (! threadShouldExit() && (next < queue.size() || ! running.empty()))
        {
            while (next < queue.size() && (int) running.size() < maxParallel)
            {
                Running r;
                r.item = queue[next++];
                r.out = paths::scratchDir().getChildFile ("scan_" + Uuid().toDashedString() + ".xml");
                r.process = std::make_unique<ChildProcess>();
                r.startMs = Time::getMillisecondCounter();

                auto label = r.item.format == "VST3" ? File (r.item.id).getFileNameWithoutExtension() : r.item.id;
                post ([this, label, done, total, waves = r.item.isWaveShell()]
                {
                    if (onProgress)
                        onProgress ("Scanning " + label + (waves ? " (WaveShell: this can take several minutes)" : ""), done, total);
                });

                if (! r.process->start (StringArray { exe.getFullPathName(), "--scan", r.item.format, r.item.id,
                                                       r.out.getFullPathName() }, 0))
                {
                    finish ({ r.item, "error", "Could not start the scanner helper at " + exe.getFullPathName(), {} });
                    continue;
                }

                running.push_back (std::move (r));
            }

            for (auto it = running.begin(); it != running.end();)
            {
                auto& r = *it;
                auto elapsed = (int) (Time::getMillisecondCounter() - r.startMs);

                if (r.process->isRunning() && elapsed < timeoutMsFor (r.item))
                {
                    ++it;
                    continue;
                }

                finish (runOne (r.item, *r.process, r.out, r.startMs));
                r.out.deleteFile();
                it = running.erase (it);
            }

            wait (100);
        }

        for (auto& r : running)
            r.process->kill();

        post ([this, problems] { if (onFinished) onFinished (problems); });
    }

    ScanCoordinator::Result ScanCoordinator::runOne (const PluginCatalog::WorkItem& item, ChildProcess& p,
                                                     const File& out, uint32 startMs)
    {
        Result r { item, {}, {}, {} };
        auto waves = item.isWaveShell();

        if (p.isRunning())
        {
            p.kill();
            auto mins = (int) ((Time::getMillisecondCounter() - startMs) / 60000);
            r.status = "timeout";
            r.message = "Scan didn't finish within " + String (jmax (1, mins)) + " min and was stopped. "
                      + (waves ? "Waves may be waiting on a licence dialog: open Waves Central, check activation, then rescan."
                               : "The plugin may be showing a dialog or waiting for activation. Rescan it after checking.");
            return r;
        }

        auto xml = XmlDocument::parse (out);

        if (xml == nullptr)
        {
            r.status = "crash";
            r.message = "The plugin crashed the scanner (exit code " + String ((int) p.getExitCode()) + "). "
                        "It's blacklisted so it can't affect your sessions. Update the plugin, then rescan it.";
            return r;
        }

        for (auto* e : xml->getChildWithTagNameIterator ("PLUGIN"))
        {
            PluginDescription d;
            if (d.loadFromXml (*e))
                r.found.add (d);
        }

        r.status = xml->getStringAttribute ("status");
        r.message = xml->getStringAttribute ("message");

        if (r.status == "empty" && waves)
        {
            // Waves leaves old shells behind after updates; an empty one is normal, not an error.
            // If *every* shell is empty, the browser's Waves line shows 0 plugins and says why.
            r.status = "ok";
            r.message = "No plugins in this WaveShell (normal for an older version Waves left behind).";
        }
        else if (r.status == "empty")
        {
            r.message = "No plugins found in this file. It may be damaged or use an unsupported format.";
        }

        return r;
    }
}
