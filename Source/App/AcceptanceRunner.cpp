#include "AcceptanceRunner.h"
#include "Shared/PluginNaming.h"

namespace mixchive
{
    using namespace juce;

    AcceptanceRunner::AcceptanceRunner (PluginCatalog& c) : Thread ("Mixchive acceptance"), catalog (c) {}

    AcceptanceRunner::~AcceptanceRunner()
    {
        alive->store (false);
        cancel();
    }

    void AcceptanceRunner::post (std::function<void()> fn)
    {
        MessageManager::callAsync ([a = alive, fn = std::move (fn)] { if (a->load()) fn(); });
    }

    void AcceptanceRunner::start (Array<PluginDescription> list, double sampleRate, int blockSize)
    {
        if (isThreadRunning() || list.isEmpty())
            return;

        plugins = std::move (list);
        rate = sampleRate;
        block = blockSize;
        startThread();
    }

    void AcceptanceRunner::run()
    {
        struct Worker
        {
            Array<PluginDescription> list;
            File dir, job;
            std::unique_ptr<ChildProcess> process;
            int nextIndex = 0;             // first index not yet finished
            String lastCurrent;
            uint32 currentSinceMs = 0;
            bool finished = false;
        };

        auto exe = paths::scannerExecutable();
        std::vector<Worker> workers ((size_t) jmin (maxParallel, plugins.size()));

        for (int i = 0; i < plugins.size(); ++i)
            workers[(size_t) (i % (int) workers.size())].list.add (plugins.getReference (i));

        const int total = plugins.size();
        int done = 0;

        auto failResult = [] (const PluginDescription& d, const String& why)
        {
            XmlElement x ("TEST_RESULT");
            x.setAttribute ("uid", d.createIdentifierString());
            x.setAttribute ("name", d.name);
            x.setAttribute ("format", d.pluginFormatName);
            x.setAttribute ("load", "fail");
            x.setAttribute ("loadNote", why);
            x.setAttribute ("overall", "fail");
            return x;
        };

        auto deliver = [&] (XmlElement result)
        {
            ++done;
            auto line = result.getStringAttribute ("name") + ": " + result.getStringAttribute ("overall").toUpperCase();
            post ([this, result, line, done, total]
            {
                catalog.setTestResult (result);
                if (onProgress) onProgress (line, done, total);
            });
        };

        auto launch = [&] (Worker& w)
        {
            if (w.nextIndex >= w.list.size()) { w.finished = true; return; }

            if (w.dir.isDirectory())
                w.dir.deleteRecursively();

            w.dir = paths::scratchDir().getChildFile ("acceptance_" + Uuid().toDashedString());
            w.dir.createDirectory();
            w.job = w.dir.getChildFile ("job.xml");

            XmlElement job ("ACCEPTANCE_JOB");
            job.setAttribute ("rate", rate);
            job.setAttribute ("block", block);
            job.setAttribute ("startIndex", w.nextIndex);
            for (auto& d : w.list)
                job.addChildElement (d.createXml().release());
            job.writeTo (w.job);

            w.process = std::make_unique<ChildProcess>();
            w.lastCurrent = {};
            w.currentSinceMs = Time::getMillisecondCounter();

            if (! w.process->start (StringArray { exe.getFullPathName(), "--test", w.job.getFullPathName(),
                                                   w.dir.getFullPathName() }, 0))
            {
                for (int i = w.nextIndex; i < w.list.size(); ++i)
                    deliver (failResult (w.list.getReference (i), "Could not start the scanner helper."));
                w.nextIndex = w.list.size();
                w.finished = true;
            }
        };

        // Collect any results written since we last looked.
        auto harvest = [&] (Worker& w)
        {
            while (w.nextIndex < w.list.size())
            {
                auto f = w.dir.getChildFile ("result_" + String (w.nextIndex) + ".xml");
                if (! f.existsAsFile())
                    break;

                if (auto xml = XmlDocument::parse (f))
                    deliver (*xml);
                else
                    break; // still being written

                ++w.nextIndex;
            }
        };

        for (auto& w : workers)
            launch (w);

        while (! threadShouldExit())
        {
            bool anyActive = false;

            for (auto& w : workers)
            {
                if (w.finished)
                    continue;

                anyActive = true;
                harvest (w);

                auto current = w.dir.getChildFile ("current.txt").loadFileAsString().trim();
                if (current != w.lastCurrent)
                {
                    w.lastCurrent = current;
                    w.currentSinceMs = Time::getMillisecondCounter();

                    if (current.isNotEmpty())
                    {
                        auto name = w.list[current.getIntValue()].name;
                        post ([this, name, done, total] { if (onProgress) onProgress ("Testing " + name, done, total); });
                    }
                }

                auto running = w.process->isRunning();
                auto stuck = running && (int) (Time::getMillisecondCounter() - w.currentSinceMs) > perPluginTimeoutMs;

                if (running && ! stuck)
                    continue;

                if (stuck)
                    w.process->kill();

                harvest (w);

                if (w.nextIndex < w.list.size())
                {
                    // The helper died or hung on list[nextIndex]. Record that and carry on after it.
                    auto& d = w.list.getReference (w.nextIndex);
                    auto why = stuck ? String ("Hung for over ") + String (perPluginTimeoutMs / 1000) + " s. "
                                     : String ("Crashed the test helper. ");
                    if (naming::isWaves (d))
                        why << "Waves plugins often hang like this when they aren't activated: check Waves Central.";
                    else
                        why << "If it does this in sessions too, block it in the Plugins tab.";

                    deliver (failResult (d, why));
                    ++w.nextIndex;
                    launch (w);
                }
                else
                {
                    w.finished = true;
                }
            }

            if (! anyActive)
                break;

            wait (100);
        }

        for (auto& w : workers)
        {
            if (w.process != nullptr && w.process->isRunning())
                w.process->kill();

            w.dir.deleteRecursively();
        }

        post ([this]
        {
            catalog.save();
            if (onFinished) onFinished();
        });
    }
}
