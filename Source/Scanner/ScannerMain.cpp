// MixchiveScanner: runs in its own process. Mixchive launches one of these per
// job, so a plugin that crashes or hangs only ever kills this helper.
//
//   MixchiveScanner --scan <VST3|AudioUnit> <fileOrIdentifier> <out.xml>
//   MixchiveScanner --test <job.xml> <outDir>
//
// --test writes <outDir>/current.txt before each plugin and
// <outDir>/result_<index>.xml after it, so the parent knows which plugin was
// running if this process dies, and can resume with the next one.

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>
#include "Shared/PluginNaming.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#endif

using namespace juce;
namespace naming = mixchive::naming;

namespace
{
    AudioPluginFormat* findFormat (AudioPluginFormatManager& fm, const String& name)
    {
        for (auto* f : fm.getFormats())
            if (f->getName() == name)
                return f;

        return nullptr;
    }

    int runScan (const String& formatName, const String& fileOrId, const File& outFile)
    {
        AudioPluginFormatManager fm;
        fm.addDefaultFormats();

        XmlElement result ("SCAN_RESULT");
        result.setAttribute ("format", formatName);
        result.setAttribute ("id", fileOrId);

        auto* format = findFormat (fm, formatName);

        if (format == nullptr)
        {
            result.setAttribute ("status", "error");
            result.setAttribute ("message", "Unknown plugin format " + formatName);
            result.writeTo (outFile);
            return 2;
        }

        OwnedArray<PluginDescription> found;
        format->findAllTypesForFile (found, fileOrId);

        result.setAttribute ("status", found.isEmpty() ? "empty" : "ok");
        result.setAttribute ("count", found.size());

        for (auto* d : found)
            result.addChildElement (d->createXml().release());

        return result.writeTo (outFile) ? 0 : 3;
    }

    //==========================================================================
    struct Outcome
    {
        String status = "pass";  // pass | warn | fail | skip
        String note;
    };

    void worsen (Outcome& o, const String& status, const String& note)
    {
        auto rank = [] (const String& s) { return s == "fail" ? 3 : s == "warn" ? 2 : s == "pass" ? 1 : 0; };

        if (rank (status) > rank (o.status))
            o.status = status;

        if (note.isNotEmpty())
            o.note = o.note.isEmpty() ? note : o.note + " " + note;
    }

    struct Harness
    {
        Harness (AudioPluginInstance& p, double rate, int block)
            : plugin (p), blockSize (block)
        {
            plugin.enableAllBuses();
            plugin.setRateAndBufferSizeDetails (rate, block);
            plugin.prepareToPlay (rate, block);

            numIns  = plugin.getTotalNumInputChannels();
            numOuts = plugin.getTotalNumOutputChannels();
            mainIns = plugin.getMainBusNumInputChannels();
            mainOuts = plugin.getMainBusNumOutputChannels();
            buffer.setSize (jmax (1, jmax (numIns, numOuts)), block);
        }

        ~Harness() { plugin.releaseResources(); }

        // Feeds pink-ish noise at roughly -18 dBFS RMS into the main inputs.
        // Returns false if the output contained NaN or infinity.
        bool processBlock (double& outputSumSquares, int64& outputSamples)
        {
            buffer.clear();

            for (int ch = 0; ch < jmin (mainIns, 2); ++ch)
            {
                auto* d = buffer.getWritePointer (ch);
                for (int i = 0; i < blockSize; ++i)
                {
                    auto white = random.nextFloat() * 2.0f - 1.0f;
                    pinkState[ch] = 0.97f * pinkState[ch] + 0.03f * white;
                    d[i] = 0.18f * white + 0.9f * pinkState[ch];
                }
            }

            MidiBuffer midi;
            plugin.processBlock (buffer, midi);

            for (int ch = 0; ch < jmin (jmax (mainOuts, 1), buffer.getNumChannels()); ++ch)
            {
                auto* d = buffer.getReadPointer (ch);
                for (int i = 0; i < blockSize; ++i)
                {
                    if (! std::isfinite (d[i]))
                        return false;

                    outputSumSquares += (double) d[i] * d[i];
                }
                outputSamples += blockSize;
            }

            return true;
        }

        bool run (int numBlocks, double* rmsOut = nullptr)
        {
            double sum = 0; int64 n = 0;
            for (int b = 0; b < numBlocks; ++b)
                if (! processBlock (sum, n))
                    return false;

            if (rmsOut != nullptr)
                *rmsOut = n > 0 ? std::sqrt (sum / (double) n) : 0.0;

            return true;
        }

        AudioPluginInstance& plugin;
        int blockSize, numIns = 0, numOuts = 0, mainIns = 0, mainOuts = 0;
        AudioBuffer<float> buffer;
        Random random { 1234 };
        float pinkState[2] {};
    };

    // Real hosts keep their main thread running while audio plays. Many VST3/AU
    // plugins apply restored state and parameter changes there, a moment later.
    void settle (Harness& h, int rounds = 6)
    {
        for (int i = 0; i < rounds; ++i)
        {
            h.run (4);
            MessageManager::getInstance()->runDispatchLoopUntil (40);
        }
    }

    AudioProcessorParameter* pickTestParameter (AudioPluginInstance& p)
    {
        auto* bypass = p.getBypassParameter();

        for (auto* param : p.getParameters())
        {
            auto name = param->getName (64).toLowerCase();

            if (param == bypass || ! param->isAutomatable() || param->isMetaParameter()
                || name.contains ("bypass") || name.contains ("mute") || name.contains ("solo")
                || name.contains ("meter") || name.contains ("oversampl") || name.isEmpty())
                continue;

            return param;
        }

        return nullptr;
    }

    float tolerance (AudioProcessorParameter& p)
    {
        auto steps = p.getNumSteps();
        return (steps > 1 && steps < 1000) ? (1.0f / (float) (steps - 1)) + 0.01f : 0.01f;
    }

    std::unique_ptr<XmlElement> testOne (AudioPluginFormatManager& fm, const PluginDescription& desc,
                                         double rate, int block)
    {
        auto xml = std::make_unique<XmlElement> ("TEST_RESULT");
        xml->setAttribute ("uid", desc.createIdentifierString());
        xml->setAttribute ("name", desc.name);
        xml->setAttribute ("format", desc.pluginFormatName);
        xml->setAttribute ("rate", rate);

        Outcome load, process, state, automation;
        auto startMs = Time::getMillisecondCounterHiRes();

        String error;
        auto plugin = fm.createPluginInstance (desc, rate, block, error);
        xml->setAttribute ("loadMs", roundToInt (Time::getMillisecondCounterHiRes() - startMs));

        if (plugin == nullptr)
        {
            worsen (load, "fail", "Could not load: " + (error.isNotEmpty() ? error : String ("no reason given")) + "."
                                  + (naming::isWaves (desc) ? " Check this plugin is activated in Waves Central." : ""));
            xml->setAttribute ("load", load.status);
            xml->setAttribute ("loadNote", load.note);
            xml->setAttribute ("overall", "fail");
            return xml;
        }

        xml->setAttribute ("load", "pass");
        xml->setAttribute ("hasEditor", plugin->hasEditor());
        xml->setAttribute ("numParams", plugin->getParameters().size());

        {
            Harness h (*plugin, rate, block);
            xml->setAttribute ("ins", h.numIns);
            xml->setAttribute ("outs", h.numOuts);
            xml->setAttribute ("sidechainInputs", h.numIns - h.mainIns);

            // 1. Processing: 3 seconds of noise, output must be finite and not silent.
            double rms = 0;
            if (! h.run ((int) (rate * 3.0 / block), &rms))
                worsen (process, "fail", "Output contained NaN/inf values.");
            else if (rms < 1.0e-7)
                worsen (process, "warn", naming::isWaves (desc)
                    ? "Output is silent. The plugin may not be activated: open Waves Central and check its licence."
                    : "Output is silent with noise at the input. The plugin may need activating, or it may be a gate/analyser.");

            xml->setAttribute ("outputRmsDb", Decibels::gainToDecibels (rms, -200.0));
            xml->setAttribute ("latencySamples", plugin->getLatencySamples());

            // 2. Automation: move one parameter like a host automation lane would.
            auto* param = pickTestParameter (*plugin);

            if (param == nullptr)
            {
                worsen (automation, plugin->getParameters().isEmpty() ? "warn" : "warn",
                        "No automatable parameters exposed to the host.");
            }
            else
            {
                xml->setAttribute ("automationParam", param->getName (64));
                auto tol = tolerance (*param);

                for (auto target : { 0.25f, 0.75f })
                {
                    param->setValueNotifyingHost (target);
                    settle (h, 2);
                    auto got = param->getValue();

                    if (std::abs (got - target) > tol)
                        worsen (automation, "fail", "Set '" + param->getName (64) + "' to " + String (target, 2)
                                                     + " but it reads " + String (got, 3) + ".");
                }

                // Sweep it every block, like dense automation, and make sure audio stays sane.
                double unused = 0; int64 n = 0;
                for (int b = 0; b < 200; ++b)
                {
                    param->setValueNotifyingHost ((float) (b % 20) / 19.0f);
                    if (! h.processBlock (unused, n))
                    {
                        worsen (automation, "fail", "NaN/inf output while automating.");
                        break;
                    }
                }
            }

            // 3. State save/recall into a fresh instance.
            if (param != nullptr)
            {
                param->setValueNotifyingHost (0.37f);
                settle (h);
            }

            h.run ((int) (rate * 0.5 / block)); // let latency settle for plugins that report late
            xml->setAttribute ("latencySamples", plugin->getLatencySamples());

            MemoryBlock saved;
            plugin->getStateInformation (saved);
            xml->setAttribute ("stateBytes", (int) saved.getSize());

            Array<float> before;
            for (auto* p : plugin->getParameters())
                before.add (p->getValue());

            String error2;
            auto second = fm.createPluginInstance (desc, rate, block, error2);

            if (second == nullptr)
            {
                worsen (state, "fail", "Could not create a second instance to recall state into: " + error2);
            }
            else
            {
                Harness h2 (*second, rate, block);
                second->setStateInformation (saved.getData(), (int) saved.getSize());
                settle (h2, 10);

                auto& params2 = second->getParameters();
                int mismatches = 0;
                StringArray mismatchNames;

                for (int i = 0; i < jmin (before.size(), params2.size()); ++i)
                {
                    auto* p2 = params2[i];
                    if (! p2->isAutomatable())
                        continue;

                    if (std::abs (p2->getValue() - before[i]) > 0.001f)
                    {
                        ++mismatches;
                        if (mismatchNames.size() < 4)
                            mismatchNames.add (p2->getName (32));
                    }
                }

                if (params2.size() != before.size())
                    worsen (state, "warn", "Parameter count changed after recall (" + String (before.size())
                                             + " -> " + String (params2.size()) + ").");

                if (param != nullptr)
                {
                    auto idx = plugin->getParameters().indexOf (param);
                    if (isPositiveAndBelow (idx, params2.size())
                         && std::abs (params2[idx]->getValue() - param->getValue()) > tolerance (*param))
                        worsen (state, "fail", "Changed setting '" + param->getName (64) + "' was not recalled.");
                }

                MemoryBlock resaved;
                second->getStateInformation (resaved);
                xml->setAttribute ("stateIdenticalAfterRecall", resaved == saved);

                if (mismatches > 0)
                {
                    auto names = mismatchNames.joinIntoString (", ");

                    // Identical state data means the plugin restored exactly what was saved; a differing
                    // readout is then derived/display-only (e.g. delay time following the host tempo).
                    if (resaved == saved)
                        xml->setAttribute ("stateInfo", "State data identical after recall. Readout differs for: " + names
                                                        + " (derived value, e.g. follows tempo).");
                    else
                        worsen (state, "warn", String (mismatches) + " parameter(s) differ after recall: " + names + ".");
                }

                if (before.isEmpty() && resaved != saved)
                    worsen (state, "warn", "No parameters to verify, and state data differs after reload.");
            }
        }

        auto put = [&] (const char* key, const Outcome& o)
        {
            xml->setAttribute (key, o.status);
            xml->setAttribute (String (key) + "Note", o.note);
        };

        put ("process", process);
        put ("automation", automation);
        put ("state", state);

        Outcome overall;
        for (auto* o : { &process, &automation, &state })
            worsen (overall, o->status, {});

        xml->setAttribute ("overall", overall.status);
        return xml;
    }

    int runTests (const File& jobFile, const File& outDir)
    {
        auto job = XmlDocument::parse (jobFile);
        if (job == nullptr)
            return 2;

        AudioPluginFormatManager fm;
        fm.addDefaultFormats();

        auto rate  = job->getDoubleAttribute ("rate", 48000.0);
        auto block = job->getIntAttribute ("block", 512);
        auto start = job->getIntAttribute ("startIndex", 0);

        int index = 0;
        for (auto* e : job->getChildIterator())
        {
            if (index >= start)
            {
                PluginDescription desc;
                if (desc.loadFromXml (*e))
                {
                    outDir.getChildFile ("current.txt").replaceWithText (String (index));
                    auto result = testOne (fm, desc, rate, block);
                    result->setAttribute ("index", index);
                    result->writeTo (outDir.getChildFile ("result_" + String (index) + ".xml"));
                }
            }

            ++index;
        }

        outDir.getChildFile ("current.txt").deleteFile();
        outDir.getChildFile ("done.txt").replaceWithText ("done");
        return 0;
    }
}

//==============================================================================
class ScannerApp final : public JUCEApplication
{
public:
    const String getApplicationName() override       { return "MixchiveScanner"; }
    const String getApplicationVersion() override    { return "1.0"; }
    bool moreThanOneInstanceAllowed() override       { return true; }

    void initialise (const String&) override
    {
       #if JUCE_WINDOWS
        // A plugin with a missing part fails at once, instead of waiting behind a Windows error box.
        SetErrorMode (SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
       #endif
        MessageManager::callAsync ([this]
        {
            auto args = getCommandLineParameterArray();
            int rc = 1;

            if (args.size() >= 4 && args[0] == "--scan")
                rc = runScan (args[1], args[2], File (args[3]));
            else if (args.size() >= 3 && args[0] == "--test")
                rc = runTests (File (args[1]), File (args[2]));

            setApplicationReturnValue (rc);
            quit();
        });
    }

    void shutdown() override {}
    void anotherInstanceStarted (const String&) override {}
};

START_JUCE_APPLICATION (ScannerApp)
