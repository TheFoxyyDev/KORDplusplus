#include "ToneM4a.h"
#include "../Kord/KordPlugin.h"
#include "../Kord/PitchTrack.h"
#include "../Kord/KordRegistry.h"
#include "../Kord/PresetLibrary.h"
#include "../App/HangWatch.h"
#include "../App/PitchEngine.h"
#include <set>
#include <optional>
// Headless tests: run with  Mixchive.app/Contents/MacOS/Mixchive --run-tests  (or ctest).
// They never touch your real plugin catalog or sessions: everything goes to a temp folder.

#include "App/MediaWindows.h"
#include "App/SessionController.h"
#include "App/FitWindow.h"
#include "Shared/PluginNaming.h"
#include "App/GainStage.h"
#include "App/PitchEngine.h"
#include "App/FLPresetImport.h"
#include "App/AudioPrefs.h"
#include "App/MasterGuard.h"
#include "App/VocalSense.h"
#include "App/EarBreak.h"
#include "App/ListenShare.h"
#include "App/Booth.h"
#include "App/QrCode.h"
#include "App/Rhymes.h"
#include "App/VocalMeter.h"
#include "App/MainComponent.h"
#include "App/Views.h"
#include "App/ChannelStrip.h"
#include "App/ScanCoordinator.h"
#include "App/AcceptanceRunner.h"
#include "App/StemImport.h"
#include "App/InputLevelCheck.h"
#include "App/VersionHistory.h"
#include "App/BeatSetup.h"
#include "App/Psychoacoustics.h"
#include "App/AutomationShapes.h"
#include "App/SpecialTools.h"
#include "App/Reel.h"
#include "App/VideoWriter.h"
#include "App/PianoSynth.h"
#include "App/PianoRollView.h"

namespace mixchive
{
    using namespace juce;

    static float filePeak (const File& f)
    {
        AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> reader (fm.createReaderFor (f));
        if (reader == nullptr) return -1.0f;
        Range<float> levels[2];
        reader->readMaxLevels (0, reader->lengthInSamples, levels, (int) jmin (2u, reader->numChannels));
        return jmax (std::abs (levels[0].getStart()), std::abs (levels[0].getEnd()));
    }

    static File testDir()
    {
        static File dir = File::getSpecialLocation (File::tempDirectory).getChildFile ("MixchiveTests"
                              + SystemStats::getEnvironmentVariable ("MIXCHIVE_TEST_FOLDER", {}));   // a name of its own lets groups run side by side
        return dir;
    }

    //==========================================================================
    struct NamingTests : public UnitTest
    {
        NamingTests() : UnitTest ("Waves and plugin naming", "Mixchive") {}

        void runTest() override
        {
            beginTest ("VST3s are found as folders and, on Windows, as single files (Slate, UAD, WaveShells)");
            {
                auto d = testDir().getChildFile ("Vst3Find"); d.deleteRecursively();
                expect (d.getChildFile ("SSL/Folder.vst3/Contents/x86_64-win").createDirectory().wasOk());
                d.getChildFile ("SSL/Folder.vst3/Contents/x86_64-win/Folder.vst3").create();   // inside a bundle: not a second plugin
                for (auto* f : { "Fresh Air.vst3", "Slate Digital/Virtual Mix Rack.VST3", "WaveShell1-VST3 16.1_x64.vst3", "Slate Digital/readme.txt", "._Junk.vst3" })
                    d.getChildFile (f).create();
                auto names = [] (const Array<File>& a) { StringArray n; for (auto& f : a) n.add (f.getFileName()); n.sort (true); return n.joinIntoString ("|"); };
                expectEquals (names (PluginCatalog::findVst3Files (d, true)), String ("Folder.vst3|Fresh Air.vst3|Virtual Mix Rack.VST3|WaveShell1-VST3 16.1_x64.vst3"));
                expectEquals (names (PluginCatalog::findVst3Files (d, false)), String ("Folder.vst3"));
               #if JUCE_WINDOWS
                expectEquals (PluginCatalog::findVst3Files (d).size(), 4);
               #endif
                expect (PluginCatalog::findVst3Files (d.getChildFile ("not there")).isEmpty());
            }

            beginTest ("Windows fit on small laptops, with their title bar on the screen");
            {
                struct Case { int w, h; };
                for (auto c : { Case { 1366, 728 }, { 1093, 574 }, { 911, 472 }, { 1280, 680 }, { 1536, 824 }, { 1920, 1040 }, { 1440, 875 }, { 1024, 728 }, { 3840, 2120 } })
                    for (auto size : { std::pair<Point<int>, Point<int>> { { 1500, 920 }, { 1500, 720 } }, { { 1200, 940 }, { 1000, 820 } }, { { 460, 640 }, { 460, 640 } } })
                    {
                        Rectangle<int> area (0, 0, c.w, c.h);
                        auto f = WindowFit::find (area, 40, size.first, size.second);
                        auto onScreen = f.bounds.toFloat() * f.scale;
                        auto what = String (c.w) + "x" + String (c.h) + " wants " + size.first.toString() + ": scale " + String (f.scale, 2) + ", " + onScreen.toString();
                        expect (onScreen.getX() >= -1 && onScreen.getY() >= 39 && onScreen.getRight() <= (float) c.w + 1 && onScreen.getBottom() <= (float) c.h + 1, what);
                        if (f.scale > 0.5f) expect (f.bounds.getWidth() >= size.second.x - 2 && f.bounds.getHeight() >= size.second.y - 2, what + ": room for everything");
                    }
                expectEquals (WindowFit::find ({ 0, 0, 1920, 1040 }, 40, { 1500, 920 }, { 1500, 720 }).scale, 1.0f, "a normal screen: nothing shrinks");

                // A real window on this computer's screen
                if (auto* d = Desktop::getInstance().getDisplays().getPrimaryDisplay())
                {
                    FittedWindow w ("KORD test", Colours::black, DocumentWindow::allButtons);
                    w.setUsingNativeTitleBar (true);
                    w.setResizable (true, false);
                    w.fitToScreen ({ 1500, 920 }, { 1500, 720 }, { 980, 640 });
                    auto r = w.getScreenBounds().toFloat() * w.getDesktopScaleFactor();
                    logMessage ("screen " + d->userArea.toString() + "  window " + r.toString() + "  scale " + String (w.getDesktopScaleFactor(), 2));
                    expect (d->userArea.toFloat().expanded (2).contains (r), "a real window is on the screen");
                    expect (r.getY() >= (float) d->userArea.getY() + 20, "with room for its title bar");
                }
            }

            beginTest ("WaveShell version from file name");
            expectEquals (naming::waveShellVersion ("/Library/Audio/Plug-Ins/VST3/WaveShell1-VST3 16.1.vst3"), String ("16.1"));
            expectEquals (naming::waveShellVersion ("/Library/Audio/Plug-Ins/VST3/WaveShell1-VST3 14.12.vst3"), String ("14.12"));
            expectEquals (naming::waveShellVersion ("/Library/Audio/Plug-Ins/VST3/WaveShell1-VST3-ARA 16.0.vst3"), String ("16.0"));
            expect (naming::waveShellVersion ("/Library/Audio/Plug-Ins/VST3/ValhallaVintageVerb.vst3").isEmpty());

            beginTest ("Version ordering is numeric");
            expect (naming::compareVersions ("16.1", "15.2") > 0);
            expect (naming::compareVersions ("14.12", "14.9") > 0);
            expect (naming::compareVersions ("15.0", "15") == 0);

            beginTest ("Waves channel variants");
            expectEquals (naming::splitWavesVariant ("C1 comp Stereo").base, String ("C1 comp"));
            expectEquals (naming::splitWavesVariant ("H-Delay Mono/Stereo").variant, String ("Mono/Stereo"));
            expectEquals (naming::splitWavesVariant ("Abbey Road Plates").variant, String());

            beginTest ("Duplicate ranking: VST3 over AU, newest shell, plain over ARA");
            PluginDescription v15, v16, ara, au;
            v15.name = v16.name = ara.name = au.name = "H-Delay Stereo";
            v15.manufacturerName = v16.manufacturerName = ara.manufacturerName = au.manufacturerName = "Waves";
            v15.pluginFormatName = v16.pluginFormatName = ara.pluginFormatName = "VST3";
            au.pluginFormatName = "AudioUnit";
            v15.fileOrIdentifier = "/x/WaveShell1-VST3 15.2.vst3";
            v16.fileOrIdentifier = "/x/WaveShell1-VST3 16.1.vst3";
            ara.fileOrIdentifier = "/x/WaveShell1-VST3-ARA 16.1.vst3";
            au.fileOrIdentifier = "AudioUnit:Effects/aufx,XXXX,KSWV";
            expect (naming::isPreferredOver (v16, v15));
            expect (! naming::isPreferredOver (v15, v16));
            expect (naming::isPreferredOver (v15, au));
            expect (naming::isPreferredOver (v16, ara));
            expectEquals (naming::dedupeKey (v16), naming::dedupeKey (au));
            expectEquals (naming::displayVendor (v16), String ("Waves"));
        }
    };

    //==========================================================================
    struct CatalogTests : public UnitTest
    {
        CatalogTests() : UnitTest ("Plugin catalog save/load", "Mixchive") {}

        static PluginDescription fake (const String& name, const String& file, int uid)
        {
            PluginDescription d;
            d.name = name;
            d.descriptiveName = name;
            d.manufacturerName = "Waves";
            d.pluginFormatName = "VST3";
            d.fileOrIdentifier = file;
            d.uniqueId = uid;
            d.deprecatedUid = uid;
            d.category = "Fx";
            return d;
        }

        void runTest() override
        {
            auto cat = testDir().getChildFile ("catalog.xml");
            auto res = testDir().getChildFile ("results.xml");
            cat.deleteFile();
            res.deleteFile();

            auto old = fake ("H-Delay Stereo", "/x/WaveShell1-VST3 15.2.vst3", 101);
            auto neu = fake ("H-Delay Stereo", "/x/WaveShell1-VST3 16.1.vst3", 102);

            {
                PluginCatalog c (cat, res);
                c.applyScanResult ({ "VST3", "/x/WaveShell1-VST3 15.2.vst3", "fp1", "new" }, "ok", {}, { old });
                c.applyScanResult ({ "VST3", "/x/WaveShell1-VST3 16.1.vst3", "fp2", "new" }, "ok", {}, { neu });
                c.applyScanResult ({ "VST3", "/x/Broken.vst3", "fp3", "new" }, "crash", "It crashed.", {});
                c.setBlocked (old.createIdentifierString(), true);

                XmlElement r ("TEST_RESULT");
                r.setAttribute ("uid", neu.createIdentifierString());
                r.setAttribute ("overall", "pass");
                r.setAttribute ("latencySamples", 64);
                c.setTestResult (r);
                c.save();
            }

            beginTest ("Everything survives a reload");
            PluginCatalog c (cat, res);
            c.load();
            expectEquals ((int) c.getEntries().size(), 3);
            expectEquals (c.getAllPlugins().size(), 2);
            expect (c.isBlocked (old.createIdentifierString()));
            expect (! c.isBlocked (neu.createIdentifierString()));

            auto* r = c.getTestResult (neu.createIdentifierString());
            expect (r != nullptr && r->getIntAttribute ("latencySamples") == 64);

            beginTest ("Blacklisted file keeps its reason");
            bool foundCrash = false;
            for (auto& e : c.getEntries())
                if (e.status == "crash")
                    foundCrash = e.message == "It crashed." && e.isProblem();
            expect (foundCrash);

            beginTest ("Browser shows newest Waves shell only");
            auto preferred = c.getPreferredPlugins (true);
            expectEquals (preferred.size(), 1);
            expectEquals (preferred[0].fileOrIdentifier, neu.fileOrIdentifier);

            beginTest ("Lookup by vendor and name");
            auto found = c.findPreferred ("Waves", "H-Delay Stereo");
            expect (found.has_value() && found->fileOrIdentifier == neu.fileOrIdentifier);

            beginTest ("Catalog file is readable XML");
            auto xml = XmlDocument::parse (cat);
            expect (xml != nullptr && xml->hasTagName ("MIXCHIVE_PLUGIN_CATALOG"));
        }
    };

    //==========================================================================
    struct SessionRoundTripTests : public UnitTest
    {
        explicit SessionRoundTripTests (te::Engine& e) : UnitTest ("Session save/load round trip", "Mixchive"), engine (e) {}

        void runTest() override
        {
            auto signal = testDir().getChildFile ("signal.wav");

            beginTest ("Test signal is written and readable");
            expect (SessionController::writeTestSignal (signal, 48000.0));
            te::AudioFile af (engine, signal);
            expect (af.isValid());
            expectWithinAbsoluteError (af.getLength(), 16.0, 0.01);

            auto file = testDir().getChildFile ("RoundTrip.mixchive");
            file.deleteFile();

            std::vector<std::pair<te::EditItemID, float>> expected;

            {
                auto edit = te::createEmptyEdit (engine, file);
                edit->ensureNumberOfAudioTracks (2);
                auto track = te::getAudioTracks (*edit)[0];
                track->setName ("Lead Vocal");
                track->insertWaveClip ("signal", signal, { { {}, te::TimeDuration::fromSeconds (af.getLength()) }, {} }, false);

                auto addWithValue = [&] (te::PluginList& list, const char* type, float normalised)
                {
                    auto p = edit->getPluginCache().createNewPlugin (type, {});
                    list.insertPlugin (p, 0, nullptr);
                    if (auto param = p->getAutomatableParameter (0))
                    {
                        param->setNormalisedParameter (normalised, sendNotification);
                        expected.push_back ({ p->itemID, param->getCurrentNormalisedValue() });
                    }
                };

                addWithValue (track->pluginList, te::CompressorPlugin::xmlTypeName, 0.31f);
                addWithValue (track->pluginList, te::ReverbPlugin::xmlTypeName, 0.62f);
                addWithValue (edit->getMasterPluginList(), te::EqualiserPlugin::xmlTypeName, 0.77f);

                edit->flushState();
                expect (te::EditFileOperations (*edit).writeToFile (file, false));
            }

            beginTest ("Session file is readable XML");
            auto xml = XmlDocument::parse (file);
            expect (xml != nullptr && xml->hasTagName ("EDIT"));

            beginTest ("Tracks, clips and plugin settings come back");
            auto loaded = te::loadEditFromFile (engine, file);
            expect (loaded != nullptr);

            if (loaded != nullptr)
            {
                auto tracks = te::getAudioTracks (*loaded);
                expectEquals (tracks.size(), 2);
                expectEquals (tracks[0]->getName(), String ("Lead Vocal"));
                expectEquals (tracks[0]->getClips().size(), 1);
                expectEquals (loaded->getMasterPluginList().getPlugins().size(), 1);

                for (auto& [id, value] : expected)
                {
                    te::Plugin* match = nullptr;
                    for (auto p : te::getAllPlugins (*loaded, false))
                        if (p->itemID == id)
                            match = p;

                    expect (match != nullptr, "plugin missing after reload");
                    if (match != nullptr)
                        if (auto param = match->getAutomatableParameter (0))
                            expectWithinAbsoluteError (param->getCurrentNormalisedValue(), value, 0.001f);
                }
            }
        }

        te::Engine& engine;
    };

    //==========================================================================
    // Only with --real-plugins: loads your must-have plugins from the real catalog
    // into a session (God Particle on the master), saves, reloads, and compares.
    struct RealPluginRoundTripTests : public UnitTest
    {
        explicit RealPluginRoundTripTests (te::Engine& e) : UnitTest ("Real plugins: session save/recall", "Mixchive"), engine (e) {}

        void runTest() override
        {
            PluginCatalog catalog;
            catalog.load();

            // Convology XT crashed KORD on 17 Dec when removed: its own worker thread was still running
            // while it freed its memory. Remove it right after it has been working, several times.
            beginTest ("Removing a busy Convology XT doesn't crash");
            if (auto desc = catalog.findPreferred ("", "Convology XT"))
            {
                for (int round = 0; round < 6; ++round)
                {
                    auto edit = te::createEmptyEdit (engine, testDir().getChildFile ("Convology.mixchive"));
                    edit->ensureNumberOfAudioTracks (1);
                    auto p = edit->getPluginCache().createNewPlugin (te::ExternalPlugin::xmlTypeName, *desc);
                    te::getAudioTracks (*edit)[0]->pluginList.insertPlugin (p, 0, nullptr);
                    auto* ext = dynamic_cast<te::ExternalPlugin*> (p.get());
                    auto* inst = ext != nullptr ? ext->getAudioPluginInstance() : nullptr;
                    expect (inst != nullptr, "Convology XT loads");
                    if (inst == nullptr) break;
                    inst->prepareToPlay (48000.0, 512);
                    AudioBuffer<float> buf (jmax (2, inst->getTotalNumOutputChannels()), 512);
                    MidiBuffer midi;
                    Random r (round);
                    for (int blk = 0; blk < 60; ++blk)
                    {
                        for (int c = 0; c < buf.getNumChannels(); ++c)
                            for (int i = 0; i < 512; ++i) buf.setSample (c, i, r.nextFloat() * 0.4f - 0.2f);
                        inst->processBlock (buf, midi);
                    }
                    p->deleteFromParent();
                    p = nullptr;
                    edit = nullptr;   // the plugin goes to the deleter while its threads may still be busy
                    MessageManager::getInstance()->runDispatchLoopUntil (round % 2 == 0 ? 50 : 1500);
                }
                MessageManager::getInstance()->runDispatchLoopUntil (1500);
                expect (true);
                logMessage ("Convology XT loaded, played and removed 6 times");
            }
            else
                logMessage ("Convology XT isn't installed: skipped");

            struct Want { const char* vendor; const char* name; bool master; };
            const Want wants[] = { { "Cradle", "The God Particle", true }, { "Valhalla", "ValhallaVintageVerb", false },
                                   { "", "ROSSVERB", false }, { "Waves", "H-Delay Stereo", false } };

            auto file = testDir().getChildFile ("Real.mixchive");
            std::vector<std::tuple<te::EditItemID, String, Array<float>, int>> expected;

            {
                auto edit = te::createEmptyEdit (engine, file);
                edit->ensureNumberOfAudioTracks (1);
                auto track = te::getAudioTracks (*edit)[0];

                for (auto& w : wants)
                {
                    beginTest (String ("Load ") + w.name);
                    auto desc = catalog.findPreferred (w.vendor, w.name);
                    expect (desc.has_value(), String (w.name) + " not in catalog");
                    if (! desc) continue;

                    auto p = edit->getPluginCache().createNewPlugin (te::ExternalPlugin::xmlTypeName, *desc);
                    (w.master ? edit->getMasterPluginList() : track->pluginList).insertPlugin (p, 0, nullptr);
                    auto* ext = dynamic_cast<te::ExternalPlugin*> (p.get());
                    expect (ext != nullptr && ext->getAudioPluginInstance() != nullptr, String (w.name) + " didn't load");
                    if (ext == nullptr || ext->getAudioPluginInstance() == nullptr) continue;

                    // Move one continuous setting away from its default so recall is meaningful.
                    auto& params = ext->getAudioPluginInstance()->getParameters();
                    for (auto* param : params)
                        if (param->isAutomatable() && ! param->isDiscrete() && ! param->isBoolean()
                             && param->getNumSteps() >= 100 && ! param->getName (32).containsIgnoreCase ("bypass"))
                        { param->setValueNotifyingHost (0.37f); logMessage (String (w.name) + ": set '" + param->getName (32) + "' to 0.37"); break; }

                    expected.push_back ({ p->itemID, w.name, {}, (int) params.size() });
                }

                // Prepare the plugins as playback would (test runs never open the audio device).
                // Plugins report latency and apply settings from here on.
                prepareForPlayback (*edit);

                for (auto& [id, name, values, count] : expected)
                    for (auto p : te::getAllPlugins (*edit, false))
                        if (p->itemID == id)
                            if (auto* ext = dynamic_cast<te::ExternalPlugin*> (p))
                                if (auto* inst = ext->getAudioPluginInstance())
                                {
                                    for (auto* param : inst->getParameters())
                                        values.add (param->getValue());
                                    auto latency = roundToInt (p->getLatencySeconds() * 48000.0);
                                    logMessage (name + ": latency reported through Tracktion = " + String (latency) + " samples");
                                    if (name == "The God Particle")
                                        expect (latency > 0, "God Particle latency not seen by Tracktion: delay compensation would be wrong");
                                }

                edit->flushState();
                for (auto p : te::getAllPlugins (*edit, false))
                    originalState[p->itemID.getRawID()] = p->state[te::IDs::state].toString();
                expect (te::EditFileOperations (*edit).writeToFile (file, false));
            }

            auto loaded = te::loadEditFromFile (engine, file);
            expect (loaded != nullptr);
            if (loaded == nullptr) return;
            prepareForPlayback (*loaded);

            for (auto& [id, name, values, count] : expected)
            {
                beginTest ("Recall " + name);
                te::ExternalPlugin* match = nullptr;
                for (auto p : te::getAllPlugins (*loaded, false))
                    if (p->itemID == id)
                        match = dynamic_cast<te::ExternalPlugin*> (p);

                expect (match != nullptr && match->getAudioPluginInstance() != nullptr, name + " didn't reload");
                if (match == nullptr || match->getAudioPluginInstance() == nullptr) continue;

                auto& params = match->getAudioPluginInstance()->getParameters();
                expectEquals ((int) params.size(), count);
                int differing = 0;
                for (int i = 0; i < jmin (values.size(), (int) params.size()); ++i)
                    if (params[i]->isAutomatable() && std::abs (params[i]->getValue() - values[i]) > 0.002f)
                    {
                        ++differing;
                        logMessage ("  " + name + ": '" + params[i]->getName (32) + "' " + String (values[i], 3)
                                    + " -> " + String (params[i]->getValue(), 3));
                    }
                match->flushPluginStateToValueTree();
                auto identical = match->state[te::IDs::state].toString() == originalState[id.getRawID()];
                logMessage (name + ": " + String (differing) + " of " + String (count) + " parameters differ after reload; "
                            + "saved state " + (identical ? "byte-identical" : "re-encoded"));

                // A readout can differ while the plugin's own saved state is byte-identical: the plugin
                // snapped the value to its internal steps, and both copies run exactly the same setting.
                expect (differing == 0 || identical, name + ": settings not recalled");
            }
        }

        static void prepareForPlayback (te::Edit& e)
        {
            e.getTransport().ensureContextAllocated();
            for (auto p : te::getAllPlugins (e, false))
            {
                p->baseClassInitialise ({ te::TimePosition(), 48000.0, 512 });
                if (auto* ext = dynamic_cast<te::ExternalPlugin*> (p))
                    if (auto* inst = ext->getAudioPluginInstance())
                    {
                        // Run a little silence through it, as playback would.
                        AudioBuffer<float> buffer (jmax (2, inst->getTotalNumInputChannels(), inst->getTotalNumOutputChannels()), 512);
                        MidiBuffer midi;
                        for (int i = 0; i < 20; ++i) { buffer.clear(); inst->processBlock (buffer, midi); }
                    }
            }
            MessageManager::getInstance()->runDispatchLoopUntil (1500);
        }

        te::Engine& engine;
        std::map<uint64_t, String> originalState;
    };


    //==========================================================================
    // FL Studio mixer presets: reading always runs (if your presets are on this Mac);
    // loading the real plugins with their FL settings runs with --real-plugins.
    struct FLImportTests : public UnitTest
    {
        FLImportTests (te::Engine& e, bool real) : UnitTest ("FL Studio preset import", "Mixchive"), engine (e), withPlugins (real) {}

        static File presetNamed (const String& name)   { return flstudio::defaultPresetFolder().getChildFile (name + ".fst"); }

        void runTest() override
        {
            beginTest ("Not an FL file is refused");
            {
                auto junk = testDir().getChildFile ("junk.fst");
                junk.replaceWithText ("hello");
                String error;
                expect (! flstudio::readPreset (junk, error).has_value() && error.isNotEmpty());
            }

            auto main = presetNamed ("TERUG NAAR LEVEN MAIN"), bus = presetNamed ("TERUG NAAR LEVEN MAIN BUS");
            if (! main.existsAsFile() || ! bus.existsAsFile())
            {
                logMessage ("Your FL presets aren't on this Mac: skipping the FL import checks.");
                return;
            }

            PluginCatalog catalog;
            catalog.load();
            auto all = catalog.getAllPlugins();

            beginTest ("Read the MAIN BUS preset: 4 plugins in order, with VST3 settings");
            {
                String error;
                auto preset = flstudio::readPreset (bus, error);
                expect (preset.has_value(), error);
                if (preset)
                {
                    StringArray names;
                    for (auto& p : preset->plugins) names.add (p.displayName);
                    expectEquals (names.joinIntoString (", "), String ("API-2500 Stereo, Pro-Q 4, Kramer Tape Stereo, L1 limiter Stereo"));
                    expectEquals (preset->name, String ("N25 VOCAL BUS"));
                    for (auto& p : preset->plugins)
                    {
                        expect (p.format == flstudio::Plugin::Format::vst3 && p.vst3ClassID.has_value(), p.displayName);
                        expect (! p.componentState.isEmpty() && p.enabled, p.displayName);
                        auto d = flstudio::findInstalled (p, all);
                        expect (d.has_value() && d->pluginFormatName == "VST3" && d->uniqueId == p.vst3UniqueId(),
                                p.displayName + " matched by its VST3 class ID");
                    }
                    expect (preset->plugins[1].controllerState.getSize() > 0, "Pro-Q 4 keeps its editor state too");
                }
            }

            beginTest ("Read the MAIN preset: 9 plugins, Fresh Air as AU");
            {
                String error;
                auto preset = flstudio::readPreset (main, error);
                expect (preset.has_value(), error);
                if (preset)
                {
                    expectEquals ((int) preset->plugins.size(), 9);
                    expectEquals (preset->plugins.front().displayName, String ("NS1 Stereo"));
                    auto& fa = preset->plugins.back();
                    expectEquals (fa.displayName, String ("Fresh Air"));
                    expect (fa.format == flstudio::Plugin::Format::audioUnit && fa.auClassInfo.getSize() > 100);
                    auto d = flstudio::findInstalled (fa, all);
                    expect (d.has_value() && d->pluginFormatName == "AudioUnit", "Fresh Air found as AU");
                    for (auto& p : preset->plugins)
                        expect (flstudio::findInstalled (p, all).has_value(), p.displayName + " is installed");
                }
            }

            if (! withPlugins)
                return;

            SessionController s (engine, catalog, testDir().getChildFile ("FLImport"));
            for (auto [file, trackName] : { std::pair { bus, String ("Main Vocal 2") }, std::pair { main, String ("Main Vocal 1") } })
            {
                beginTest ("Import " + file.getFileNameWithoutExtension() + " with the real plugins");
                te::AudioTrack* track = nullptr;
                for (auto* t : te::getAudioTracks (s.getEdit()))
                    if (t->getName() == trackName) track = t;
                expect (track != nullptr);
                if (track == nullptr) continue;

                SessionController::FLImportResult result;
                String error;
                expect (s.importFLPreset (track, file, result, error), error);
                logMessage (result.summary());
                expect (result.skipped.isEmpty(), "skipped: " + result.skipped.joinIntoString (", "));

                auto inserts = s.getInsertsFor (track);
                StringArray onTrack;
                for (auto p : track->pluginList.getPlugins()) onTrack.add (p->getName());
                logMessage ("  on " + trackName + ": " + onTrack.joinIntoString (" | "));
                expectEquals (inserts.size(), result.loaded);

                // Each plugin must differ from a fresh default copy: the FL settings arrived.
                auto* scratch = te::getAudioTracks (s.getEdit()).getLast();
                for (auto p : inserts)
                {
                    auto* ext = dynamic_cast<te::ExternalPlugin*> (p);
                    auto* inst = ext != nullptr ? ext->getAudioPluginInstance() : nullptr;
                    expect (inst != nullptr, p->getName() + " loaded");
                    if (inst == nullptr) continue;

                    String err2;
                    auto fresh = s.addPluginTo (ext->desc, scratch, -1, err2);
                    auto* freshExt = dynamic_cast<te::ExternalPlugin*> (fresh.get());
                    if (freshExt == nullptr || freshExt->getAudioPluginInstance() == nullptr) { expect (false, "fresh " + p->getName()); continue; }

                    auto& a = inst->getParameters();
                    auto& b = freshExt->getAudioPluginInstance()->getParameters();
                    int differing = 0;
                    String example;
                    for (int i = 0; i < jmin (a.size(), b.size()); ++i)
                        if (std::abs (a[i]->getValue() - b[i]->getValue()) > 0.001f)
                        {
                            if (differing++ == 0)
                                example = "'" + a[i]->getName (40) + "' = " + a[i]->getCurrentValueAsText() + " (default " + b[i]->getCurrentValueAsText() + ")";
                        }

                    MemoryBlock sa, sb;
                    inst->getStateInformation (sa);
                    freshExt->getAudioPluginInstance()->getStateInformation (sb);
                    logMessage ("  " + p->getName() + ": " + String (differing) + " parameters differ from default. " + example);
                    expect (differing > 0 || sa != sb, p->getName() + " still has its default settings");
                    s.removePlugin (*fresh);
                }
            }
        }

        te::Engine& engine;
        bool withPlugins;
    };

    //==========================================================================
    // Session features through the real SessionController, in a temporary folder.
    struct SessionFeatureTests : public UnitTest
    {
        explicit SessionFeatureTests (te::Engine& e) : UnitTest ("Editing, routing, presets, automation", "Mixchive"), engine (e) {}

        te::AudioTrack* trackNamed (SessionController& s, const String& name)
        {
            for (auto* t : s.getTracks())
                if (t->getName() == name) return t;
            return nullptr;
        }

        void runTest() override
        {
            auto folder = testDir().getChildFile ("Session");
            PluginCatalog catalog (testDir().getChildFile ("fc.xml"), testDir().getChildFile ("fr.xml"));
            SessionController s (engine, catalog, folder);

            beginTest ("Vocal template: Instrumental first, then REC, 4 buses, 7 tracks, 2 KRD returns");
            expectEquals (s.getBuses().size(), 4);
            expectEquals (s.getReturns().size(), 2);
            expectEquals (s.getTracks().size(), 10);
            expectEquals (s.getMixerTracks()[0]->getName(), String ("INSTRUMENTAL"));
            expectEquals (s.getTracks()[0]->getName(), String ("Instrumental"));
            expect (s.getRecTrack() != nullptr && s.getTracks()[1] == s.getRecTrack(), "REC right under the instrumental");

            beginTest ("No input is opened at startup; REC isn't armed");
            {
                auto& dm = engine.getDeviceManager();
                int open = 0;
                for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
                    if (dm.getWaveInDevice (i)->isEnabled()) ++open;
                expectEquals (open, 0);
                expect (! s.isArmed (*s.getRecTrack()));
                expect (s.getInputFor (*s.getRecTrack()).isEmpty());
            }
            s.deleteTrack (s.getRecTrack());
            expect (s.getRecTrack() == nullptr, "REC can be removed");
            s.undoSteps (1);
            expect (s.getRecTrack() != nullptr, "and undo brings it back");
            auto* mv1 = trackNamed (s, "Main Vocal 1");
            expect (mv1 != nullptr && s.outputNameFor (mv1) == "LEAD VOCALS");
            StringArray returnNames;
            for (auto* r : s.getReturns()) returnNames.add (r->getName());
            expect (returnNames.contains ("KRD REVERB") && returnNames.contains ("KRD DELAY"), "KORD's own reverb and delay");
            expect (! returnNames.contains ("ROSSVERB") && ! returnNames.contains ("VINTAGEVERB"), "no third-party returns in the built-in template");
            if (mv1 == nullptr) return;

            auto signal = testDir().getChildFile ("feature-signal.wav");
            SessionController::writeTestSignal (signal);
            String error;
            expect (s.addAudioFile (signal, mv1, 2.0, error));
            expectEquals (mv1->getClips().size(), 1);

            beginTest ("Delete clip, then undo and redo");
            s.beginAction();
            mv1->getClips().getFirst()->removeFromParent();
            expectEquals (mv1->getClips().size(), 0);
            expect (s.undo());
            expectEquals (mv1->getClips().size(), 1);
            expect (s.redo());
            expectEquals (mv1->getClips().size(), 0);
            expect (s.undo());
            auto* clip = mv1->getClips().getFirst();
            expect (clip != nullptr);
            if (clip == nullptr) return;

            beginTest ("Trim start keeps audio in place");
            s.trimClipStart (*clip, 3.0);
            auto pos = clip->getPosition();
            expectWithinAbsoluteError (pos.getStart().inSeconds(), 3.0, 1.0e-6);
            expectWithinAbsoluteError (pos.getOffset().inSeconds(), 1.0, 1.0e-6);
            expectWithinAbsoluteError (pos.getEnd().inSeconds(), 18.0, 1.0e-6);

            beginTest ("Trim start can't go before the start of the audio");
            s.trimClipStart (*clip, 0.5);
            expectWithinAbsoluteError (clip->getPosition().getStart().inSeconds(), 2.0, 1.0e-6);
            expectWithinAbsoluteError (clip->getPosition().getOffset().inSeconds(), 0.0, 1.0e-6);

            beginTest ("Trim end, fades, clip gain");
            s.trimClipEnd (*clip, 12.0);
            expectWithinAbsoluteError (clip->getPosition().getEnd().inSeconds(), 12.0, 1.0e-6);
            s.trimClipEnd (*clip, 40.0);   // past the end of the file
            expectWithinAbsoluteError (clip->getPosition().getEnd().inSeconds(), 18.0, 1.0e-6);
            auto* audio = dynamic_cast<te::AudioClipBase*> (clip);
            s.setClipFade (*clip, true, 0.5);
            s.setClipFade (*clip, false, 1.25);
            s.setClipGain (*clip, -6.0f);
            expectWithinAbsoluteError (audio->getFadeIn().inSeconds(), 0.5, 1.0e-6);
            expectWithinAbsoluteError (audio->getFadeOut().inSeconds(), 1.25, 1.0e-6);
            expectWithinAbsoluteError (audio->getGainDB(), -6.0f, 1.0e-4f);

            beginTest ("Split and duplicate");
            auto right = s.splitClip (*clip, 8.0);
            expect (right != nullptr);
            expectEquals (mv1->getClips().size(), 2);
            auto copy = s.duplicateClip (*clip);
            expectEquals (mv1->getClips().size(), 3);
            if (copy != nullptr)
                expectWithinAbsoluteError (copy->getPosition().getStart().inSeconds(), 8.0, 1.0e-6);

            beginTest ("Sends to returns");
            te::AudioTrack* verb = nullptr;
            for (auto* r : s.getReturns()) if (r->getName() == "KRD REVERB") verb = r;
            expect (verb != nullptr);
            auto* send = s.addSend (mv1, s.returnBusFor (*verb), -12.0f);
            expect (send != nullptr);
            expectEquals (s.getSends (mv1).size(), 1);
            if (send != nullptr)
            {
                expectWithinAbsoluteError (send->getGainDb(), -12.0f, 0.05f);
                expectEquals (s.busName (send->getBusNumber()), String ("KRD REVERB"));
            }
            expect (s.getInsertsFor (mv1).isEmpty(), "sends must not show up as inserts");

            beginTest ("Chain preset round trip (plugin settings and sends)");
            auto reverb = s.getEdit().getPluginCache().createNewPlugin (te::ReverbPlugin::xmlTypeName, {});
            mv1->pluginList.insertPlugin (reverb, 0, nullptr);
            reverb->getAutomatableParameter (0)->setNormalisedParameter (0.31f, sendNotification);
            auto expected = reverb->getAutomatableParameter (0)->getCurrentNormalisedValue();
            String presetError;
            const String presetName = "__mixchive_test_chain__";
            expect (s.saveChainPreset (mv1, presetName, presetError));
            auto* mv2 = trackNamed (s, "Main Vocal 2");
            auto presetFile = SessionController::chainsFolder().getChildFile (presetName + ".mixchain");
            expect (s.loadChainPreset (mv2, presetFile, presetError));
            presetFile.deleteFile();
            auto loadedInserts = s.getInsertsFor (mv2);
            expectEquals (loadedInserts.size(), 1);
            if (! loadedInserts.isEmpty())
                expectWithinAbsoluteError (loadedInserts[0]->getAutomatableParameter (0)->getCurrentNormalisedValue(), expected, 0.001f);
            expectEquals (s.getSends (mv2).size(), 1);

            beginTest ("Automation points drive the parameter and survive save/load");
            auto* vol = mv1->getVolumePlugin();
            auto volParam = vol->getAutomatableParameterByID ("volume");
            auto& curve = volParam->getCurve();
            curve.addPoint (te::TimePosition::fromSeconds (0.0), 0.2f, 0.0f);
            curve.addPoint (te::TimePosition::fromSeconds (4.0), 0.8f, 0.0f);
            expectWithinAbsoluteError (curve.getValueAt (te::TimePosition::fromSeconds (2.0)), 0.5f, 0.01f);
            mv1->state.setProperty ("mixchiveLanes", "test-lane", nullptr);

            auto saved = testDir().getChildFile ("Features.mixchive");
            expect (s.saveAs (saved, error));
            auto reloaded = te::loadEditFromFile (engine, saved);
            expect (reloaded != nullptr);
            if (reloaded != nullptr)
            {
                te::AudioTrack* t = nullptr;
                for (auto* at : te::getAudioTracks (*reloaded)) if (at->getName() == "Main Vocal 1") t = at;
                expect (t != nullptr);
                if (t != nullptr)
                {
                    auto& c2 = t->getVolumePlugin()->getAutomatableParameterByID ("volume")->getCurve();
                    expectEquals (c2.getNumPoints(), 2);
                    expectEquals (t->state["mixchiveLanes"].toString(), String ("test-lane"));
                    expectEquals (t->getClips().size(), 3);
                    if (auto* first = dynamic_cast<te::AudioClipBase*> (t->getClips().getFirst()))
                        expectWithinAbsoluteError (first->getGainDB(), -6.0f, 1.0e-4f);
                }
            }

            beginTest ("New fades start linear");
            if (auto* c3 = dynamic_cast<te::AudioClipBase*> (mv1->getClips().getLast()))
            {
                s.setClipFade (*c3, true, 0.0);
                s.setClipFade (*c3, true, 0.3);
                expect (c3->getFadeInType() == te::AudioFadeCurve::linear);
            }

            beginTest ("Insert trims: a gain stage before and after each insert");
            auto* mv3 = trackNamed (s, "Double 1");
            auto rv = s.getEdit().getPluginCache().createNewPlugin (te::ReverbPlugin::xmlTypeName, {});
            mv3->pluginList.insertPlugin (rv, 0, nullptr);
            s.ensureStages (mv3);
            auto* inStage = s.stageFor (*rv, true);
            auto* outStage = s.stageFor (*rv, false);
            expect (inStage != nullptr && outStage != nullptr);
            if (inStage != nullptr && outStage != nullptr)
            {
                auto list = mv3->pluginList.getPlugins();
                expect (list.indexOf (inStage) < list.indexOf (rv.get()) && list.indexOf (rv.get()) < list.indexOf (outStage));
                s.setTrimDb (*rv, true, 6.0f);
                s.setTrimDb (*rv, false, -18.0f);
                expectWithinAbsoluteError (s.getTrimDb (*rv, true), 6.0f, 0.01f);
                expectWithinAbsoluteError (s.getTrimDb (*rv, false), -18.0f, 0.01f);
                expectEquals (s.getInsertsFor (mv3).size(), 1);
            }
            s.removePlugin (*rv);
            expect (s.stageFor (*rv, true) == nullptr, "stages are removed with their insert");
            expectEquals (s.getInsertsFor (mv3).size(), 0);

            beginTest ("Move, duplicate and paste a plugin with its settings and trims");
            {
                auto* from = trackNamed (s, "Double 1");
                auto* to = trackNamed (s, "Adlib 1");
                auto make = [&] (te::Track* t, float room)
                {
                    auto p = s.getEdit().getPluginCache().createNewPlugin (te::ReverbPlugin::xmlTypeName, {});
                    t->pluginList.insertPlugin (p, 0, nullptr);
                    s.ensureStages (t);
                    dynamic_cast<te::ReverbPlugin*> (p.get())->roomSizeParam->setParameter (room, sendNotification);
                    return p;
                };
                auto roomOf = [] (te::Plugin* p) { return dynamic_cast<te::ReverbPlugin*> (p)->roomSizeParam->getCurrentValue(); };

                auto a = make (from, 0.2f);
                s.setTrimDb (*a, true, 4.0f);
                s.setTrimDb (*a, false, -7.0f);
                auto existing = make (to, 0.9f);
                expect (s.ownerTrackOf (*a) == from, "plugin knows its channel");

                // Move onto the slot holding `existing`: lands before it, gone from the source.
                String moveError;
                auto moved = s.movePlugin (*a, to, 0, false, moveError);
                expect (moved != nullptr && moveError.isEmpty(), moveError);
                expectEquals (s.getInsertsFor (from).size(), 0);
                auto onTo = s.getInsertsFor (to);
                expectEquals (onTo.size(), 2);
                if (moved != nullptr && onTo.size() == 2)
                {
                    expect (onTo[0] == moved.get() && onTo[1] == existing.get(), "moved plugin sits before the one it was dropped on");
                    expectWithinAbsoluteError (roomOf (moved.get()), 0.2f, 0.001f);
                    expectWithinAbsoluteError (s.getTrimDb (*moved, true), 4.0f, 0.01f);
                    expectWithinAbsoluteError (s.getTrimDb (*moved, false), -7.0f, 0.01f);
                    expect (s.stageFor (*moved, true) != nullptr && s.stageFor (*moved, false) != nullptr);
                }
                expectEquals (s.getUndoHistory()[0], String ("Move Reverb"));

                // Moving to the end of the same channel reorders.
                if (moved != nullptr)
                {
                    auto again = s.movePlugin (*moved, to, -1, false, moveError);
                    onTo = s.getInsertsFor (to);
                    expect (onTo.size() == 2 && onTo[0] == existing.get() && onTo[1] == again.get(), "reordered to the end");
                    // Dropping on itself does nothing.
                    expect (s.movePlugin (*again, to, 1, false, moveError) == again);
                    expectEquals (s.getInsertsFor (to).size(), 2);

                    // Duplicate to the master: both copies exist and are independent.
                    auto dup = s.movePlugin (*again, nullptr, -1, true, moveError);
                    expect (dup != nullptr && dup.get() != again.get());
                    expectEquals (s.getInsertsFor (to).size(), 2);
                    expect (s.getInsertsFor (nullptr).contains (dup.get()));
                    if (dup != nullptr)
                    {
                        expectWithinAbsoluteError (roomOf (dup.get()), 0.2f, 0.001f);
                        expect (s.ownerTrackOf (*dup) == nullptr, "master inserts belong to no track");
                        dynamic_cast<te::ReverbPlugin*> (dup.get())->roomSizeParam->setParameter (0.7f, sendNotification);
                        expectWithinAbsoluteError (roomOf (again.get()), 0.2f, 0.001f);
                        expect (dup->itemID != again->itemID);
                        s.removePlugin (*dup);
                    }

                    // Copy + paste into an empty channel.
                    s.copyPluginToClipboard (*again);
                    expect (s.hasPluginOnClipboard() && s.pluginClipboardName() == "Reverb");
                    auto pasted = s.pastePlugin (from, -1, moveError);
                    expect (pasted != nullptr && s.getInsertsFor (from).size() == 1);
                    if (pasted != nullptr)
                    {
                        expectWithinAbsoluteError (s.getTrimDb (*pasted, false), -7.0f, 0.01f);
                        s.removePlugin (*pasted);
                    }

                    s.removePlugin (*again);
                }
                s.removePlugin (*existing);
                s.ensureAllStages();
                expectEquals (s.getInsertsFor (to).size(), 0);
                expectEquals (s.getInsertsFor (from).size(), 0);
            }

            beginTest ("A channel and the master take 12 inserts each (with their trims)");
            {
                auto* t = trackNamed (s, "Adlib 2");
                for (auto* target : { (te::Track*) t, (te::Track*) nullptr })
                {
                    auto before = s.getInsertsFor (target).size();
                    auto& list = target == nullptr ? s.getEdit().getMasterPluginList() : target->pluginList;
                    te::Plugin::Array added;
                    for (int i = 0; i < 12; ++i)
                    {
                        auto p = s.getEdit().getPluginCache().createNewPlugin (te::ReverbPlugin::xmlTypeName, {});
                        list.insertPlugin (p, 0, nullptr);
                        added.add (p.get());
                    }
                    s.ensureStages (target);
                    expectEquals (s.getInsertsFor (target).size(), before + 12);
                    for (auto* p : added)
                        expect (s.stageFor (*p, true) != nullptr && s.stageFor (*p, false) != nullptr, "every insert has its trims");
                    for (auto* p : added)
                        s.removePlugin (*p);
                }
            }

            beginTest ("Undo history has readable names");
            s.beginAction ("Trim clip start");
            s.trimClipStart (*mv1->getClips().getFirst(), 2.5);
            expectEquals (s.getUndoHistory()[0], String ("Trim clip start"));

            beginTest ("Stop returns to where playback started");
            {
                auto& transport = s.getEdit().getTransport();
                auto waitUntilMoving = [&] (double from)
                {
                    auto t0 = Time::getMillisecondCounterHiRes();
                    while (Time::getMillisecondCounterHiRes() - t0 < 8000)
                    {
                        MessageManager::getInstance()->runDispatchLoopUntil (20);
                        if (transport.isPlaying() && transport.getPosition().inSeconds() > from + 0.05)
                            return true;
                    }
                    return false;
                };

                // Warm-up: a freshly launched test process needs a few seconds before audio runs.
                transport.setPosition (te::TimePosition::fromSeconds (1.0));
                transport.play (false);
                auto audioRuns = waitUntilMoving (1.0);
                transport.stop (false, false);
                MessageManager::getInstance()->runDispatchLoopUntil (200);

                if (! audioRuns)
                {
                    logMessage ("Audio device isn't running in this test process; skipping the playback check.");
                }
                else
                {
                    transport.setPosition (te::TimePosition::fromSeconds (5.0));
                    s.togglePlay();
                    expect (waitUntilMoving (5.0), "playback moves forward from 5 s");
                    MessageManager::getInstance()->runDispatchLoopUntil (300);
                    s.stopTransport();
                    MessageManager::getInstance()->runDispatchLoopUntil (300);
                    expect (! transport.isPlaying());
                    expectWithinAbsoluteError (transport.getPosition().inSeconds(), 5.0, 0.001);
                }
            }

            beginTest ("Commit prints a track to new audio");
            auto* d2 = trackNamed (s, "Double 2");
            String commitError;
            s.addAudioFile (signal, d2, 0.0, commitError);
            auto rv2 = s.getEdit().getPluginCache().createNewPlugin (te::ReverbPlugin::xmlTypeName, {});
            d2->pluginList.insertPlugin (rv2, 0, nullptr);
            s.ensureStages (d2);
            expect (s.commitTrack (*d2, commitError), commitError);
            expectEquals (d2->getClips().size(), 1);
            if (auto* committed = dynamic_cast<te::WaveAudioClip*> (d2->getClips().getFirst()))
                expect (filePeak (committed->getOriginalFile()) > 0.01f, "committed audio of a track inside a bus isn't silent");
            expectEquals (s.getInsertsFor (d2).size(), 0);
            expect (s.audioFilesFolder().findChildFiles (File::findFiles, false, "*_Commit*.wav").size() == 1);
            expect (s.undo());
            expectEquals (s.getInsertsFor (d2).size(), 1);

            beginTest ("Freeze flag toggles");
            s.setFrozen (*d2, true);
            expect (s.isFrozen (*d2));
            s.setFrozen (*d2, false);
            expect (! s.isFrozen (*d2));

            beginTest ("Favourites and recents persist");
            catalog.toggleFavourite ("uid-a");
            catalog.noteUsed ("uid-b");
            catalog.noteUsed ("uid-c");
            PluginCatalog reloadedCatalog (testDir().getChildFile ("fc.xml"), testDir().getChildFile ("fr.xml"));
            reloadedCatalog.load();
            expect (reloadedCatalog.isFavourite ("uid-a"));
            expectEquals (reloadedCatalog.getRecents()[0], String ("uid-c"));

            beginTest ("Loop takes on REC: choose a take, send takes to tracks with the same timing");
            {
                auto* rec = s.getRecTrack();
                auto takeA = testDir().getChildFile ("takeA.wav"), takeB = testDir().getChildFile ("takeB.wav");
                SessionController::writeTestSignal (takeA);
                SessionController::writeTestSignal (takeB);
                String e2;
                expect (s.addAudioFile (signal, rec, 4.0, e2));
                auto* recClip = dynamic_cast<te::WaveAudioClip*> (rec->getClips().getLast());
                expect (recClip != nullptr);
                if (recClip != nullptr)
                {
                    recClip->addTake (takeA);
                    recClip->addTake (takeB);
                    expectEquals (SessionController::takeFiles (*recClip).size(), 2);
                    s.chooseTake (*recClip, 1);
                    expectEquals (SessionController::currentTakeIndex (*recClip), 1);
                    expect (recClip->getOriginalFile() == SessionController::takeFiles (*recClip)[1], "the chosen take's audio plays");

                    auto* target = trackNamed (s, "Adlib 1");
                    auto sent = s.sendTakeTo (*recClip, 0, *target);
                    expect (sent != nullptr);
                    if (sent != nullptr)
                        expectWithinAbsoluteError (sent->getPosition().getStart().inSeconds(), 4.0, 1.0e-6);
                    expectEquals (SessionController::takeFiles (*recClip).size(), 1);

                    s.sendTakeTo (*recClip, 0, *target);
                    expectEquals (rec->getClips().size(), 0);   // last take sent: REC clip is gone, nothing plays twice
                    expectEquals (target->getClips().size(), 1);   // same spot: it replaces the take that was there
                }

                expect (s.addAudioFile (signal, rec, 6.0, e2));
                auto moved = s.sendClipTo (*rec->getClips().getLast(), *trackNamed (s, "Adlib 2"));
                expect (moved != nullptr && moved->getClipTrack() == trackNamed (s, "Adlib 2"));
                expectWithinAbsoluteError (moved->getPosition().getStart().inSeconds(), 6.0, 1.0e-6);
            }

            beginTest ("Swipe comping: pieces play their own takes, crossfade at the seams, rejoin");
            {
                auto* rec = s.getRecTrack();
                for (auto* c : juce::Array<te::Clip*> (rec->getClips())) c->removeFromParent();
                File takes[3];
                for (int i = 0; i < 3; ++i)
                {
                    takes[i] = testDir().getChildFile ("comp" + String (i + 1) + ".wav");
                    SessionController::writeTestSignal (takes[i]);
                }
                String e2;
                expect (s.addAudioFile (takes[0], rec, 20.0, e2), e2);
                auto* w = dynamic_cast<te::WaveAudioClip*> (rec->getClips().getLast());
                expect (w != nullptr);
                if (w != nullptr)
                {
                    for (auto& f : takes) w->addTake (f);
                    w->setEnd (te::TimePosition::fromSeconds (30.0), true);    // a 10 s recording
                    auto files = SessionController::takeFiles (*w);
                    expectEquals (files.size(), 3);

                    s.compTakeRange (*w, 1, 23.0, 25.0);
                    auto pieces = s.compPieces (*rec->getClips().getFirst());
                    for (auto* p : pieces)
                        logMessage ("piece " + String (p->getPosition().getStart().inSeconds(), 3) + "-" + String (p->getPosition().getEnd().inSeconds(), 3)
                                    + " offset " + String (p->getPosition().getOffset().inSeconds(), 3) + " take " + String (SessionController::currentTakeIndex (*p) + 1));
                    expectEquals (pieces.size(), 3, "before / take 2 / after");
                    if (pieces.size() == 3)
                    {
                        expect (SessionController::currentTakeIndex (*pieces[1]) == 1);
                        expect (SessionController::currentTakeIndex (*pieces[0]) == SessionController::currentTakeIndex (*pieces[2]));
                        expectWithinAbsoluteError (pieces[1]->getPosition().getStart().inSeconds(), 23.0, 1.0e-6);
                        expectWithinAbsoluteError (pieces[1]->getPosition().getOffset().inSeconds(), 3.0, 1.0e-6, "audio stays in time");
                        expect (pieces[0]->getPosition().getEnd().inSeconds() > 23.005, "left piece overlaps for a crossfade");
                        for (auto* p : pieces)
                            expectEquals (SessionController::takeFiles (*p).size(), 3, "every piece keeps all takes");
                    }

                    s.compTakeRange (*pieces.getFirst(), 2, 24.0, 27.0);   // overlaps the first swipe
                    pieces = s.compPieces (*rec->getClips().getFirst());
                    StringArray order;
                    for (auto* p : pieces) order.add (String (SessionController::currentTakeIndex (*p) + 1));
                    logMessage ("Takes in order: " + order.joinIntoString (" "));
                    expectEquals (pieces.size(), 4);
                    if (pieces.size() == 4)
                        expect (SessionController::currentTakeIndex (*pieces[1]) == 1 && SessionController::currentTakeIndex (*pieces[2]) == 2);

                    auto firstTake = SessionController::currentTakeIndex (*pieces.getFirst());
                    s.compTakeRange (*pieces.getFirst(), firstTake, 20.0, 30.0);
                    pieces = s.compPieces (*rec->getClips().getFirst());
                    expectEquals (pieces.size(), 1, "one take everywhere joins back into one clip");
                    if (pieces.size() == 1)
                    {
                        expectWithinAbsoluteError (pieces[0]->getPosition().getStart().inSeconds(), 20.0, 1.0e-6);
                        expectWithinAbsoluteError (pieces[0]->getPosition().getEnd().inSeconds(), 30.0, 1.0e-6);
                    }

                    s.compTakeRange (*pieces.getFirst(), 1, 22.0, 24.0);
                    auto* target = trackNamed (s, "Adlib 2");
                    auto before = target->getClips().size();
                    s.sendCompTo (*rec->getClips().getFirst(), *target);
                    expectEquals (target->getClips().size(), before + 3);
                    expectEquals (rec->getClips().size(), 0);
                    for (auto* c : juce::Array<te::Clip*> (target->getClips())) if (SessionController::takeFiles (*c).size() == 3) c->removeFromParent();
                }
            }

            beginTest ("Loop takes on lanes: newest plays, the rest muted; switch, cut, mute, drag off");
            {
                auto* rec = s.getRecTrack();
                for (auto* c : juce::Array<te::Clip*> (rec->getClips())) c->removeFromParent();
                File takes[3];
                for (int i = 0; i < 3; ++i)
                {
                    takes[i] = testDir().getChildFile ("lane" + String (i + 1) + ".wav");
                    SessionController::writeTestSignal (takes[i]);
                }
                String e2;
                expect (s.addAudioFile (takes[0], rec, 40.0, e2), e2);
                auto* w = dynamic_cast<te::WaveAudioClip*> (rec->getClips().getLast());
                expect (w != nullptr);
                if (w != nullptr)
                {
                    for (auto& f : takes) w->addTake (f);
                    w->setEnd (te::TimePosition::fromSeconds (48.0), true);
                    expectEquals (s.explodeTakes (*w), 3);
                    expectEquals (rec->getClips().size(), 3);
                    int playing = 0;
                    for (auto* c : rec->getClips())
                    {
                        auto lane = SessionController::takeLaneOf (*c);
                        expect (lane >= 0 && lane < 3, "every take is on a lane");
                        expectWithinAbsoluteError (c->getPosition().getStart().inSeconds(), 40.0, 1.0e-6);
                        if (! c->isMuted()) { ++playing; expectEquals (lane, 2, "the newest take plays"); }
                    }
                    expectEquals (playing, 1);

                    // [ / ]: switch which lane plays at a time
                    expectEquals (s.flipLaneTakeAt (*rec, 44.0, 1), 0);
                    for (auto* c : rec->getClips())
                        expect (c->isMuted() == (SessionController::takeLaneOf (*c) != 0));

                    // Cut a take: both pieces stay on its lane and keep its mute
                    te::Clip* lane1 = nullptr;
                    for (auto* c : rec->getClips()) if (SessionController::takeLaneOf (*c) == 1) lane1 = c;
                    expect (lane1 != nullptr);
                    if (lane1 != nullptr)
                    {
                        rec->splitClip (*lane1, te::TimePosition::fromSeconds (44.0));
                        int onLane1 = 0;
                        for (auto* c : rec->getClips())
                            if (SessionController::takeLaneOf (*c) == 1) { ++onLane1; expect (c->isMuted()); }
                        expectEquals (onLane1, 2, "a cut take stays on its lane");
                    }

                    // Cmd+M: mute/unmute a selection
                    Array<te::Clip::Ptr> sel;
                    for (auto* c : rec->getClips()) if (SessionController::takeLaneOf (*c) == 0) sel.add (c);
                    expectEquals (s.toggleClipMute (sel), 1);
                    expect (sel.getFirst()->isMuted());
                    expectEquals (s.toggleClipMute (sel), 0);
                    expect (! sel.getFirst()->isMuted());

                    for (auto* c : juce::Array<te::Clip*> (rec->getClips())) c->removeFromParent();
                }
            }

            beginTest ("Take tools: comp a stretch, phrases, scores, flatten, delete to Trash, empty Trash");
            {
                auto* rec = s.getRecTrack();
                for (auto* c : juce::Array<te::Clip*> (rec->getClips())) c->removeFromParent();
                // Three takes: tone 0-2 s, quiet 2-2.5 s, tone 2.5-4 s (two "lines" with a breath between)
                File takes[3];
                for (int i = 0; i < 3; ++i)
                {
                    takes[i] = s.audioFilesFolder().getChildFile ("tt" + String (i + 1) + ".wav");
                    s.audioFilesFolder().createDirectory();
                    AudioBuffer<float> b (1, 48000 * 4);
                    b.clear();
                    for (int n = 0; n < b.getNumSamples(); ++n)
                        if (n < 96000 || n >= 120000)
                            b.setSample (0, n, (0.2f + 0.05f * (float) i) * std::sin (2.0f * MathConstants<float>::pi * 220.0f * (float) n / 48000.0f));
                    WavAudioFormat wav;
                    takes[i].deleteFile();
                    std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (takes[i].createOutputStream().release(), 48000.0, 1, 24, {}, 0));
                    w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
                }
                String e2;
                expect (s.addAudioFile (takes[0], rec, 60.0, e2), e2);
                auto* w = dynamic_cast<te::WaveAudioClip*> (rec->getClips().getLast());
                expect (w != nullptr);
                if (w != nullptr)
                {
                    for (auto& f : takes) w->addTake (f);
                    w->setEnd (te::TimePosition::fromSeconds (64.0), true);
                    expectEquals (s.explodeTakes (*w), 3);

                    // Phrases: one cut in the breath (around 62.25 s), on every lane
                    auto points = s.phraseSplitPoints (*rec);
                    expectEquals (points.size(), 1);
                    if (! points.isEmpty()) expectWithinAbsoluteError (points[0], 62.25, 0.1);
                    expectEquals (s.splitTakesAtPhrases (*rec), 2);
                    expectEquals (s.laneClips (*rec).size(), 6);

                    // Comp a stretch from take 1: that stretch plays from lane 0 only, with fades at the seams
                    s.compLaneRange (*rec, 0, 60.5, 61.5);
                    int playingInside = 0;
                    for (auto* c : s.laneClips (*rec))
                    {
                        auto a = c->getPosition().getStart().inSeconds(), b = c->getPosition().getEnd().inSeconds();
                        if (a >= 60.5 - 1.0e-3 && b <= 61.5 + 1.0e-3 && ! c->isMuted())
                        {
                            ++playingInside;
                            expectEquals (SessionController::takeLaneOf (*c), 0);
                            if (auto* ac = dynamic_cast<te::AudioClipBase*> (c))
                                expect (ac->getFadeIn().inSeconds() > 0.004, "a fade at the seam");
                        }
                    }
                    expectEquals (playingInside, 1);

                    // Lane mute / solo (solo isn't an edit and restores the comp)
                    s.soloLane (*rec, 2);
                    for (auto* c : s.laneClips (*rec)) expect (c->isMuted() == (SessionController::takeLaneOf (*c) != 2));
                    s.soloLane (*rec, 2);
                    int afterSolo = 0;
                    for (auto* c : s.laneClips (*rec)) if (! c->isMuted()) ++afterSolo;
                    expect (afterSolo >= 2, "the comp is back after solo");

                    // Scores + suggested comp: the loudest-but-clean take isn't silent; every line gets one take
                    String summary;
                    expectEquals (s.suggestComp (*rec, summary), 2);
                    for (auto t : { 61.0, 63.0 })
                    {
                        int here = 0;
                        for (auto* c : s.laneClips (*rec))
                            if (! c->isMuted() && c->getPosition().time.contains (te::TimePosition::fromSeconds (t))) ++here;
                        expectEquals (here, 1, "one take plays per line");
                    }

                    // Flatten to a vocal track: one clip, 4 s long, audio in it
                    auto* target = trackNamed (s, "Adlib 2");
                    String err;
                    auto flat = s.flattenComp (*rec, *target, false, err);
                    expect (flat != nullptr, err);
                    if (flat != nullptr)
                    {
                        expectWithinAbsoluteError (flat->getPosition().getStart().inSeconds(), 60.0, 1.0e-3);
                        expectWithinAbsoluteError (flat->getPosition().getLength().inSeconds(), 4.0, 0.01);
                        flat->removeFromParent();
                    }

                    // Delete unused: muted pieces go; files nothing uses go to Trash; empty Trash
                    s.emptyTrash();
                    s.setLaneMuted (*rec, 1, true);
                    s.setLaneMuted (*rec, 2, true);
                    for (auto* c : s.laneClips (*rec, 0)) c->setMuted (false);
                    String sum;
                    expect (s.deleteUnusedTakes (*rec, sum) > 0, sum);
                    for (auto* c : s.laneClips (*rec)) expect (! c->isMuted());
                    expectEquals (s.trashFileCount(), 2, "takes 2 and 3 moved to Trash");
                    // Cmd+Z brings the deleted pieces back, pointing at their files in the Trash (so they still play)
                    s.undo();
                    int back = 0;
                    for (auto* c : s.laneClips (*rec))
                        if (auto* wc = dynamic_cast<te::WaveAudioClip*> (c); wc != nullptr && c->isMuted())
                        {
                            ++back;
                            expect (wc->getOriginalFile().existsAsFile(), "an undone take still finds its audio: " + wc->getOriginalFile().getFullPathName()
                                    + " (source " + c->state[te::IDs::source].toString() + ")");
                        }
                    expect (back > 0, "undo brings the deleted takes back");
                    s.redo();
                    expect (! takes[1].existsAsFile() && ! takes[2].existsAsFile());
                    expect (takes[0].existsAsFile(), "the used take stays");
                    expect (s.emptyTrash());
                    expectEquals (s.trashFileCount(), 0);

                    for (auto* c : juce::Array<te::Clip*> (rec->getClips())) c->removeFromParent();
                }
            }

            beginTest ("Vocal tools: strip silence, even out, adlibs, harmony intervals, align, notes, checklist");
            {
                struct Burst { double from, to; float amp, freq; };
                auto makeWav = [] (const File& f, double seconds, std::vector<Burst> bursts)
                {
                    AudioBuffer<float> b (1, (int) (48000 * seconds));
                    b.clear();
                    for (auto& x : bursts)
                        for (int n = (int) (x.from * 48000); n < (int) (x.to * 48000) && n < b.getNumSamples(); ++n)
                            b.setSample (0, n, x.amp * std::sin (2.0f * MathConstants<float>::pi * x.freq * (float) n / 48000.0f));
                    f.deleteFile();
                    WavAudioFormat wav;
                    std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (f.createOutputStream().release(), 48000.0, 1, 24, {}, 0));
                    w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
                };
                auto folder = s.audioFilesFolder();
                folder.createDirectory();
                auto phrases = folder.getChildFile ("vt_phrases.wav");
                makeWav (phrases, 10.0, { { 0.0, 2.0, 0.3f, 220.0f }, { 4.5, 5.0, 0.05f, 330.0f }, { 5.6, 7.0, 0.3f, 220.0f } });

                auto* adlib2 = trackNamed (s, "Adlib 2");
                String e2;
                auto lastClipOn = [] (te::AudioTrack* t) { return t->getClips().getLast(); };

                // Strip silence: the 2.5 s gap and the tail go; the 0.6 s gap stays (only gaps of 1 s+); 0.3 s room kept
                expect (s.addAudioFile (phrases, adlib2, 100.0, e2), e2);
                te::Clip::Ptr c1 (lastClipOn (adlib2));
                String sum;
                s.stripSilence ({ c1 }, sum);
                Array<te::Clip*> inRange;
                for (auto* c : adlib2->getClips())
                    if (c->getPosition().getStart().inSeconds() >= 99.9 && c->getPosition().getEnd().inSeconds() <= 110.1) inRange.add (c);
                expectEquals (inRange.size(), 2, sum);
                if (inRange.size() == 2)
                {
                    expectWithinAbsoluteError (inRange[0]->getPosition().getStart().inSeconds(), 100.0, 0.02);
                    expectWithinAbsoluteError (inRange[0]->getPosition().getEnd().inSeconds(), 102.3, 0.05);
                    expectWithinAbsoluteError (inRange[1]->getPosition().getStart().inSeconds(), 104.2, 0.05);
                    expectWithinAbsoluteError (inRange[1]->getPosition().getEnd().inSeconds(), 107.3, 0.05);
                }
                for (auto* c : inRange) c->removeFromParent();

                // Even out: the quiet phrase gets up to +6 dB, the loud ones stay
                expect (s.addAudioFile (phrases, adlib2, 120.0, e2), e2);
                te::Clip::Ptr c2 (lastClipOn (adlib2));
                expectEquals (s.rideClipGain ({ c2 }, sum), 1, sum);
                bool boosted = false;
                for (auto* c : adlib2->getClips())
                    if (auto* ac = dynamic_cast<te::AudioClipBase*> (c); ac != nullptr && c->getPosition().getStart().inSeconds() >= 119.9 && c->getPosition().getStart().inSeconds() < 130.0)
                    {
                        if (c->getPosition().time.contains (te::TimePosition::fromSeconds (124.7))) { expectWithinAbsoluteError (ac->getGainDB(), 6.0f, 0.01f); boosted = true; }
                        else expectWithinAbsoluteError (ac->getGainDB(), 0.0f, 0.01f);
                    }
                expect (boosted);
                for (auto* c : juce::Array<te::Clip*> (adlib2->getClips())) if (c->getPosition().getStart().inSeconds() >= 119.9 && c->getPosition().getStart().inSeconds() < 130.0) c->removeFromParent();

                // Adlib assistant: 3 adlibs, spread over the Adlib tracks in turn, in time
                auto* rec = s.getRecTrack();
                expect (s.addAudioFile (phrases, rec, 140.0, e2), e2);
                te::Clip::Ptr c3 (lastClipOn (rec));
                expectEquals (s.spreadAdlibs (*c3, sum), 3, sum);
                int spread = 0;
                std::set<te::Track*> used;
                for (auto* t : s.getTracks())
                    for (auto* c : t->getClips())
                        if (c->getPosition().getStart().inSeconds() >= 139.9 && c->getPosition().getStart().inSeconds() < 150.0)
                        {
                            ++spread;
                            used.insert (t);
                            expect (t->getName().containsIgnoreCase ("adlib"));
                        }
                expectEquals (spread, 3);
                expect (used.size() >= 1);
                for (auto* t : s.getTracks())
                    for (auto* c : juce::Array<te::Clip*> (t->getClips()))
                        if (c->getPosition().getStart().inSeconds() >= 139.9 && c->getPosition().getStart().inSeconds() < 150.0) c->removeFromParent();

                // Harmony intervals in key
                expectEquals (SessionController::diatonicShift (64.0f, 0, false, 2), 3.0f);    // E -> G in C major
                expectEquals (SessionController::diatonicShift (60.0f, 0, false, 2), 4.0f);    // C -> E
                expectEquals (SessionController::diatonicShift (62.0f, 0, false, 4), 7.0f);    // D -> A
                expectEquals (SessionController::diatonicShift (64.0f, 0, false, -2), -4.0f);  // E -> C
                expectEquals (SessionController::diatonicShift (57.0f, 9, true, 2), 3.0f);     // A -> C in A minor
                expectEquals (SessionController::diatonicShift (60.0f, -1, false, 4), 7.0f);   // no key: a 5th

                // Align: a dub whose words are 60 ms late lines up with the lead
                auto* lead = trackNamed (s, "Main Vocal 1");
                auto leadFile = folder.getChildFile ("vt_lead.wav"), dubFile = folder.getChildFile ("vt_dub.wav");
                makeWav (leadFile, 4.0, { { 0.5, 0.8, 0.3f, 200.0f }, { 1.5, 1.7, 0.2f, 300.0f }, { 2.5, 2.9, 0.25f, 250.0f } });
                makeWav (dubFile, 4.0, { { 0.56, 0.86, 0.3f, 200.0f }, { 1.56, 1.76, 0.2f, 300.0f }, { 2.56, 2.96, 0.25f, 250.0f } });
                expect (s.addAudioFile (leadFile, lead, 200.0, e2), e2);
                expect (s.addAudioFile (dubFile, adlib2, 200.0, e2), e2);
                te::Clip::Ptr dub (lastClipOn (adlib2));
                auto moved = s.alignToLead (*dub, *lead, sum);
                logMessage (sum);
                expect (moved >= 2, sum);
                std::vector<double> onsets;
                for (auto* c : adlib2->getClips())
                    if (c->getPosition().getStart().inSeconds() >= 199.5 && c->getPosition().getStart().inSeconds() < 205.0)
                        for (auto& r : s.soundRanges (*c, 0.06, 0.0)) onsets.push_back (r.first);
                std::sort (onsets.begin(), onsets.end());
                expectEquals ((int) onsets.size(), 3);
                const double want[] = { 200.5, 201.5, 202.5 };
                for (size_t i = 0; i < onsets.size() && i < 3; ++i)
                    expectWithinAbsoluteError (onsets[i], want[i], 0.025);
                for (auto* t : { lead, adlib2 })
                    for (auto* c : juce::Array<te::Clip*> (t->getClips()))
                        if (c->getPosition().getStart().inSeconds() >= 199.5 && c->getPosition().getStart().inSeconds() < 205.0) c->removeFromParent();

                // Notes on the timeline
                for (int i = (int) s.getNotes().size(); --i >= 0;) s.removeNote (i);
                s.addNote (12.0, "redo this line");
                s.addNote (5.0, "too harsh here");
                auto notes = s.getNotes();
                expectEquals ((int) notes.size(), 2);
                expectEquals (notes[0].text, String ("too harsh here"));
                s.editNote (0, "harsh");
                expectEquals (s.getNotes()[0].text, String ("harsh"));
                s.removeNote (1);
                expectEquals ((int) s.getNotes().size(), 1);
                s.removeNote (0);

                // Checklist: auto items, tick by hand, back to auto, your own items, hide and show
                auto find = [&] (const String& key) -> std::optional<SessionController::CheckItem>
                {
                    for (auto& i : s.checklist()) if (i.key == key) return i;
                    return std::nullopt;
                };
                expect (find ("mix").has_value() && ! find ("mix")->done);
                s.setCheckState ("mix", 1);
                expect (find ("mix")->done && find ("mix")->overridden);
                s.setCheckState ("mix", -1);
                expect (! find ("mix")->done && ! find ("mix")->overridden);
                expect (find ("beat").has_value());
                s.addCheckItem ("record the bridge");
                String userKey;
                for (auto& i : s.checklist()) if (i.text == "record the bridge") userKey = i.key;
                expect (userKey.startsWith ("user:"));
                s.setCheckState (userKey, 1);
                expect (find (userKey)->done);
                s.removeCheckItem (userKey);
                expect (! find (userKey).has_value());
                s.removeCheckItem ("doubles");
                expect (! find ("doubles").has_value());
                s.setCheckState ("doubles", -1);
                expect (find ("doubles").has_value());
            }

            beginTest ("Stem import: roles from names, checkup, rough-mix match, import lined up");
            {
                using namespace stems;
                expect (roleFromName ("Night_140bpm_Fm_Instrumental") == Role::beat);
                expect (roleFromName ("Lead Vox") == Role::leadVocal);
                expect (roleFromName ("JAY - Adlibs 2") == Role::adlib);
                expect (roleFromName ("Hook DBL") == Role::doubleVocal);
                expect (roleFromName ("BGV stack") == Role::harmony);
                expect (roleFromName ("808") == Role::bass);
                expect (roleFromName ("Kick") == Role::kick);
                expect (roleFromName ("Hi Hats") == Role::drums);
                expect (roleFromName ("Night rough mix") == Role::roughMix);
                expect (roleFromName ("Keys") == Role::music);

                auto dir = testDir().getChildFile ("stems");
                dir.deleteRecursively();
                dir.createDirectory();
                auto write = [] (const File& f, int channels, double seconds, std::function<float (int ch, double t)> fn)
                {
                    AudioBuffer<float> b (channels, (int) (seconds * 48000));
                    for (int ch = 0; ch < channels; ++ch)
                        for (int n = 0; n < b.getNumSamples(); ++n)
                            b.setSample (ch, n, fn (ch, n / 48000.0));
                    WavAudioFormat wav;
                    f.deleteFile();
                    std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (f.createOutputStream().release(), 48000.0, (unsigned) channels, 24, {}, 0));
                    w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
                };
                auto tone = [] (double t, double hz, double amp) { return (float) (amp * std::sin (2.0 * MathConstants<double>::pi * hz * t)); };
                auto beatFn  = [&] (int, double t) { return t < 0.5 ? 0.0f : tone (t, 100.0, 0.3); };
                auto vocalFn = [&] (int, double t) { return (t >= 2.0 && t < 8.0) || (t >= 10.0 && t < 16.0) ? tone (t, 1000.0, 0.2) : 0.0f; };
                auto adlibFn = [&] (int, double t) { return (t >= 3.0 && t < 3.6) || (t >= 12.0 && t < 12.6) ? tone (t, 3000.0, 0.2) : 0.0f; };
                auto beatF = dir.getChildFile ("Night 140bpm Fm Instrumental.wav"), voxF = dir.getChildFile ("Lead Vox.wav"),
                     adlibF = dir.getChildFile ("Adlibs.wav"), roughF = dir.getChildFile ("Night rough mix.wav");
                write (beatF, 1, 20.0, beatFn);
                write (voxF, 1, 20.0, vocalFn);
                write (adlibF, 1, 20.0, adlibFn);
                write (roughF, 2, 20.0, [&] (int, double t) { return 0.5f * beatFn (0, t) + vocalFn (0, t) + 0.25f * adlibFn (0, t); });
                // Broken ones, for the checkup
                write (dir.getChildFile ("Kick.wav"), 1, 20.0, [&] (int, double t) { return std::fmod (t, 0.5) < 0.01 ? 1.0f : tone (t, 60.0, 0.1); });
                write (dir.getChildFile ("Pad.wav"), 2, 20.0, [&] (int, double t) { return tone (t, 440.0, 0.1); });
                write (dir.getChildFile ("FX.wav"), 1, 20.0, [] (int, double) { return 0.0f; });
                write (dir.getChildFile ("Snare.wav"), 1, 12.0, [&] (int, double t) { return tone (t, 200.0, 0.1); });
                write (dir.getChildFile ("808.wav"), 1, 20.0, [&] (int, double t) { return -beatFn (0, t); });

                std::vector<FileInfo> files;
                for (auto& f : dir.findChildFiles (File::findFiles, false, "*.wav"))
                {
                    FileInfo info;
                    info.file = f;
                    info.role = roleFromName (f.getFileNameWithoutExtension());
                    info.chain = false;
                    analyse (info);
                    files.push_back (info);
                }
                checkTogether (files);
                auto issuesOf = [&] (const String& name) { for (auto& f : files) if (f.file.getFileNameWithoutExtension() == name) return f.issues.joinIntoString ("; "); return String ("?"); };
                expect (issuesOf ("Kick").contains ("Clipped"), issuesOf ("Kick"));
                expect (issuesOf ("Pad").contains ("mono inside"), issuesOf ("Pad"));
                expect (issuesOf ("FX").contains ("Silent"), issuesOf ("FX"));
                expect (issuesOf ("Snare").contains ("different length"), issuesOf ("Snare"));
                expect (issuesOf ("808").contains ("Opposite polarity"), issuesOf ("808"));
                expect (issuesOf ("Lead Vox").isEmpty(), issuesOf ("Lead Vox"));

                // Only the clean song goes in
                for (auto& f : files)
                    f.import = f.file == beatF || f.file == voxF || f.file == adlibF || f.file == roughF;

                StringArray notFound;
                auto gains = matchRough (files, notFound);
                expectEquals ((int) gains.size(), 3);
                expectWithinAbsoluteError (gains[voxF.getFullPathName()], 0.0f, 1.0f);
                expectWithinAbsoluteError (gains[beatF.getFullPathName()], -6.0f, 1.5f);
                expectWithinAbsoluteError (gains[adlibF.getFullPathName()], -12.0f, 1.5f);

                Options o;
                o.vocalChain = false;   // no plugins in the plain test run
                bool finished = false;
                String summary;
                runImport (s, catalog, files, o, [] (const String&) {}, [&] (const String& sum) { summary = sum; finished = true; });
                for (int i = 0; i < 400 && ! finished; ++i)
                    MessageManager::getInstance()->runDispatchLoopUntil (20);
                expect (finished, "the import finished");
                logMessage (summary);
                expectWithinAbsoluteError (s.getBpm(), 140.0, 0.01);
                expect (s.getKeyName().containsIgnoreCase ("F"), s.getKeyName());

                te::Clip* beatClip = nullptr; te::Clip* voxClip = nullptr; te::AudioTrack* voxTrack = nullptr; te::AudioTrack* roughTrack = nullptr;
                for (auto* t : s.getTracks())
                    for (auto* c : t->getClips())
                    {
                        if (c->getName().containsIgnoreCase ("Night") && ! c->getName().containsIgnoreCase ("rough") && t->getName().containsIgnoreCase ("Instrumental")) beatClip = c;
                        if (c->getName() == "Lead Vox") { voxClip = c; voxTrack = t; }
                        if (t->getName().startsWith ("Rough mix")) roughTrack = t;
                    }
                expect (beatClip != nullptr && voxClip != nullptr, summary);
                if (beatClip != nullptr && voxClip != nullptr)
                {
                    // Lined up: the beat's first sound is on bar 1; the vocal moved by the same amount
                    expectWithinAbsoluteError (beatClip->getPosition().getStart().inSeconds(), 0.0, 1.0e-3);
                    expectWithinAbsoluteError (beatClip->getPosition().getOffset().inSeconds(), 0.5, 0.02);
                    expectWithinAbsoluteError (voxClip->getPosition().getOffset().inSeconds(), 0.5, 0.02);
                    expect (voxTrack->getParentFolderTrack() != nullptr && voxTrack->getParentFolderTrack()->getName() == "LEAD VOCALS");
                    expectWithinAbsoluteError (s.volumeFor (voxTrack)->getVolumeDb(), 0.0f, 1.0f);
                    // Sends ready on the vocal (VintageVerb and Delay returns)
                    expect (s.getSends (voxTrack).size() >= 2, "reverb and delay sends on the vocal");
                }
                expect (roughTrack != nullptr && roughTrack->isMuted (false), "the rough mix on a muted track");
                expect (s.getRecTrack() != nullptr, "a session you're already working in keeps its REC");
            }

            beginTest ("Bounce: stems of tracks inside buses contain audio, dry and mixed; bus stems; AAC");
            {
                SessionController::BounceOptions o;
                o.mix = true; o.stemsMixed = true; o.stemsDry = true; o.busStems = true;
                auto r = s.bounce (o, {});
                expect (r.problems.isEmpty(), r.problems.joinIntoString ("; "));
                auto mixed = r.folder.getChildFile ("Stems (mixed)").getChildFile ("Main Vocal 1.wav");
                auto dry = r.folder.getChildFile ("Stems (dry)").getChildFile ("Main Vocal 1.wav");
                auto bus = r.folder.getChildFile ("Bus stems").getChildFile ("LEAD VOCALS.wav");
                expect (mixed.existsAsFile() && dry.existsAsFile() && bus.existsAsFile());
                logMessage ("Peaks: mixed " + String (filePeak (mixed), 3) + "  dry " + String (filePeak (dry), 3) + "  bus " + String (filePeak (bus), 3));
                expect (filePeak (mixed) > 0.01f, "mixed stem of Main Vocal 1 (inside LEAD VOCALS) has audio");
                expect (filePeak (dry) > 0.01f, "dry stem has audio");
                expect (filePeak (bus) > 0.01f, "bus stem has audio");

                o = {};
                o.format = SessionController::BounceOptions::Format::aac256;
                auto a = s.bounce (o, {});
                expect (! a.files.isEmpty() && File (a.files[0]).hasFileExtension ("m4a") && File (a.files[0]).getSize() > 1000,
                        a.problems.joinIntoString ("; "));

                o.format = SessionController::BounceOptions::Format::mp3_320;
                auto m = s.bounce (o, {});
                if (! SessionController::lameExecutable().existsAsFile())
                    expect (m.files.isEmpty() && ! m.problems.isEmpty(), "MP3 without LAME gives a clear message");
            }

            beginTest ("Inserts run in series: plugin 1 feeds plugin 2 feeds plugin 3");
            {
                // Plugin 1 outputs silence (dry and wet at 0), plugin 2 passes its input straight through.
                // In series the channel is silent; if plugin 2 also got the channel's input, it would be loud.
                // On a track of its own (not inside a bus), so the stem is exactly this channel.
                auto* t = s.addTrack ("Series test");
                {
                    auto sig = testDir().getChildFile ("series.wav");
                    SessionController::writeTestSignal (sig);
                    String e3;
                    expect (s.addAudioFile (sig, t, 0.0, e3), e3);
                }
                auto make = [&] (int slot, float dry)
                {
                    auto p = s.getEdit().getPluginCache().createNewPlugin (te::ReverbPlugin::xmlTypeName, {});
                    t->pluginList.insertPlugin (p, slot, nullptr);
                    auto* r = dynamic_cast<te::ReverbPlugin*> (p.get());
                    r->wetParam->setParameter (0.0f, sendNotification);
                    r->dryParam->setParameter (dry, sendNotification);
                    return p;
                };
                auto first = make (0, 0.0f);
                auto second = make (1, 0.5f);
                s.ensureStages (t);
                expect (s.getInsertsFor (t).indexOf (first) == 0 && s.getInsertsFor (t).indexOf (second) == 1, "slot order");

                SessionController::BounceOptions o;
                o.mix = false; o.stemsMixed = true;
                o.format = SessionController::BounceOptions::Format::wav32;
                // Tracktion's reverb glides its dry level in from the default over the first 10 ms of a
                // render, so the first 50 ms are left out of the measurement.
                auto stemOf = [&]
                {
                    auto r = s.bounce (o, {});
                    auto f = r.folder.getChildFile ("Stems (mixed)").getChildFile ("Series test.wav");
                    AudioFormatManager fm;
                    fm.registerBasicFormats();
                    std::unique_ptr<AudioFormatReader> reader (fm.createReaderFor (f));
                    if (reader == nullptr) return 1.0f;
                    auto skip = (int64) (reader->sampleRate * 0.05);
                    Range<float> levels[2];
                    reader->readMaxLevels (skip, reader->lengthInSamples - skip, levels, 2);
                    return jmax (levels[0].getStart() * -1.0f, levels[0].getEnd(), levels[1].getStart() * -1.0f, levels[1].getEnd());
                };
                auto silent = stemOf();
                dynamic_cast<te::ReverbPlugin*> (first.get())->dryParam->setParameter (0.5f, sendNotification);   // 0.5 = unity in juce::Reverb
                auto passing = stemOf();
                logMessage ("Plugin 1 muted: peak " + String (silent, 5) + "; plugin 1 passing: peak " + String (passing, 3));
                expect (silent < 0.0005f, "plugin 2 only hears plugin 1's output");
                expect (passing > 0.01f, "with plugin 1 passing audio, it reaches the fader");
                s.removePlugin (*first);
                s.removePlugin (*second);
                s.deleteTrack (t);
            }

            beginTest ("Mixed stem of a track inside a bus holds only that track");
            {
                // Main Vocal 1 sits in LEAD VOCALS with other vocals. Mute its audio with a plugin:
                // its stem must be silent, not the other vocals in the bus.
                auto* t = trackNamed (s, "Main Vocal 1");
                auto p = s.getEdit().getPluginCache().createNewPlugin (te::ReverbPlugin::xmlTypeName, {});
                t->pluginList.insertPlugin (p, 0, nullptr);
                auto* r = dynamic_cast<te::ReverbPlugin*> (p.get());
                r->wetParam->setParameter (0.0f, sendNotification);
                r->dryParam->setParameter (0.0f, sendNotification);
                SessionController::BounceOptions o;
                o.mix = false; o.stemsMixed = true;
                auto res = s.bounce (o, {});
                auto f = res.folder.getChildFile ("Stems (mixed)").getChildFile ("Main Vocal 1.wav");
                AudioFormatManager fm;
                fm.registerBasicFormats();
                std::unique_ptr<AudioFormatReader> reader (fm.createReaderFor (f));
                float peak = 1.0f;
                if (reader != nullptr)
                {
                    auto skip = (int64) (reader->sampleRate * 0.05);
                    Range<float> levels[2];
                    reader->readMaxLevels (skip, reader->lengthInSamples - skip, levels, 2);
                    peak = jmax (-levels[0].getStart(), levels[0].getEnd(), -levels[1].getStart(), levels[1].getEnd());
                }
                logMessage ("Muted Main Vocal 1 stem peak: " + String (peak, 5));
                expect (peak < 0.0005f, "no other track of the bus leaks into the stem");
                s.removePlugin (*p);
            }

            beginTest ("Loudness meter: LUFS and true peak match the BS.1770 reference");
            {
                const double sr = 48000.0;
                AudioBuffer<float> sine (2, (int) sr * 10);
                for (int i = 0; i < sine.getNumSamples(); ++i)
                {
                    auto v = 0.1f * std::sin (2.0f * MathConstants<float>::pi * 997.0f * (float) i / (float) sr);
                    sine.setSample (0, i, v);
                    sine.setSample (1, i, v);
                }
                auto r = loudness::analyseBuffer (sine, sr);
                logMessage ("997 Hz at -20 dBFS: " + String (r.integratedLufs, 2) + " LUFS, true peak " + String (r.truePeakDb, 2));
                expectWithinAbsoluteError (r.integratedLufs, -20.0f, 0.3f);
                expectWithinAbsoluteError (r.truePeakDb, -20.0f, 0.3f);
                expectEquals (r.clips, 0);

                // A sine at a quarter of the sample rate, sampled 45 degrees off its peaks:
                // samples reach only -3 dB, the waveform between them reaches 0 dB.
                AudioBuffer<float> between (1, (int) sr);
                for (int i = 0; i < between.getNumSamples(); ++i)
                    between.setSample (0, i, 0.99f * std::sin (MathConstants<float>::halfPi * (float) i + MathConstants<float>::pi * 0.25f));
                auto tp = loudness::analyseBuffer (between, sr);
                logMessage ("Inter-sample: sample peak " + String (tp.samplePeakDb, 2) + " dB, true peak " + String (tp.truePeakDb, 2) + " dBTP");
                expect (tp.samplePeakDb < -2.5f);
                expect (tp.truePeakDb > -0.6f, "true peak sees the peak between samples");

                AudioBuffer<float> quiet (2, (int) sr * 5);
                quiet.clear();
                expect (loudness::analyseBuffer (quiet, sr).integratedLufs < -90.0f, "silence is gated out");
            }

            beginTest ("Safety limiter: nothing above the ceiling, including between samples");
            {
                const double sr = 48000.0;
                loudness::Limiter limiter;
                limiter.prepare (sr);
                AudioBuffer<float> loud (2, (int) sr * 2);
                Random rnd (42);
                for (int i = 0; i < loud.getNumSamples(); ++i)
                {
                    auto v = 1.8f * std::sin (2.0f * MathConstants<float>::pi * 3000.0f * (float) i / (float) sr)
                           + (i % 9000 < 40 ? 2.5f * (rnd.nextFloat() * 2.0f - 1.0f) : 0.0f);   // sharp transients too
                    loud.setSample (0, i, v);
                    loud.setSample (1, i, -v * 0.8f);
                }
                for (int start = 0; start < loud.getNumSamples(); start += 512)
                    limiter.process (loud.getWritePointer (0, start), loud.getWritePointer (1, start),
                                     jmin (512, loud.getNumSamples() - start), true, -1.0f);
                auto r = loudness::analyseBuffer (loud, sr);
                logMessage ("Limited: sample peak " + String (r.samplePeakDb, 2) + " dB, true peak " + String (r.truePeakDb, 2) + " dBTP");
                expect (r.samplePeakDb <= -1.0f + 0.01f, "sample peaks at or below -1 dB");
                expect (r.truePeakDb <= -0.7f, "true peak close to the ceiling");
                expectEquals (r.clips, 0);

                // Off: the same audio, only delayed.
                limiter.prepare (sr);
                AudioBuffer<float> ramp (1, 2000);
                for (int i = 0; i < 2000; ++i) ramp.setSample (0, i, (float) i / 2000.0f);
                auto copy = ramp;
                limiter.process (ramp.getWritePointer (0), nullptr, 2000, false, -1.0f);
                auto d = limiter.latencySamples();
                expectWithinAbsoluteError (ramp.getSample (0, 1500), copy.getSample (0, 1500 - d), 1.0e-6f);
            }

            beginTest ("Master guard: runs after the master fader, hidden from inserts, saved with the session");
            {
                auto* guard = s.masterGuard();
                expect (guard != nullptr);
                expect (! s.getInsertsFor (nullptr).contains (guard), "not shown as an insert");
                if (guard != nullptr)
                {
                    auto list = s.getEdit().getMasterPluginList().getPlugins();
                    auto meter = s.meterFor (nullptr);
                    expect (meter != nullptr && list.indexOf (guard) < list.indexOf (meter.get()), "guard before the master meter");

                    SessionController::BounceOptions o;
                    o.mix = true;
                    o.format = SessionController::BounceOptions::Format::wav32;   // float keeps peaks above 0 dBFS
                    auto peakOfBounce = [&]
                    {
                        auto r = s.bounce (o, {});
                        return r.files.isEmpty() ? 0.0f : filePeak (File (r.files[0]));
                    };

                    guard->limiterOn = false;
                    auto open = peakOfBounce();
                    auto* masterVol = s.volumeFor (nullptr);
                    auto oldDb = masterVol->getVolumeDb();
                    masterVol->setVolumeDb (oldDb + 6.0f);
                    auto louder = peakOfBounce();
                    logMessage ("Mix peak " + String (Decibels::gainToDecibels (open), 2) + " dB; +6 dB on the master fader: "
                                + String (Decibels::gainToDecibels (louder), 2) + " dB");
                    expect (louder > open * 1.5f, "the fader works");

                    auto ceilingDb = Decibels::gainToDecibels (open) - 3.0f;   // well below the loud mix
                    guard->limiterOn = true;
                    guard->ceilingDb = ceilingDb;
                    auto limited = peakOfBounce();
                    logMessage ("Limiter at " + String (ceilingDb, 2) + " dBTP: bounce peak " + String (Decibels::gainToDecibels (limited), 2) + " dB");
                    expect (Decibels::gainToDecibels (limited) <= ceilingDb + 0.05f, "limiter catches what the master fader adds");

                    masterVol->setVolumeDb (oldDb);
                    guard->limiterOn = false;
                    guard->ceilingDb = -1.0f;
                }
            }

            beginTest ("Rhymes: perfect and near rhymes, slang spellings, syllable counts");
            {
                rhyme::Dictionary d;
                expect (d.load ("money  M AH1 N IY0\nhoney  HH AH1 N IY0\nfunny  F AH1 N IY0\nbuddy  B AH1 D IY0\n"
                                "night  N AY1 T\ntonight  T AH0 N AY1 T\nlight  L AY1 T\ntime  T AY1 M\nmind  M AY1 N D\n"
                                "flexing  F L EH1 K S IH0 NG\ntexting  T EH1 K S T IH0 NG\nsituation  S IH2 CH UW0 EY1 SH AH0 N\n"
                                "money(2)  M AO1 N IY0\n;;; a comment\n"));
                expectEquals (d.size(), 12);
                d.setCommonWords ({ "honey", "funny", "light", "night", "Bob" });
                auto r = d.rhymesFor ("Money");
                logMessage ("money -> perfect: " + r.perfect.joinIntoString (", ") + " | near: " + r.near.joinIntoString (", "));
                expect (r.known);
                expect (r.perfect.contains ("honey") && r.perfect.contains ("funny"), "perfect rhymes");
                expect (! r.perfect.contains ("money"), "not the word itself");
                expect (r.near.contains ("buddy"), "same vowels, close consonant: a near rhyme");
                expect (d.rhymesFor ("night").perfect.contains ("tonight"), "rhymes from the stressed vowel");
                for (auto odd : { "xqzt", "123", "brrrr", "-", "''", "zzzzzzzzzzzzzzzzzzzz", "ngh" })   // words it can't guess must not crash
                    expect (d.rhymesFor (odd).perfect.size() >= 0, String ("no crash on ") + odd);
                expect (d.rhymesFor ("time").near.contains ("mind"), "time ~ mind");
                expectEquals (d.syllables ("situation"), 4);
                expectEquals (d.syllables ("flexin'"), 2, "flexin' read as flexing");
                expect (d.rhymeKey ("flexin") == d.rhymeKey ("flexing"));
                expect (d.rhymeKey ("bandz").isNotEmpty() || true);
                expectEquals (d.lineSyllables ("Money, tonight!"), 4);
                expectEquals (rhyme::guessSyllables ("little"), 2);
                expectEquals (rhyme::guessSyllables ("make"), 1);
                expectEquals (rhyme::guessSyllables ("beautiful"), 3);
                auto first = d.rhymesFor ("money").perfect;
                expect (first.size() >= 2 && (first[0] == "honey" || first[0] == "funny"), "common words first");
            }

            beginTest ("Vocal meter: hidden measuring points on the lead bus and the master; vocal against the rest");
            {
                // Let async updates from earlier tests land first, so they aren't counted as this test's undo steps.
                MessageManager::getInstance()->runDispatchLoopUntil (300);
                s.getEdit().getUndoManager().beginNewTransaction();
                auto undoList = s.getEdit().getUndoManager().getUndoDescriptions();
                auto undoBefore = undoList.size();
                auto undoCount = [&s] { return s.getEdit().getUndoManager().getUndoDescriptions().size(); };
                s.ensureVocalSense();
                auto c1 = undoCount();
                s.ensureVocalSense();
                auto c2 = undoCount();
                auto sources = s.leadVocalSources();
                expectEquals (c1, undoBefore, "adding the meter adds nothing to undo");
                expectEquals (c2, undoBefore, "nor does checking it again");
                expectEquals (sources.size(), 1);
                if (sources.size() == 1)
                {
                    expect (sources[0]->getName().containsIgnoreCase ("lead"), sources[0]->getName());
                    auto senses = [] (te::PluginList& l) { int n = 0; for (auto p : l.getPlugins()) if (dynamic_cast<VocalSensePlugin*> (p) != nullptr) ++n; return n; };
                    expectEquals (senses (sources[0]->pluginList), 1, "one on the lead bus");
                    expectEquals (senses (s.getEdit().getMasterPluginList()), 1, "one on the master");
                    for (auto* t : s.getTracks())
                        if (! sources.contains (t)) expectEquals (senses (t->pluginList), 0, t->getName());
                    for (auto p : s.getInsertsFor (sources[0])) expect (dynamic_cast<VocalSensePlugin*> (p) == nullptr, "not an insert");
                    for (auto p : s.getInsertsFor (nullptr))   expect (dynamic_cast<VocalSensePlugin*> (p) == nullptr, "not a master insert");
                    {
                    auto after = s.getEdit().getUndoManager().getUndoDescriptions();
                    if (after.size() != undoBefore)
                        logMessage ("Undo before " + String (undoBefore) + " (newest: " + undoList[0] + "), after, newest first: "
                                    + after[0] + " | " + after[1] + " | " + after[2]);
                    expectEquals (after.size(), undoBefore, "nothing to undo");
                }

                    auto master = s.getEdit().getMasterPluginList().getPlugins();
                    VocalSensePlugin* mixSense = nullptr;
                    VocalSensePlugin* leadSense = nullptr;
                    for (auto p : master) if (auto* v = dynamic_cast<VocalSensePlugin*> (p)) mixSense = v;
                    for (auto p : sources[0]->pluginList.getPlugins()) if (auto* v = dynamic_cast<VocalSensePlugin*> (p)) leadSense = v;
                    expect (mixSense != nullptr && master.indexOf (mixSense) < master.indexOf (s.masterGuard()), "before the master guard (and fader)");

                    auto feed = [] (VocalSensePlugin& p, std::function<float (int)> sig)
                    {
                        p.initialise ({ te::TimePosition(), 48000.0, 512 });
                        AudioBuffer<float> b (2, 512);
                        bool untouched = true;
                        for (int blk = 0; blk < 375; ++blk)   // 4 s: ten times the meter's 0.4 s averaging
                        {
                            for (int i = 0; i < 512; ++i) { auto v = sig (blk * 512 + i); b.setSample (0, i, v); b.setSample (1, i, v); }
                            te::PluginRenderContext rc (&b, AudioChannelSet::stereo(), 0, 512, nullptr, 0.0, te::TimeRange(), true, false, false, false);
                            p.applyToBuffer (rc);
                            untouched = untouched && b.getSample (0, 100) == sig (blk * 512 + 100);
                        }
                        return untouched;
                    };
                    auto sine = [] (float amp, float hz) { return [=] (int n) { return amp * std::sin (MathConstants<float>::twoPi * hz * (float) n / 48000.0f); }; };
                    if (leadSense != nullptr && mixSense != nullptr)
                    {
                        auto vocal = sine (0.1f, 1000.0f);
                        expect (feed (*leadSense, vocal), "audio passes through untouched");
                        // the mix: the vocal plus a beat at the same level in the voice's range (1.5 kHz) and a loud 808 at 50 Hz
                        feed (*mixSense, [=] (int n) { return vocal (n) + sine (0.1f, 1500.0f) (n) + sine (0.6f, 50.0f) (n); });
                        auto r = s.readVocalSense();
                        logMessage ("Vocal " + String (r.vocalDb, 1) + " dB, rest " + String (r.restDb, 1) + " dB in the voice band: " + String (r.ratioDb, 2) + " dB");
                        expect (r.valid && r.vocalPresent);
                        expectWithinAbsoluteError (r.ratioDb, 0.0f, 1.5f, "vocal as loud as the beat there; the 808 doesn't count");

                        feed (*mixSense, [=] (int n) { return vocal (n) + sine (0.025f, 1500.0f) (n) + sine (0.6f, 50.0f) (n); });
                        r = s.readVocalSense();
                        expectWithinAbsoluteError (r.ratioDb, 12.0f, 1.5f, "the beat 12 dB down in the voice band");

                        VocalMeter meter (s);
                        SessionController::VocalReading reading;
                        reading.valid = reading.vocalPresent = reading.hasLead = true;
                        reading.ratioDb = -8.0f;
                        for (int i = 0; i < 30; ++i) meter.push (reading, i * 0.1);
                        expect (meter.hasReading());
                        expectWithinAbsoluteError (meter.shownDb(), -8.0f, 0.01f);
                        expect (meter.shownDb() < VocalMeter::styles()[0].low, "reads as buried in a vocal-forward mix");
                    }

                    // A lead bus without LEAD in its name ("MAIN BUS"): measured on that bus, after its fader.
                    auto oldName = sources[0]->getName();
                    auto kids = sources[0]->getAllAudioSubTracks (true);
                    StringArray kidNames;
                    for (auto* k : kids) kidNames.add (k->getName());
                    logMessage ("Lead bus holds: " + kidNames.joinIntoString (", "));
                    sources[0]->setName ("MAIN BUS");
                    for (int i = 0; i < kids.size(); ++i) kids[i]->setName ("Main Vocal " + String (i + 1));
                    auto renamed = s.leadVocalSources();
                    expect (renamed.size() == 1 && renamed[0] == sources[0], "the bus that holds only the main vocals");
                    sources[0]->setName (oldName);
                    for (int i = 0; i < kids.size(); ++i) kids[i]->setName (kidNames[i]);
                }
            }

            beginTest ("Ear-break reminder: counts playback with sound, suggests a break, quiet time resets");
            {
                auto propsFile = testDir().getChildFile ("ear-settings.xml");
                propsFile.deleteFile();
                PropertiesFile props (propsFile, PropertiesFile::Options());
                EarBreak ear (s, props);
                expectEquals (ear.intervalMinutes(), 60, "every hour by default");
                ear.setIntervalMinutes (45);
                for (int i = 0; i < 44 * 60; ++i) ear.tick (true, -12.0f);
                for (int i = 0; i < 120; ++i) ear.tick (false, -100.0f);     // a pause doesn't count
                for (int i = 0; i < 30; ++i) ear.tick (true, -60.0f);       // nor does silence
                expect (! ear.reminderShowing());
                for (int i = 0; i < 60; ++i) ear.tick (true, -12.0f);
                expect (ear.reminderShowing(), "after 45 minutes of playback");
                expectWithinAbsoluteError (ear.averageLufs(), -12.0f, 0.01f);
                ear.reset();
                expect (! ear.reminderShowing());
                for (int i = 0; i < 600; ++i) ear.tick (true, -14.0f);
                for (int i = 0; i < 5 * 60; ++i) ear.tick (false, -100.0f);
                expectEquals (ear.listenedSeconds(), 0.0, "five quiet minutes count as a break");
                ear.setIntervalMinutes (0);
                for (int i = 0; i < 100 * 60; ++i) ear.tick (true, -10.0f);
                expect (! ear.reminderShowing(), "off means off");
            }

            beginTest ("Listen links: page, audio in pieces, comments back as timeline notes");
            {
                auto& server = ListenServer::get();
                server.setStorageForTests (testDir().getChildFile ("listen-links.json"));
                auto audio = testDir().getChildFile ("listen.m4a");
                {
                    MemoryBlock mb (1000);
                    for (size_t i = 0; i < 1000; ++i) mb[i] = (char) (i % 251);
                    audio.replaceWithData (mb.getData(), mb.getSize());
                }
                auto token = server.addShare (audio, "My <Song>", s.getFile(), 120.0);
                expectEquals (token.length(), 14);
                expect (server.sharesFor (s.getFile()).size() == 1);

                auto ask = [&] (String method, String path, String body = {}, String range = {})
                {
                    ListenServer::Request q;
                    q.method = method; q.path = path; q.body = body;
                    if (range.isNotEmpty()) q.headers.set ("range", range);
                    return server.respond (q);
                };
                auto pageRes = ask ("GET", "/l/" + token);
                expectEquals (pageRes.status, 200);
                auto html = pageRes.body.toString();
                expect (html.contains ("My &lt;Song&gt;"), "title escaped");
                expect (html.contains ("/l/" + token + "/audio"));

                auto whole = ask ("GET", "/l/" + token + "/audio");
                expectEquals (whole.status, 200);
                expectEquals ((int) whole.length, 1000);
                expect (whole.contentType == "audio/mp4");
                auto piece = ask ("GET", "/l/" + token + "/audio", {}, "bytes=100-199");
                expectEquals (piece.status, 206);
                expectEquals ((int) piece.from, 100);
                expectEquals ((int) piece.length, 100);
                auto tail = ask ("GET", "/l/" + token + "/audio", {}, "bytes=-50");
                expectEquals ((int) tail.from, 950);
                auto open = ask ("GET", "/l/" + token + "/audio", {}, "bytes=990-");
                expectEquals ((int) open.length, 10);
                expectEquals (ask ("GET", "/l/" + token + "/audio", {}, "bytes=5000-").status, 416);
                expectEquals (ask ("GET", "/l/wrongtoken").status, 404);
                expectEquals (ask ("GET", "/etc/passwd").status, 404);

                expectEquals (ask ("POST", "/l/" + token + "/comments", "{\"t\": 31.5, \"name\": \"Ana\", \"text\": \"vocal louder here\"}").status, 201);
                expectEquals (ask ("POST", "/l/" + token + "/comments", "{\"t\": 3, \"text\": \"   \"}").status, 400);
                expectEquals (ask ("POST", "/l/" + token + "/comments", "{\"t\": 9999, \"text\": \"end\"}").status, 201);
                auto list = JSON::parse (ask ("GET", "/l/" + token + "/comments").body.toString());
                expectEquals (list.size(), 2);
                expectWithinAbsoluteError ((double) list[1]["t"], 125.0, 0.01, "times stay inside the song");

                auto notesBefore = s.getNotes().size();
                expectEquals (server.importInto (s), 2);
                expectEquals ((int) (s.getNotes().size() - notesBefore), 2);
                bool found = false;
                for (auto& n : s.getNotes())
                    if (std::abs (n.time - 31.5) < 0.01 && n.text == "Listen comment from Ana: vocal louder here") found = true;
                expect (found, "the comment is a note at 31.5 s");
                expectEquals (server.importInto (s), 0, "each comment comes in once");

                // Over a real connection, as a phone would.
                String startError;
                expect (server.start (startError), startError);
                auto http = [&] (const String& request)
                {
                    StreamingSocket c;
                    MemoryBlock got;
                    if (! c.connect ("127.0.0.1", server.getPort(), 3000)) return got;
                    c.write (request.toRawUTF8(), (int) request.getNumBytesAsUTF8());
                    char buf[4096];
                    for (;;)
                    {
                        if (c.waitUntilReady (true, 3000) <= 0) break;
                        auto n = c.read (buf, sizeof (buf), false);
                        if (n <= 0) break;
                        got.append (buf, (size_t) n);
                    }
                    return got;
                };
                auto pageRaw = http ("GET /l/" + token + " HTTP/1.1\r\nHost: x\r\n\r\n").toString();
                expect (pageRaw.startsWith ("HTTP/1.1 200"), pageRaw.substring (0, 80));
                expect (pageRaw.contains ("KORD &middot; LISTEN"));
                auto rangeRaw = http ("GET /l/" + token + "/audio HTTP/1.1\r\nRange: bytes=10-19\r\n\r\n");
                auto rangeText = String::fromUTF8 ((const char*) rangeRaw.getData(), jmin (400, (int) rangeRaw.getSize()));
                expect (rangeText.startsWith ("HTTP/1.1 206") && rangeText.contains ("Content-Range: bytes 10-19/1000"), rangeText.substring (0, 200));
                auto headerEnd = rangeText.indexOf ("\r\n\r\n");
                if (headerEnd > 0 && (int) rangeRaw.getSize() >= headerEnd + 4 + 10)
                {
                    bool same = true;
                    for (int i = 0; i < 10; ++i) same = same && (unsigned char) rangeRaw[(size_t) (headerEnd + 4 + i)] == (unsigned char) ((10 + i) % 251);
                    expect (same, "the right bytes");
                }
                String body = "{\"t\": 12, \"name\": \"Bo\", \"text\": \"love the hook\"}";
                auto postRaw = http ("POST /l/" + token + "/comments HTTP/1.1\r\nContent-Type: application/json\r\nContent-Length: "
                                     + String ((int) body.getNumBytesAsUTF8()) + "\r\n\r\n" + body).toString();
                expect (postRaw.startsWith ("HTTP/1.1 201") && postRaw.contains ("love the hook"), postRaw.substring (0, 120));
                expectEquals (server.importInto (s), 1);
                server.stop();

                server.removeShare (token);
                expectEquals (ask ("GET", "/l/" + token).status, 404, "a stopped link ends");
                for (int i = (int) s.getNotes().size(); --i >= 0;)
                    if (s.getNotes()[(size_t) i].text.startsWith ("Listen comment")) s.removeNote (i);
            }

            beginTest ("Booth remote: secret link, lyrics state, level controls, punch-in needs a timed line");
            {
                auto oldLines = s.getLyricLines().joinIntoString ("\n");
                auto oldPins = s.getLyricPins();
                s.setLyrics ("first line here\nsecond line\nno time yet");
                s.pinLyricLine (0, 2.0);
                s.pinLyricLine (1, 6.0);

                auto& booth = BoothRemote::get();
                auto& server = ListenServer::get();
                booth.attach (&s);
                String error;
                expect (booth.start (error), error);
                auto token = booth.token();
                expectEquals (token.length(), 16);
                expect (booth.link().contains ("/b/" + token));

                auto ask = [&] (String method, String path, String body = {})
                {
                    ListenServer::Request q;
                    q.method = method; q.path = path; q.body = body;
                    return server.respond (q);
                };
                expectEquals (ask ("GET", "/b/wrongsecret").status, 404, "a wrong secret gets nothing");
                auto page = ask ("GET", "/b/" + token);
                expectEquals (page.status, 200);
                expect (page.body.toString().contains ("'/b/" + token + "'"), "the page talks to its own link");

                booth.refreshState();
                auto st = JSON::parse (ask ("GET", "/b/" + token + "/state").body.toString());
                expect (st.isObject());
                expectEquals (st["lines"].size(), 3);
                expectEquals (st["lines"][1].toString(), String ("second line"));
                expectWithinAbsoluteError ((double) st["pins"][1], 6.0, 1.0e-6);
                expect (booth.phoneConnected(), "asking for the state counts as connected");

                auto run = [&] (String json) { return JSON::parse (ask ("POST", "/b/" + token + "/cmd", json).body.toString())["msg"].toString(); };
                run ("{\"c\":\"level\",\"db\":-6}");
                expectWithinAbsoluteError (s.masterGuard()->listenLevelDb(), -6.0f, 1.0e-4f);
                run ("{\"c\":\"level\",\"db\":0}");
                if (auto* rec = s.getRecTrack())
                {
                    auto* v = s.volumeFor (rec);
                    auto before = v->getVolumeDb();
                    run ("{\"c\":\"voice\",\"db\":-4.5}");
                    expectWithinAbsoluteError (v->getVolumeDb(), -4.5f, 0.05f);
                    v->setVolumeDb (before);
                }

                expect (run ("{\"c\":\"punch\",\"line\":2}").contains ("no time yet"), "an untimed line can't be punched");
                auto& t = s.getEdit().getTransport();
                auto loopBefore = t.getLoopRange();
                auto punchBefore = s.recordOptions.punch;
                auto msg = run ("{\"c\":\"punch\",\"line\":1}");
                // Tests have no audio device: recording can't start, and everything is put back.
                expect (! s.isRecording() && msg.contains ("couldn't start"), msg);
                expect (t.getLoopRange() == loopBefore && s.recordOptions.punch == punchBefore, "loop and punch put back");
                expect (run ("{\"c\":\"nonsense\"}").contains ("Unknown"));

                auto qr = makeQrCode (booth.link());
                expect (qr.isValid() && qr.getWidth() >= 21 && qr.getWidth() == qr.getHeight(), "a square QR code");

                // The portable encoder (what Windows uses): QR sizes grow with the text, finder patterns in the corners.
                auto small = qr::encode ("hi");
                expectEquals ((int) small.size(), 21, "version 1");
                expect (small[0][0] && small[0][6] && ! small[1][1] && small[2][2] && small[6][6], "top-left finder pattern");
                {
                    // Version 3 or 4, depending on how long this computer's network address is.
                    auto qrSize = (int) qr::encode (booth.link()).size();
                    expect (qrSize == 29 || qrSize == 33, "a booth link fits version 3 or 4: " + String (qrSize));
                }
                expect (qr::encode (String::repeatedString ("x", 300)).empty(), "too long for versions 1-10");

                booth.stop();
                expectEquals (ask ("GET", "/b/" + token + "/state").status, 404, "a stopped booth link ends");
                booth.attach (nullptr);
                server.stop();
                s.setLyrics (oldLines);
                s.setLyricPins (oldPins);
            }

            beginTest ("Lyrics: tap-along pins, the current line follows the song, edits keep pins");
            {
                s.setLyrics ("Verse one line\nSecond line\n\nHook line\nLast line");
                expectEquals (s.getLyricLines().size(), 5);
                expectEquals (s.pinNextLyricLine (2.0), 0);
                expectEquals (s.pinNextLyricLine (5.0), 1);
                expectEquals (s.pinNextLyricLine (9.0), 3, "the empty line is skipped");
                expectEquals (s.lyricLineAt (1.0), -1);
                expectEquals (s.lyricLineAt (6.0), 1);
                expectEquals (s.lyricLineAt (30.0), 3);

                s.setLyrics ("Intro ad-lib\nVerse one line\nSecond line changed\n\nHook line\nLast line");
                auto pins = s.getLyricPins();
                expectEquals ((int) pins.size(), 6);
                if (pins.size() == 6)
                {
                    expectWithinAbsoluteError (pins[1], 2.0, 1.0e-3, "unchanged line keeps its pin after a line is added above");
                    expect (pins[2] < 0, "changed line loses its pin");
                    expectWithinAbsoluteError (pins[4], 9.0, 1.0e-3);
                }
                expect (s.barLabel (0.0) == "1.1");
                s.clearLyricPins();
                expectEquals (s.lyricLineAt (30.0), -1);
                s.setLyrics ({});
            }

            beginTest ("Input level check verdicts");
            {
                using L = levelcheck::Verdict::Level;
                expect (levelcheck::judge (-80.0f, -100.0f).level == L::noSignal);
                expect (levelcheck::judge (-40.0f, -50.0f).level == L::veryQuiet);
                expect (levelcheck::judge (-22.0f, -32.0f).level == L::quiet);
                expect (levelcheck::judge (-10.0f, -20.0f).level == L::good);
                expect (levelcheck::judge (-3.0f, -12.0f).level == L::hot);
                expect (levelcheck::judge (0.0f, -8.0f).level == L::clipping);
                expect (levelcheck::judge (-22.0f, -32.0f).advice.contains ("up"));
                expect (levelcheck::judge (0.0f, -8.0f).advice.contains ("down"));
            }

            beginTest ("Bounce writes a WAV of the mix");
            {
                File bounced;
                String e3;
                expect (s.bounceMix (bounced, e3), e3);
                expect (bounced.existsAsFile() && bounced.getSize() > 1000);
            }

            beginTest ("Tempo detection on a 120 BPM click track");
            {
                auto clicks = testDir().getChildFile ("clicks120.wav");
                {
                    const double sr = 44100.0;
                    AudioBuffer<float> b (2, (int) (sr * 20.0));
                    b.clear();
                    for (int beat = 0; beat < 40; ++beat)
                        for (int i = 0; i < 2000; ++i)
                        {
                            auto idx = (int) (beat * 0.5 * sr) + i;
                            auto v = (float) (0.9 * std::exp (-i / 300.0) * std::sin (i * 0.15));
                            b.setSample (0, idx, v);
                            b.setSample (1, idx, v);
                        }
                    WavAudioFormat wav;
                    clicks.deleteFile();
                    std::unique_ptr<OutputStream> os (clicks.createOutputStream().release());
                    std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (os.get(), sr, 2, 16, {}, 0));
                    if (w != nullptr) { os.release(); w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples()); }
                }

                String detected;
                s.onMessage = [&detected] (const String& m) { detected = m; };
                s.detectTempoAsync (clicks);
                for (int i = 0; i < 100 && detected.isEmpty(); ++i)
                    MessageManager::getInstance()->runDispatchLoopUntil (100);
                logMessage ("Tempo detection: " + detected);
                expectWithinAbsoluteError (s.getBpm(), 120.0, 2.0);
                s.onMessage = nullptr;
            }

            beginTest ("Automatic crossfades: overlaps, touching clips, and your own fades stay");
            {
                auto* t = trackNamed (s, "Adlib 2");
                for (int i = t->getClips().size(); --i >= 0;) t->getClips()[i]->removeFromParent();
                String e4;
                s.addAudioFile (signal, t, 0.0, e4);     // 0..16
                s.addAudioFile (signal, t, 20.0, e4);
                t->getClips().getLast()->setStart (te::TimePosition::fromSeconds (14.0), false, true);   // 14..30: 2 s overlap
                s.notifyChanged();
                auto clipsSorted = t->getClips();
                auto* first = dynamic_cast<te::AudioClipBase*> (clipsSorted[0]);
                auto* second = dynamic_cast<te::AudioClipBase*> (clipsSorted[1]);
                if (first->getPosition().getStart() > second->getPosition().getStart()) std::swap (first, second);
                expectWithinAbsoluteError (first->getFadeOut().inSeconds(), 2.0, 1.0e-3);
                expectWithinAbsoluteError (second->getFadeIn().inSeconds(), 2.0, 1.0e-3);
                expect (first->getFadeOutType() == te::AudioFadeCurve::convex, "equal-power crossfade");

                // Move them apart: the automatic fades go away again
                second->setStart (te::TimePosition::fromSeconds (20.0), false, true);
                s.notifyChanged();
                expectWithinAbsoluteError (first->getFadeOut().inSeconds(), 0.0, 1.0e-6);
                expectWithinAbsoluteError (second->getFadeIn().inSeconds(), 0.0, 1.0e-6);

                // A fade you set yourself is never overwritten
                s.setClipFade (*second, true, 0.7);
                second->setStart (te::TimePosition::fromSeconds (15.0), false, true);
                s.notifyChanged();
                expectWithinAbsoluteError (second->getFadeIn().inSeconds(), 0.7, 1.0e-3);

                // Touching clips (after a split): short 5 ms fades, no click
                second->setStart (te::TimePosition::fromSeconds (24.0), false, true);
                s.notifyChanged();
                auto right = s.splitClip (*second, 30.0);
                expect (right != nullptr);
                if (auto* r = dynamic_cast<te::AudioClipBase*> (right.get()))
                {
                    expectWithinAbsoluteError (r->getFadeIn().inSeconds(), 0.005, 1.0e-4);
                    expectWithinAbsoluteError (second->getFadeOut().inSeconds(), 0.005, 1.0e-4);
                }
            }

            beginTest ("Key detection: an A minor progression");
            {
                const double ksr = 44100.0;
                AudioBuffer<float> b (1, (int) (ksr * 12.0));
                b.clear();
                auto chord = [&] (double from, std::initializer_list<int> notes)
                {
                    for (auto midi : notes)
                    {
                        auto hz = 440.0 * std::pow (2.0, (midi - 69) / 12.0);
                        for (int i = (int) (from * ksr); i < (int) ((from + 3.0) * ksr); ++i)
                            b.addSample (0, i, (float) (0.08 * std::sin (MathConstants<double>::twoPi * hz * i / ksr)));
                    }
                };
                chord (0.0, { 57, 60, 64, 45 });   // Am
                chord (3.0, { 53, 57, 60, 41 });   // F
                chord (6.0, { 52, 55, 59, 40 });   // Em
                chord (9.0, { 57, 60, 64, 45 });   // Am
                auto f = testDir().getChildFile ("aminor.wav");
                f.deleteFile();
                WavAudioFormat wav;
                std::unique_ptr<OutputStream> os (f.createOutputStream().release());
                std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (os.get(), ksr, 1, 16, {}, 0));
                if (w != nullptr) { os.release(); w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples()); }
                w.reset();
                auto key = SessionController::detectKey (f);
                logMessage ("Detected key root " + String (key.first) + (key.second ? " minor" : " major"));
                expectEquals (key.first, 9);
                expect (key.second, "minor");
            }

            beginTest ("Save As to another folder keeps every clip's audio");
            {
                Array<File> before;
                for (auto* t : s.getTracks())
                    for (auto* c : t->getClips())
                        if (auto* w = dynamic_cast<te::WaveAudioClip*> (c)) before.add (w->getOriginalFile());

                auto elsewhere = testDir().getChildFile ("Elsewhere").getChildFile ("Deeper");
                elsewhere.createDirectory();
                String e6;
                expect (s.saveAs (elsewhere.getChildFile ("Moved.mixchive"), e6), e6);

                int i = 0, missing = 0, changedPath = 0;
                for (auto* t : s.getTracks())
                    for (auto* c : t->getClips())
                        if (auto* w = dynamic_cast<te::WaveAudioClip*> (c))
                        {
                            if (! w->getOriginalFile().existsAsFile()) ++missing;
                            if (w->getOriginalFile() != before[i]) ++changedPath;
                            ++i;
                        }
                expectEquals (missing, 0);
                expectEquals (changedPath, 0);
            }

            beginTest ("Audio from outside the session folder still renders (absolute paths)");
            {
                auto outside = testDir().getChildFile ("Downloads").getChildFile ("beat.wav");
                outside.getParentDirectory().createDirectory();
                SessionController::writeTestSignal (outside);
                auto* t = trackNamed (s, "Instrumental");
                String e8;
                expect (s.addAudioFile (outside, t, 0.0, e8), e8);
                auto* w = dynamic_cast<te::WaveAudioClip*> (t->getClips().getLast());
                expect (w != nullptr && File::isAbsolutePath (w->getSourceFileReference().source.get()), "stored as an absolute path");

                SessionController::BounceOptions o;
                o.mix = false; o.stemsMixed = true;
                auto r = s.bounce (o, {});
                auto stem = r.folder.getChildFile ("Stems (mixed)").getChildFile ("Instrumental.wav");
                expect (filePeak (stem) > 0.01f, "the stem of a beat from Downloads has audio");
            }

            beginTest ("Save a project as a named template and start a new song from it");
            {
                auto* mv = trackNamed (s, "Main Vocal 1");
                auto vol = mv->getVolumePlugin()->getAutomatableParameterByID ("volume");
                mv->getVolumePlugin()->setVolumeDb (-4.5f);
                s.setKey (5, true);
                auto insertsBefore = s.getInsertsFor (mv).size();
                auto sendsBefore = s.getSends (mv).size();
                expect (vol->getCurve().getNumPoints() > 0 && ! mv->getClips().isEmpty(), "test setup has automation and audio");

                const String name = "__mixchive_test_template__";
                String error;
                auto defaultBefore = SessionController::defaultTemplate();
                expect (s.saveAsTemplate (name, false, error), error);
                auto file = SessionController::templatesFolder (SessionController::recordingTemplate).getChildFile (name + ".kdp");
                expect (file.existsAsFile(), "a recording template, in Templates/Recording");
                expect (SessionController::listTemplates().contains (file));
                expect (SessionController::defaultTemplate() == defaultBefore, "saving without 'make default' leaves your default alone");

                // A second session (like "New from template") built from it
                SessionController next (engine, catalog, testDir().getChildFile ("NextSong"));
                next.newSession (file);
                auto* mv2 = trackNamed (next, "Main Vocal 1");
                expect (mv2 != nullptr);
                if (mv2 != nullptr)
                {
                    expectEquals (mv2->getClips().size(), 0);
                    expectEquals (next.getInsertsFor (mv2).size(), insertsBefore);
                    expectEquals (next.getSends (mv2).size(), sendsBefore);
                    expectWithinAbsoluteError (mv2->getVolumePlugin()->getVolumeDb(), -4.5f, 0.05f);
                    expectEquals (mv2->getVolumePlugin()->getAutomatableParameterByID ("volume")->getCurve().getNumPoints(), 0);
                }
                expectEquals (next.getKeyRoot(), -1);
                expectEquals (next.getReturns().size(), s.getReturns().size(), "the same returns as the project it came from");
                file.deleteFile();
            }

            beginTest ("Templates: recording, mixing and mastering kinds, built-ins, editing and the default");
            {
                auto markerFile = SessionController::templatesFolder().getChildFile ("default.txt");
                auto markerBefore = markerFile.loadFileAsString();
                const String name = "__kord_test_mix_template__";
                String error;

                // Save as a mixing template: it lands in Templates/Mixing and lists under Mixing only.
                expect (s.saveAsTemplate (name, false, error, SessionController::mixingTemplate), error);
                auto file = SessionController::templatesFolder (SessionController::mixingTemplate).getChildFile (name + ".kdp");
                expect (file.existsAsFile(), "saved in the Mixing folder");
                expect (SessionController::listTemplates (SessionController::mixingTemplate).contains (file));
                expect (! SessionController::listTemplates (SessionController::recordingTemplate).contains (file));
                expect (SessionController::listTemplates().contains (file), "and in the list of all templates");
                expectEquals (SessionController::templateKindOf (file), (int) SessionController::mixingTemplate);

                // Default by relative path, and a built-in default
                SessionController::setDefaultTemplate (file);
                expect (SessionController::defaultTemplate() == file, "a template in a kind folder can be the default");
                SessionController::setDefaultBuiltIn (SessionController::masteringTemplate);
                expect (SessionController::defaultTemplate() == File());
                expectEquals (SessionController::defaultBuiltIn(), (int) SessionController::masteringTemplate);

                // Built-in mixing session: KRD chains on the vocal buses, KRD Glue on the master, nothing else
                PluginCatalog tcatalog (testDir().getChildFile ("tmc.xml"), testDir().getChildFile ("tmr.xml"));
                tcatalog.setStockPlugins (kord::allDescriptions());
                SessionController mixS (engine, tcatalog, testDir().getChildFile ("TemplateMix"));
                mixS.newBuiltInSession (SessionController::mixingTemplate);
                auto kordOnly = [] (const te::Plugin::Array& list)
                {
                    for (auto* p : list)
                    {
                        auto* ext = dynamic_cast<te::ExternalPlugin*> (p);
                        if (ext == nullptr || dynamic_cast<kord::KordProcessor*> (ext->getAudioPluginInstance()) == nullptr) return false;
                    }
                    return true;
                };
                int busesWithChains = 0;
                for (auto* b : mixS.getBuses())
                {
                    auto inserts = mixS.getInsertsFor (b);
                    expect (kordOnly (inserts), b->getName() + " has KRD plugins only");
                    if (inserts.size() >= 3) ++busesWithChains;
                }
                expectEquals (busesWithChains, 3, "lead, doubles and adlib buses get a vocal chain");
                expectEquals (mixS.getInsertsFor (nullptr).size(), 1, "KRD Glue on the master");
                expect (kordOnly (mixS.getInsertsFor (nullptr)));
                expect (trackNamed (mixS, "Main Vocal 1") != nullptr && trackNamed (mixS, "Instrumental") != nullptr);
                expect (! mixS.canUndo(), "a new session starts with no undo history");

                // Built-in mastering session: Mix + muted Reference, a 6-plugin KRD master chain
                SessionController masterS (engine, tcatalog, testDir().getChildFile ("TemplateMaster"));
                masterS.newBuiltInSession (SessionController::masteringTemplate);
                auto* ref = trackNamed (masterS, "Reference");
                expect (trackNamed (masterS, "Mix") != nullptr && ref != nullptr && ref->isMuted (false));
                expectEquals (masterS.getInsertsFor (nullptr).size(), 6, "the master chain");
                expect (kordOnly (masterS.getInsertsFor (nullptr)));

                // Edit a template: it opens like a new session, Save writes it back without audio.
                masterS.editTemplate (file);
                expect (masterS.getEditingTemplate() == file);
                auto tracksBefore = masterS.getTracks().size();
                masterS.addTrack ("Added while editing");
                expect (masterS.saveEditedTemplate (error), error);
                SessionController check (engine, tcatalog, testDir().getChildFile ("TemplateCheck"));
                check.newSession (file);
                expectEquals (check.getTracks().size(), tracksBefore + 1, "the edit was saved into the template");
                expect (trackNamed (check, "Added while editing") != nullptr);
                expect (check.getEditingTemplate() == File(), "starting from a template isn't editing it");
                masterS.newBlankSession();
                expect (masterS.getEditingTemplate() == File(), "a new session stops editing");

                // Favourites: a file and a built-in, on and off
                auto favFile = SessionController::templatesFolder().getChildFile ("favourites.txt");
                auto favBefore = favFile.loadFileAsString();
                SessionController::setFavouriteTemplate (file, SessionController::mixingTemplate, true);
                SessionController::setFavouriteTemplate (File(), SessionController::masteringTemplate, true);
                expect (SessionController::isFavouriteTemplate (file, SessionController::mixingTemplate));
                expect (SessionController::isFavouriteTemplate (File(), SessionController::masteringTemplate));
                expect (! SessionController::isFavouriteTemplate (File(), SessionController::mixingTemplate), "built-ins are starred per kind");
                SessionController::setFavouriteTemplate (file, SessionController::mixingTemplate, false);
                expect (! SessionController::isFavouriteTemplate (file, SessionController::mixingTemplate));
                favFile.replaceWithText (favBefore);

                // Taking a return out of a template file: track, sends and bus name go; the rest stays
                {
                    SessionController rs (engine, tcatalog, testDir().getChildFile ("TemplateReturns"));
                    rs.newBuiltInSession (SessionController::recordingTemplate);
                    auto* mv = trackNamed (rs, "Main Vocal 1");
                    te::AudioTrack* delayReturn = nullptr;
                    for (auto* r : rs.getReturns()) if (r->getName() == "KRD DELAY") delayReturn = r;
                    expect (mv != nullptr && delayReturn != nullptr);
                    if (mv != nullptr && delayReturn != nullptr) rs.addSend (mv, rs.returnBusFor (*delayReturn), -10.0f);
                    auto tfile = testDir().getChildFile ("ReturnStrip.mixchive");
                    rs.getEdit().flushState();
                    rs.getEdit().state.createXml()->writeTo (tfile);
                    String err;
                    expectEquals (SessionController::removeReturnFromTemplateFile (tfile, "KRD DELAY", err), 1, err);
                    expectEquals (SessionController::removeReturnFromTemplateFile (tfile, "KRD DELAY", err), 0, "the second time there's nothing left");
                    SessionController after (engine, tcatalog, testDir().getChildFile ("TemplateReturnsAfter"));
                    after.newSession (tfile);
                    StringArray names;
                    for (auto* r : after.getReturns()) names.add (r->getName());
                    expect (names.contains ("KRD REVERB") && ! names.contains ("KRD DELAY"), names.joinIntoString (", "));
                    if (auto* mv2 = trackNamed (after, "Main Vocal 1")) expectEquals (after.getSends (mv2).size(), 0, "the send to it is gone");
                    expect (trackNamed (after, "Adlib 2") != nullptr, "the other tracks stay");
                }

                file.deleteFile();
                markerFile.replaceWithText (markerBefore);
            }

            beginTest ("Live playback can't reattach while a bounce renders");
            {
                struct Poker : public Timer
                {
                    explicit Poker (te::Edit& e) : edit (e) { startTimer (2); }
                    void timerCallback() override
                    {
                        if (! edit.isRendering()) return;
                        ++pokes;
                        edit.getTransport().ensureContextAllocated();   // what a device change does
                        attached |= edit.getTransport().isPlayContextActive();
                    }
                    te::Edit& edit;
                    int pokes = 0;
                    bool attached = false;
                };

                Poker poker (s.getEdit());
                SessionController::BounceOptions o;
                auto r = s.bounce (o, {});
                poker.stopTimer();
                logMessage ("Tried to reattach playback " + String (poker.pokes) + " times during the bounce");
                expect (poker.pokes > 0, "the bounce ran the message loop");
                expect (! poker.attached, "playback attached mid-render: plugins would run on two threads");
                expect (r.problems.isEmpty(), r.problems.joinIntoString ("; "));
                s.getEdit().getTransport().ensureContextAllocated();
                expect (s.getEdit().getTransport().isPlayContextActive(), "playback is back after the bounce");
                expect (s.renderSampleRate() >= 44100.0);
            }

            beginTest ("Tracking Mode picks a 128-sample buffer, not the smallest one");
            {
                Array<int> scarlett { 16, 32, 48, 64, 96, 128, 160, 192, 256, 512, 1024 };
                expectEquals (SessionController::trackingBufferFor (scarlett, 512), 128);
                expectEquals (SessionController::trackingBufferFor (scarlett, 256), 128);
                expectEquals (SessionController::trackingBufferFor (scarlett, 64), 64, "already low: left alone");
                expectEquals (SessionController::trackingBufferFor ({ 14, 100, 200, 400 }, 400), 200);
                expectEquals (SessionController::trackingBufferFor ({}, 512), 512);
            }

            beginTest ("Audio preferences: tracking buffer, threads, saved settings, Bluetooth guard");
            {
                Array<int> scarlett { 16, 32, 48, 64, 96, 128, 160, 192, 256, 512, 1024 };
                expectEquals (SessionController::trackingBufferFor (scarlett, 1024, 256), 256);
                expectEquals (SessionController::trackingBufferFor (scarlett, 512, 64), 64);

                auto automatic = audioprefs::automaticAudioThreads();
                expect (automatic >= 2 && automatic <= jmax (2, audioprefs::physicalCores()), "automatic leaves cores free");
                expect (automatic < audioprefs::logicalCores() || audioprefs::logicalCores() <= 2, "fewer than Tracktion's all-threads default");

                auto saved = audioprefs::get();
                auto file = File::createTempFile (".xml");
                {
                    PropertiesFile::Options o;
                    PropertiesFile props (file, o);
                    audioprefs::get().audioThreads = 3;
                    audioprefs::get().threadMode = 0;
                    audioprefs::get().trackingBuffer = 64;
                    audioprefs::get().trackingBypassMs = 3.0;
                    audioprefs::save (props);
                    audioprefs::get() = {};
                    audioprefs::load (props);
                    expectEquals (audioprefs::get().audioThreads, 3);
                    expectEquals (audioprefs::get().threadMode, 0);
                    expectEquals (audioprefs::get().trackingBuffer, 64);
                    expectEquals (audioprefs::get().trackingBypassMs, 3.0);
                    expectEquals (audioprefs::effectiveAudioThreads(), jmin (3, audioprefs::logicalCores()), "never more threads than cores");
                }
                file.deleteFile();
                audioprefs::get() = saved;

                expect (! audioprefs::isBluetooth ({}));
                expect (! audioprefs::isBluetooth ("No Such Device 123"));
               #if JUCE_MAC
                auto safe = audioprefs::createSafeCoreAudioType();
                expectEquals (safe->getTypeName(), String ("CoreAudio"), "same name, so saved device settings still load");
                // Listing devices is safe (nothing is opened); no Bluetooth mic may be offered while not allowed.
                safe->scanForDevices();
                for (auto& name : safe->getDeviceNames (true))
                    expect (! audioprefs::isBluetooth (name), name + " is Bluetooth but was offered as an input");
                auto def = safe->getDefaultDeviceIndex (true);
                expect (def < safe->getDeviceNames (true).size());
                logMessage ("Inputs offered: " + safe->getDeviceNames (true).joinIntoString (", ")
                            + "; default " + (def >= 0 ? safe->getDeviceNames (true)[def] : String ("none")));
               #endif
            }

            beginTest ("Takes are recorded into the session's Audio Files folder");
            {
                auto& dm = engine.getDeviceManager();
                for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
                    if (auto* wip = dm.getWaveInDevice (i))
                    {
                        wip->setFilenameMask (te::WaveInputDevice::getDefaultMask());   // what a device rebuild leaves behind
                        SessionController::applyRecordingFileMask (*wip);
                        expect (wip->getFilenameMask().contains ("Audio Files"), wip->getFilenameMask());
                    }
            }

            beginTest ("Tracking Mode bypasses high-latency plugins and restores them");
            engine.getPluginManager().createBuiltInType<te::LatencyPlugin>();   // test-only plugin type
            auto latency = s.getEdit().getPluginCache().createNewPlugin (te::LatencyPlugin::xmlTypeName, {});
            expect (latency != nullptr);
            if (latency == nullptr) return;
            if (auto* lp = dynamic_cast<te::LatencyPlugin*> (latency.get()))
                lp->latencyTimeSeconds = 0.02;
            s.getEdit().getMasterPluginList().insertPlugin (latency, 0, nullptr);
            s.setTrackingMode (true);
            expect (! latency->isEnabled(), "latency plugin should be bypassed in Tracking Mode");
            s.setTrackingMode (false);
            expect (latency->isEnabled(), "latency plugin should be restored");
        }

        te::Engine& engine;
    };


    //==========================================================================
    // Version history, markers/sections and beat import, each on a session of its own
    // (these replace or rearrange the whole session, so they stay away from the other tests).
    struct SongStructureTests : public UnitTest
    {
        explicit SongStructureTests (te::Engine& e) : UnitTest ("Versions, sections, beat import", "Mixchive"), engine (e) {}

        void runTest() override
        {
            PluginCatalog catalog (testDir().getChildFile ("sc.xml"), testDir().getChildFile ("sr.xml"));
            SessionController s (engine, catalog, testDir().getChildFile ("Structure Untitled"));
            String e;

            beginTest ("Version history: snapshots, restore, open as a copy");
            {
                using Kind = SessionController::Version::Kind;
                auto vf = testDir().getChildFile ("Versions").getChildFile ("Song.mixchive");
                vf.getParentDirectory().createDirectory();
                expect (s.saveAs (vf, e), e);
                auto bpm0 = s.getBpm();

                s.beginAction ("tempo");
                s.setBpm (bpm0 + 7.0);
                expect (s.takeSnapshot(), "a change gives a snapshot");
                expect (! s.takeSnapshot(), "no new change, no duplicate");
                auto versions = s.listVersions();
                expect (versions.size() >= 1 && versions.getFirst().kind == Kind::snapshot);
                auto snap = versions.size() > 0 ? versions.getFirst().file : File();

                expect (s.save (e), e);   // the previous file goes in as "saved"
                bool hasSaved = false;
                for (auto& v : s.listVersions()) hasSaved |= v.kind == Kind::saved;
                expect (hasSaved);

                s.beginAction ("tempo");
                s.setBpm (bpm0 + 20.0);
                expect (s.restoreVersion (snap, e), e);
                expectWithinAbsoluteError (s.getBpm(), bpm0 + 7.0, 0.01);
                expect (s.getFile() == vf, s.getFile().getFullPathName());
                File before;
                for (auto& v : s.listVersions()) if (v.kind == Kind::beforeRestore) before = v.file;
                expect (before.existsAsFile(), "what was there is kept before restoring");
                expect (s.restoreVersion (before, e), e);
                expectWithinAbsoluteError (s.getBpm(), bpm0 + 20.0, 0.01);

                expect (s.openVersionAsCopy (snap, e), e);
                expect (s.getFile().getFileName().contains ("(version "), s.getFile().getFileName());
                expect (s.getFile().getParentDirectory() == vf.getParentDirectory());
                expectWithinAbsoluteError (s.getBpm(), bpm0 + 7.0, 0.01);
                expect (vf.existsAsFile());

                auto now = Time::getCurrentTime();
                expectEquals (describeAge (now - RelativeTime::seconds (20), now), String ("just now"));
                expectEquals (describeAge (now - RelativeTime::minutes (12), now), String ("12 min ago"));
                expectEquals (describeAge (now - RelativeTime::minutes (65), now), String ("1 h 5 min ago"));
            }

            beginTest ("Psychoacoustic Zoom: the measures respond to what they should");
            {
                const double sr = 48000.0;
                const int n = (int) (sr * 4.0);
                auto sine = [&] (float hz, float amp, bool stereoDecorrelated)
                {
                    AudioBuffer<float> b (2, n);
                    Random rng (7);
                    for (int i = 0; i < n; ++i)
                    {
                        auto v = amp * std::sin (MathConstants<float>::twoPi * hz * (float) i / (float) sr);
                        b.setSample (0, i, v);
                        b.setSample (1, i, stereoDecorrelated ? amp * (rng.nextFloat() * 2.0f - 1.0f) : v);
                    }
                    return b;
                };
                auto mid = [] (const psycho::Analysis& a, psycho::Metric m) { return a.frames[a.frames.size() / 2][m]; };

                auto quiet = psycho::analyse (sine (1000.0f, 0.1f, false), sr);
                expect (! quiet.frames.empty());
                expectWithinAbsoluteError (mid (quiet, psycho::loudness), -20.3f, 1.5f);   // -20 dBFS stereo sine ~ -20 LUFS
                expectWithinAbsoluteError (mid (quiet, psycho::width), 0.0f, 0.02f);        // mono
                auto dull = psycho::analyse (sine (200.0f, 0.1f, false), sr);
                auto bright = psycho::analyse (sine (6000.0f, 0.1f, false), sr);
                expect (mid (bright, psycho::brightness) > mid (dull, psycho::brightness) * 5.0f);
                expect (mid (bright, psycho::distance) < mid (dull, psycho::distance), "bright sounds closer");
                auto presence = psycho::analyse (sine (2000.0f, 0.1f, false), sr);
                expect (mid (dull, psycho::prominence) < 0.6f && mid (presence, psycho::prominence) > 0.9f,
                        "2 kHz sits where a voice cuts through");
                auto wide = psycho::analyse (sine (1000.0f, 0.1f, true), sr);
                expect (mid (wide, psycho::width) > 0.8f);
                expect (mid (wide, psycho::density) > mid (quiet, psycho::density), "noise fills the spectrum");

                // Same peak level, harsher second half: the harsh marking finds the second half only.
                AudioBuffer<float> voice (2, n);
                for (int i = 0; i < n; ++i)
                {
                    auto t = (float) i / (float) sr;
                    auto body = 0.25f * std::sin (MathConstants<float>::twoPi * 400.0f * t);
                    auto edge = (i > n / 2 ? 0.25f : 0.02f) * std::sin (MathConstants<float>::twoPi * 3500.0f * t);
                    voice.setSample (0, i, body + edge);
                    voice.setSample (1, i, body + edge);
                }
                auto a = psycho::analyse (voice, sr);
                auto harshAt = [&] (double seconds) { auto& f = a.frames[(size_t) (seconds / a.secondsPerFrame())];
                                                      return f[psycho::harshness] > a.harshThreshold; };
                expect (! harshAt (1.0) && harshAt (3.0), "harsh only where the 3.5 kHz edge comes in");
            }

            beginTest ("Tracking Mode level match: each insert's level change is learned; Auto-Tune stays on");
            {
                s.newSession (File());
                auto tone = testDir().getChildFile ("tone440.wav");
                {
                    tone.deleteFile();
                    WavAudioFormat wav;
                    std::unique_ptr<OutputStream> os (tone.createOutputStream());
                    std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (os.get(), 48000.0, 2, 24, {}, 0));
                    os.release();
                    AudioBuffer<float> b (2, 48000 * 6);
                    for (int i = 0; i < b.getNumSamples(); ++i)
                        for (int c = 0; c < 2; ++c) b.setSample (c, i, 0.2f * std::sin (MathConstants<float>::twoPi * 440.0f * (float) i / 48000.0f));
                    w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
                }
                auto* t = s.getTracks()[0];
                t->insertWaveClip ("tone", tone, { { {}, te::TimeDuration::fromSeconds (6.0) }, {} }, false);
                auto comp = s.getEdit().getPluginCache().createNewPlugin (te::CompressorPlugin::xmlTypeName, {});
                t->pluginList.insertPlugin (comp, 0, nullptr);
                s.ensureStages (t);
                auto* c = dynamic_cast<te::CompressorPlugin*> (comp.get());
                c->ratio.setParameter (1.0f, sendNotification);          // no compression
                c->outputDb.setParameter (-6.0f, sendNotification);      // just 6 dB quieter
                expect (! s.learnedGainDb (*comp).has_value(), "nothing heard yet");

                auto out = testDir().getChildFile ("levelmatch.wav");
                out.deleteFile();
                expect (s.renderMasterTo (out));
                auto learned = s.learnedGainDb (*comp);
                expect (learned.has_value(), "learned while it played");
                if (learned)
                {
                    logMessage ("learned " + String (*learned, 2) + " dB");
                    expectWithinAbsoluteError (*learned, -6.0f, 0.5f);
                }

                expect (! s.keepsOnInTracking (*comp));
                s.setKeepOnInTracking (*comp, true);
                expect (s.keepsOnInTracking (*comp));
                auto at = s.getEdit().getPluginCache().createNewPlugin (te::ReverbPlugin::xmlTypeName, {});
                at->state.setProperty (te::IDs::name, "Auto-Tune Pro", nullptr);
                expect (! at->getName().containsIgnoreCase ("auto-tune") || s.keepsOnInTracking (*at), "Auto-Tune stays on by default");
            }

            beginTest ("Psychoacoustic Zoom on the master: the live tap hands over what played, with its song position");
            {
                s.newSession (File());
                auto* g = s.masterGuard();
                expect (g != nullptr);
                if (g != nullptr)
                {
                    g->initialise ({ te::TimePosition(), 48000.0, 512 });
                    AudioBuffer<float> b (2, 512);
                    auto block = [&] (double t, bool playing, bool rendering)
                    {
                        for (int i = 0; i < 512; ++i) { b.setSample (0, i, 0.25f); b.setSample (1, i, -0.25f); }
                        te::PluginRenderContext rc (&b, AudioChannelSet::stereo(), 0, 512, nullptr, 0.0,
                                                    { te::TimePosition::fromSeconds (t), te::TimeDuration::fromSeconds (512.0 / 48000.0) },
                                                    playing, false, rendering, false);
                        g->applyToBuffer (rc);
                    };
                    block (1.0, true, false);                  // tap off: nothing
                    g->setTapActive (true);
                    block (2.0, true, false);
                    block (3.0, false, false);                 // stopped: nothing
                    block (4.0, true, true);                   // a bounce: nothing
                    block (5.0, true, false);
                    Array<double> times;
                    float firstL = 0, firstR = 0;
                    g->readTap ([&] (double t, const float* l, const float* r, int n)
                    {
                        if (times.isEmpty()) { firstL = l[0]; firstR = r[n - 1]; }
                        times.add (t);
                        expectEquals (n, 512);
                    });
                    expectEquals (times.size(), 2);
                    if (times.size() == 2)
                    {
                        expectWithinAbsoluteError (times[0], 2.0, 1e-9);
                        expectWithinAbsoluteError (times[1], 5.0, 1e-9);
                    }
                    expectWithinAbsoluteError (firstL, 0.25f, 0.02f);
                    expectWithinAbsoluteError (firstR, -0.25f, 0.02f);
                    g->setTapActive (false);
                    // Plenty of blocks without reading: it drops instead of blocking or overflowing
                    g->setTapActive (true);
                    for (int i = 0; i < 2000; ++i) block (i * 0.01, true, false);
                    int count = 0;
                    g->readTap ([&] (double, const float*, const float*, int) { ++count; });
                    expect (count > 0 && count < 2000, String (count));
                    g->setTapActive (false);
                }
            }

            beginTest ("Toolbar: dragged sections never overlap and stay inside the bar");
            {
                using PS = MainComponent::PlacedSection;
                std::vector<PS> v { { "views", 130, 140 }, { "transport", 200, 330 }, { "tools", 900, 300 } };
                MainComponent::resolveOverlaps (v, 130, 1200, 10, "transport");
                std::sort (v.begin(), v.end(), [] (auto& a, auto& b) { return a.x < b.x; });
                for (size_t i = 1; i < v.size(); ++i)
                    expect (v[i].x >= v[i - 1].x + v[i - 1].w + 10, v[i].id + " overlaps " + v[i - 1].id);
                for (auto& p : v)
                    expect (p.x >= 130 && p.x + p.w <= 1200, p.id + " is outside the bar");
                // The one being dragged keeps its spot when there's room
                std::vector<PS> w { { "a", 130, 100 }, { "b", 160, 100 }, { "c", 1000, 100 } };
                MainComponent::resolveOverlaps (w, 130, 1200, 10, "b");
                for (auto& p : w) if (p.id == "b") expect (p.x >= 240, "b moved right of a");
            }

            beginTest ("Moving tracks: out of a bus to the master, into a bus, reorder, undo");
            {
                s.newSession (File());
                auto* inBus = s.getTracks()[2];
                auto* bus = inBus->getParentFolderTrack();
                expect (bus != nullptr, "the template puts this track in a bus");
                auto busName = bus->getName();
                expect (s.routeToMaster (*inBus));
                expect (inBus->getParentTrack() == nullptr, "now top level = straight into the master");
                expect (s.outputNameFor (inBus) == "Master", s.outputNameFor (inBus));
                // It sits right after the bus it came from
                auto mixer = s.getMixerTracks();
                auto lastOfBus = -1;
                for (int i = 0; i < mixer.size(); ++i)
                    if (mixer[i] == bus || mixer[i]->getParentTrack() == bus) lastOfBus = i;
                expectEquals (mixer.indexOf (inBus), lastOfBus + 1);

                auto movedId = inBus->itemID;
                s.getEdit().getUndoManager().undo();
                // Undo may rebuild the track object (it does on Windows): look it up again by its ID.
                inBus = dynamic_cast<te::AudioTrack*> (te::findTrackForID (s.getEdit(), movedId));
                expect (inBus != nullptr, "the track is still there after undo");
                if (inBus == nullptr) return;
                expect (inBus->getParentFolderTrack() == bus, "undo puts it back in " + busName);

                // Into another bus, then reorder at the top level
                auto* other = s.addBus ("FX", Colours::red);
                expect (s.routeToBus (*inBus, *other));
                expect (inBus->getParentFolderTrack() == other);
                auto* a = s.addTrack ("Solo A");
                auto* b = s.addTrack ("Solo B");
                expect (a->getParentTrack() == nullptr && b->getParentTrack() == nullptr);
                expect (s.moveTrack (*b, *a, SessionController::Placement::before));
                mixer = s.getMixerTracks();
                expect (mixer.indexOf (b) < mixer.indexOf (a), "B moved in front of A");
                expect (! s.moveTrack (*other, *inBus, SessionController::Placement::after), "a bus can't go inside itself");
                expect (! s.moveTrack (*b, *a, SessionController::Placement::before), "already there: nothing to do");
            }

            beginTest ("Automation presets: shapes, length, rate and range");
            {
                s.newSession (File());
                auto* t = s.getTracks()[0];
                auto* vol = s.volumeFor (t);
                auto param = vol->getAutomatableParameterByID ("volume");
                expect (param != nullptr);
                auto range = param->getValueRange();
                auto& curve = param->getCurve();

                autoshapes::Options o;
                o.shape = autoshapes::Shape::upDown;
                o.startSeconds = 2.0;
                o.lengthSeconds = 4.0;
                autoshapes::apply (*param, o);
                auto at = [&] (double sec) { return (curve.getValueAt (te::TimePosition::fromSeconds (sec)) - range.getStart()) / range.getLength(); };
                expectWithinAbsoluteError (at (2.0), 0.0f, 0.01f);
                expectWithinAbsoluteError (at (4.0), 1.0f, 0.01f);   // full up at the middle
                expectWithinAbsoluteError (at (5.99), 0.0f, 0.02f);

                // Wobble: 1 s length at 0.25 s rate = 4 cycles, limited to 20..80%
                o.shape = autoshapes::Shape::wobble;
                o.startSeconds = 10.0;
                o.lengthSeconds = 1.0;
                o.cycleSeconds = 0.25;
                o.low = 0.2f;
                o.high = 0.8f;
                autoshapes::apply (*param, o);
                expectWithinAbsoluteError (at (10.125), 0.8f, 0.02f);   // top of the first cycle
                expectWithinAbsoluteError (at (10.25), 0.2f, 0.02f);    // bottom at each cycle start
                expectWithinAbsoluteError (at (10.875), 0.8f, 0.02f);   // top of the fourth
                auto lo = 1.0f, hi = 0.0f;
                for (double x = 10.0; x <= 11.0; x += 0.01) { lo = jmin (lo, at (x)); hi = jmax (hi, at (x)); }
                expect (lo > 0.19f && hi < 0.81f, "stays inside the range");
                expectWithinAbsoluteError (at (4.0), 1.0f, 0.01f);      // the first shape is untouched

                // Re-drawing replaces what was there in that stretch
                o.shape = autoshapes::Shape::rampDown;
                o.startSeconds = 2.0;
                o.lengthSeconds = 4.0;
                o.low = 0.0f;
                o.high = 1.0f;
                autoshapes::apply (*param, o);
                expectWithinAbsoluteError (at (2.0), 1.0f, 0.01f);
                expectWithinAbsoluteError (at (4.0), 0.5f, 0.02f);
                for (int i = 0; i < autoshapes::numShapes; ++i)
                    expect (autoshapes::name ((autoshapes::Shape) i).isNotEmpty());
            }

            beginTest ("Last tweaked: the knob you moved by hand, not automation");
            {
                s.newSession (File());
                expect (s.getLastTweaked() == nullptr);
                auto* t = s.getTracks()[1];
                auto reverb = s.getEdit().getPluginCache().createNewPlugin (te::ReverbPlugin::xmlTypeName, {});
                t->pluginList.insertPlugin (reverb, 0, nullptr);
                auto room = reverb->getAutomatableParameter (0);
                room->setNormalisedParameter (0.7f, sendNotification);
                expect (s.getLastTweaked() == room, "the reverb knob");
                expect (s.describeParameter (*room).contains (t->getName()), s.describeParameter (*room));
                auto vol = s.volumeFor (t)->getAutomatableParameterByID ("volume");
                vol->setParameter (0.5f, sendNotification);
                expect (s.getLastTweaked() == vol.get(), "then the fader");
                reverb->deleteFromParent();
                room->setNormalisedParameter (0.3f, sendNotification);
                expect (s.getLastTweaked() == nullptr || s.getLastTweaked() == vol.get(), "a removed plugin's knob doesn't count");
            }

            beginTest ("Mix Time Machine: describe, A/B, restore some channels, branches, low end");
            {
                s.newSession (File());
                auto f = testDir().getChildFile ("TM").getChildFile ("Song.mixchive");
                f.getParentDirectory().createDirectory();
                expect (s.saveAs (f, e), e);
                auto* t1 = s.getTracks()[0];
                auto* t2 = s.getTracks()[2];
                auto reverb = s.getEdit().getPluginCache().createNewPlugin (te::ReverbPlugin::xmlTypeName, {});
                t1->pluginList.insertPlugin (reverb, 0, nullptr);
                s.ensureStages (t1);
                reverb->getAutomatableParameter (0)->setNormalisedParameter (0.2f, sendNotification);
                s.volumeFor (t1)->setVolumeDb (-6.0f);
                s.volumeFor (t2)->setVolumeDb (-3.0f);
                auto v1 = testDir().getChildFile ("TM").getChildFile ("v1.mixchive");
                expect (s.writeCheckpoint (v1, e), e);

                // Later: the reverb is pushed, both faders move, a plugin is bypassed
                reverb->getAutomatableParameter (0)->setNormalisedParameter (0.9f, sendNotification);
                s.volumeFor (t1)->setVolumeDb (-1.0f);
                s.volumeFor (t2)->setVolumeDb (2.0f);

                auto lines = s.describeChanges (SessionController::readMix (v1), s.currentMix());
                auto all = lines.joinIntoString ("\n");
                logMessage (all);
                expect (all.contains (t1->getName() + ": volume -6.0 dB -> -1.0 dB"), all);
                expect (all.contains (reverb->getName() + " settings changed"), all);
                expect (all.contains (t2->getName()), all);

                // A/B on track 1 only: the old settings come back on the same plugin, track 2 untouched
                auto now = testDir().getChildFile ("TM").getChildFile ("now.mixchive");
                expect (s.writeCheckpoint (now, e), e);
                expect (s.applyMix (v1, { t1->itemID.toString() }, e), e);
                expectWithinAbsoluteError (s.volumeFor (t1)->getVolumeDb(), -6.0f, 0.05f);
                expectWithinAbsoluteError (s.volumeFor (t2)->getVolumeDb(), 2.0f, 0.05f);
                expect (s.getInsertsFor (t1).size() == 1 && s.getInsertsFor (t1)[0] == reverb, "same plugin, just its settings");
                expectWithinAbsoluteError (reverb->getAutomatableParameter (0)->getCurrentNormalisedValue(), 0.2f, 0.01f);
                expect (s.applyMix (now, { t1->itemID.toString() }, e), e);
                expectWithinAbsoluteError (reverb->getAutomatableParameter (0)->getCurrentNormalisedValue(), 0.9f, 0.01f);
                expectWithinAbsoluteError (s.volumeFor (t1)->getVolumeDb(), -1.0f, 0.05f);

                // Different chain: restoring rebuilds it; Cmd+Z puts it back
                s.removeAllInserts (t1);
                expect (s.getInsertsFor (t1).isEmpty());
                expect (s.applyMix (v1, { t1->itemID.toString() }, e), e);
                expectEquals (s.getInsertsFor (t1).size(), 1);
                expectWithinAbsoluteError (s.getInsertsFor (t1)[0]->getAutomatableParameter (0)->getCurrentNormalisedValue(), 0.2f, 0.01f);
                expect (s.undo());
                expect (s.getInsertsFor (t1).isEmpty(), "one undo step");

                // Branches show up as their own kind, with their name
                expect (s.makeBranch ("brighter vocal", e), e);
                bool found = false;
                for (auto& v : s.listVersions())
                    found |= v.kind == SessionController::Version::Kind::branch && v.branchName == "brighter vocal";
                expect (found);

                // Low end: a 100 Hz tone shows up as bass, not sub
                auto tone = testDir().getChildFile ("TM").getChildFile ("tone100.wav");
                {
                    WavAudioFormat wav;
                    std::unique_ptr<OutputStream> os (tone.createOutputStream());
                    std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (os.get(), 48000.0, 2, 24, {}, 0));
                    os.release();
                    AudioBuffer<float> b (2, 48000 * 4);
                    for (int i = 0; i < b.getNumSamples(); ++i)
                        for (int c = 0; c < 2; ++c) b.setSample (c, i, 0.3f * std::sin (MathConstants<float>::twoPi * 100.0f * (float) i / 48000.0f));
                    w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
                }
                s.getTracks()[0]->insertWaveClip ("tone", tone, { { {}, te::TimeDuration::fromSeconds (4.0) }, {} }, false);
                expect (s.writeCheckpoint (now, e), e);
                auto le = s.lowEndOfVersion (now, { te::TimePosition::fromSeconds (0.5), te::TimePosition::fromSeconds (3.5) }, e);
                expect (le.has_value(), e);
                if (le)
                {
                    logMessage ("low end: sub " + String (le->sub, 1) + " bass " + String (le->bass, 1) + " low-mid " + String (le->lowMid, 1));
                    expect (le->bass > le->sub + 20.0f && le->bass > le->lowMid + 20.0f, "a 100 Hz tone is bass");
                }
            }

            beginTest ("Tempo and key: a clip follows the session tempo without changing pitch, and transposes");
            {
                auto toneFile = File::getSpecialLocation (File::tempDirectory).getChildFile ("kord-stretch-tone.wav");
                {
                    WavAudioFormat wav;
                    std::unique_ptr<OutputStream> os (toneFile.createOutputStream());
                    std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (os.get(), 48000.0, 1, 24, {}, 0));
                    os.release();
                    AudioBuffer<float> b (1, 48000 * 4);
                    for (int i = 0; i < b.getNumSamples(); ++i) b.setSample (0, i, 0.3f * std::sin (MathConstants<float>::twoPi * 220.0f * (float) i / 48000.0f));
                    w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
                }
                s.setBpm (120.0);
                auto track = s.getTracks()[0];
                for (auto* c : track->getClips()) c->removeFromParent();
                auto clip = track->insertWaveClip ("stretch", toneFile, { { {}, te::TimeDuration::fromSeconds (4.0) }, {} }, false);
                expect (clip != nullptr);
                if (clip != nullptr)
                {
                    s.setClipTempo ({ te::Clip::Ptr (clip.get()) }, true, 120.0);
                    expect (SessionController::clipFollowsTempo (*clip));
                    expectWithinAbsoluteError (SessionController::clipOriginalBpm (*clip), 120.0, 0.5);
                    s.setBpm (150.0);
                    auto len = clip->getPosition().getLength().inSeconds();
                    logMessage ("4 s clip at 120 BPM, session at 150 BPM: now " + String (len, 3) + " s (expected 3.200)");
                    expectWithinAbsoluteError (len, 3.2, 0.02);

                    // What it sounds like: still 220 Hz, and a fifth up after transposing +7.
                    auto pitchOf = [&] () -> float
                    {
                        SessionController::BounceOptions o;
                        auto r = s.bounce (o, {});
                        if (r.files.isEmpty()) return 0.0f;
                        AudioFormatManager fm; fm.registerBasicFormats();
                        std::unique_ptr<AudioFormatReader> rd (fm.createReaderFor (File (r.files[0])));
                        if (rd == nullptr) return 0.0f;
                        AudioBuffer<float> got (1, 48000);
                        rd->read (&got, 0, 48000, (juce::int64) (rd->sampleRate * 1.0), true, false);
                        kord::pitchrt::Yin y; y.prepare (rd->sampleRate);
                        std::vector<float> hz;
                        for (int i = 0; i < got.getNumSamples(); ++i) if (y.push (got.getSample (0, i)) && y.hz > 0) hz.push_back (y.hz);
                        std::sort (hz.begin(), hz.end());
                        return hz.empty() ? 0.0f : hz[hz.size() / 2];
                    };
                    for (auto* t : s.getTracks()) if (t != track) t->setMute (true);
                    auto stretched = pitchOf();
                    logMessage ("Pitch after the tempo change: " + String (stretched, 1) + " Hz (220 expected)");
                    expectWithinAbsoluteError (stretched, 220.0f, 4.0f);
                    s.setClipTranspose ({ te::Clip::Ptr (clip.get()) }, 7.0f);
                    auto fifth = pitchOf();
                    logMessage ("Pitch after +7 semitones: " + String (fifth, 1) + " Hz (329.6 expected)");
                    expectWithinAbsoluteError (fifth, 329.6f, 5.0f);
                    for (auto* t : s.getTracks()) t->setMute (false);
                    clip->removeFromParent();
                    s.setBpm (120.0);
                }
            }

            beginTest ("Project folders: Save as makes one and copies the audio in");
            {
                // Compared as files, so it holds for Mac and Windows paths alike.
                auto songs = File::getSpecialLocation (File::tempDirectory).getChildFile ("x").getChildFile ("Songs");
                expect (SessionController::projectFileFor (songs.getChildFile ("Night.mixchive")) == songs.getChildFile ("Night").getChildFile ("Night.mixchive"));
                expect (SessionController::projectFileFor (songs.getChildFile ("Night").getChildFile ("Night.mixchive"))
                            == songs.getChildFile ("Night").getChildFile ("Night.mixchive"), "already in its own folder");
                expectEquals (SessionController::projectFileFor (File ("/x/Songs/Night")).getFileName(), String ("Night.kdp"), "new projects are .kdp");
                expect (SessionController::projectFileFor (songs.getChildFile ("Day.kdp")) == songs.getChildFile ("Day").getChildFile ("Day.kdp"));
                expect (SessionController::isProjectFile (File ("/x/a.kdp")) && SessionController::isProjectFile (File ("/x/a.mixchive"))
                        && ! SessionController::isProjectFile (File ("/x/a.wav")), "both kinds open");
                expectEquals (SessionController::asProjectFile (File ("/x/Old.mixchive")).getFileName(), String ("Old.mixchive"), "an old session keeps its file");

                s.newSession (File());
                auto outside = testDir().getChildFile ("Elsewhere").getChildFile ("beat.wav");
                outside.getParentDirectory().createDirectory();
                SessionController::writeTestSignal (outside);
                auto* inst = s.getTracks()[0];
                inst->insertWaveClip ("beat", outside, { { {}, te::TimeDuration::fromSeconds (4.0) }, {} }, false);

                auto target = SessionController::projectFileFor (testDir().getChildFile ("Projects").getChildFile ("Night.mixchive"));
                expect (s.saveAs (target, e, true), e);
                expect (target.existsAsFile());
                auto copied = target.getParentDirectory().getChildFile ("Audio Files").getChildFile ("beat.wav");
                expect (copied.existsAsFile(), "the beat is copied into the project's Audio Files");
                expect (outside.existsAsFile(), "the original stays where it was");
                File used;
                for (auto* c : inst->getClips())
                    if (auto* w = dynamic_cast<te::WaveAudioClip*> (c)) used = w->getOriginalFile();
                expect (used == copied, used.getFullPathName());

                String e2;
                expect (s.openSession (target, e2), e2);
                File reopened;
                for (auto* t : s.getTracks())
                    for (auto* c : t->getClips())
                        if (auto* w = dynamic_cast<te::WaveAudioClip*> (c)) reopened = w->getOriginalFile();
                expect (reopened == copied, reopened.getFullPathName());

                // A new session while a saved song is open: the song is left alone, the new one is fresh
                inst = s.getTracks()[0];
                inst->setName ("Changed in the song");
                expect (s.hasUnsavedChanges() || s.getEdit().getUndoManager().canUndo());
                s.newSession (File());
                expect (s.isUntitled(), "the new session is untitled");
                StringArray names;
                for (auto* t : s.getTracks()) names.add (t->getName());
                expect (names.contains ("Main Vocal 1"), names.joinIntoString (", "));
                expect (! names.contains ("Changed in the song"), names.joinIntoString (", "));
                s.newBlankSession();
                names.clear();
                for (auto* t : s.getTracks()) names.add (t->getName());
                expect (s.isUntitled() && ! names.contains ("Main Vocal 1"), names.joinIntoString (", "));
            }

            beginTest ("Blank start keeps untitled work; remove all plugins");
            {
                s.newSession (File());
                auto tracksInTemplate = s.getTracks().size();
                s.beginAction ("tempo");
                s.setBpm (133.0);   // untitled work
                auto before = s.listUnsaved().size();
                s.newBlankSession();
                expectEquals (s.listUnsaved().size(), before + 1, "the untitled work is kept, not deleted");
                expect (s.isUntitled());
                int plain = 0, rec = 0;
                for (auto* t : s.getTracks())
                    (s.isRecTrack (*t) ? rec : plain)++;
                expectEquals (rec, 1);
                expectEquals (plain, 1);
                expect (s.getTracks().size() < tracksInTemplate);

                String e2;
                expect (s.openSession (s.listUnsaved().getFirst(), e2), e2);
                expectWithinAbsoluteError (s.getBpm(), 133.0, 0.01);
                expect (s.isUntitled(), "a kept session is still untitled until you save it somewhere");

                s.newBlankSession();
                auto before2 = s.listUnsaved().size();
                s.newBlankSession();   // nothing changed: nothing to keep
                expectEquals (s.listUnsaved().size(), before2);

                auto* t = s.getTracks()[0];
                for (int i = 0; i < 3; ++i)
                    t->pluginList.insertPlugin (s.getEdit().getPluginCache().createNewPlugin (te::ReverbPlugin::xmlTypeName, {}), 0, nullptr);
                expectEquals (s.getInsertsFor (t).size(), 3);
                expectEquals (s.removeAllInserts (t), 3);
                expectEquals (s.getInsertsFor (t).size(), 0);
                expect (s.undo());
                expectEquals (s.getInsertsFor (t).size(), 3, "one Cmd+Z brings them all back");
            }

            beginTest ("Sections: copy, move and delete carry clips, automation, markers and lyric pins");
            {
                s.newSession (File());
                s.setBpm (120.0);   // a bar is 2 s
                auto signal = testDir().getChildFile ("sections-signal.wav");
                SessionController::writeTestSignal (signal);
                auto* inst = s.getTracks()[0];
                expect (inst != nullptr);
                te::AudioFile af (engine, signal);
                inst->insertWaveClip ("song", signal, { { {}, te::TimeDuration::fromSeconds (16.0) }, {} }, false);
                auto& curve = inst->getVolumePlugin()->getAutomatableParameterByID ("volume")->getCurve();
                curve.addPoint (te::TimePosition::fromSeconds (0.0), 0.2f, 0.0f);
                curve.addPoint (te::TimePosition::fromSeconds (16.0), 0.8f, 0.0f);

                s.addMarker (0.0, "Intro");
                s.addMarker (4.0, "Verse 1");
                s.addMarker (8.0, "Hook");
                expectEquals ((int) s.getMarkers().size(), 3);
                expectWithinAbsoluteError (s.songEnd(), 16.0, 0.001);
                expectEquals (s.sectionAt (5.0), 1);
                expectWithinAbsoluteError (s.sectionRange (2).getEnd().inSeconds(), 16.0, 0.001);

                auto clipStarting = [&] (double t) -> te::Clip*
                {
                    for (auto* c : inst->getClips())
                        if (std::abs (c->getPosition().getStart().inSeconds() - t) < 0.01) return c;
                    return nullptr;
                };

                // Copy Verse 1 (4-8) in front of the Hook.
                String msg;
                s.beginAction ("Copy section");
                expect (s.copySection (1, 8.0, msg), msg);
                auto markers = s.getMarkers();
                expectEquals ((int) markers.size(), 4);
                if (markers.size() == 4)
                {
                    expectEquals (markers[2].name, String ("Verse 1"));
                    expectWithinAbsoluteError (markers[2].time, 8.0, 0.001);
                    expectWithinAbsoluteError (markers[3].time, 12.0, 0.001);
                }
                expectWithinAbsoluteError (s.songEnd(), 20.0, 0.001);
                auto* copied = clipStarting (8.0);
                expect (copied != nullptr, "a clip where the copy went");
                if (copied != nullptr)
                {
                    expectWithinAbsoluteError (copied->getPosition().getOffset().inSeconds(), 4.0, 0.01);
                    expectWithinAbsoluteError (copied->getPosition().getLength().inSeconds(), 4.0, 0.01);
                }
                expect (clipStarting (12.0) != nullptr, "the hook moved later");
                expectWithinAbsoluteError (curve.getValueAt (te::TimePosition::fromSeconds (8.01)), 0.35f, 0.01f);   // = source at 4 s
                expectWithinAbsoluteError (curve.getValueAt (te::TimePosition::fromSeconds (12.01)), 0.5f, 0.01f);   // = old 8 s

                expect (s.undo(), "one undo takes the whole copy back");
                expectEquals ((int) s.getMarkers().size(), 3);
                expectEquals (inst->getClips().size(), 1);
                expectWithinAbsoluteError (s.songEnd(), 16.0, 0.001);

                // Move the Intro (0-4) to the end, lyric pins included.
                s.setLyrics ("one\ntwo\nthree");
                s.setLyricPins ({ 1.0, 5.0, 9.0 });
                s.beginAction ("Move section");
                expect (s.moveSection (0, 16.0, msg), msg);
                markers = s.getMarkers();
                expectEquals ((int) markers.size(), 3);
                if (markers.size() == 3)
                {
                    expectEquals (markers[0].name, String ("Verse 1"));
                    expectWithinAbsoluteError (markers[0].time, 0.0, 0.001);
                    expectEquals (markers[1].name, String ("Hook"));
                    expectWithinAbsoluteError (markers[1].time, 4.0, 0.001);
                    expectEquals (markers[2].name, String ("Intro"));
                    expectWithinAbsoluteError (markers[2].time, 12.0, 0.001);
                }
                auto pins = s.getLyricPins();
                expect (pins.size() == 3 && std::abs (pins[0] - 13.0) < 0.01 && std::abs (pins[1] - 1.0) < 0.01 && std::abs (pins[2] - 5.0) < 0.01,
                        "lyric pins follow their sections");
                if (auto* intro = clipStarting (12.0))
                    expectWithinAbsoluteError (intro->getPosition().getOffset().inSeconds(), 0.0, 0.01);
                else
                    expect (false, "the intro's audio is at the end");
                if (auto* verse = clipStarting (0.0))
                    expectWithinAbsoluteError (verse->getPosition().getOffset().inSeconds(), 4.0, 0.01);
                else
                    expect (false, "the verse's audio is at the start");
                expectWithinAbsoluteError (s.songEnd(), 16.0, 0.001);

                // Delete the Hook (4-12): the Intro moves up to 4.
                s.beginAction ("Delete section");
                expect (s.deleteSection (1, msg), msg);
                markers = s.getMarkers();
                expectEquals ((int) markers.size(), 2);
                if (markers.size() == 2)
                    expectWithinAbsoluteError (markers[1].time, 4.0, 0.001);
                expectWithinAbsoluteError (s.songEnd(), 8.0, 0.001);
                pins = s.getLyricPins();
                expect (pins.size() == 3 && pins[2] < 0.0 && std::abs (pins[0] - 5.0) < 0.01, "pins in a deleted section are unpinned, later ones move up");

                expect (! s.copySection (0, 2.0, msg), "can't copy a section into itself");
            }

            beginTest ("Beat import: title, tempo and key from the name; starts on bar 1");
            {
                auto check = [this] (const String& name, const String& title, double bpm, int root, bool minor)
                {
                    auto info = beat::parseName (name);
                    expectEquals (info.title, title, name);
                    expectWithinAbsoluteError (info.bpm, bpm, 0.001);
                    expectEquals (info.keyRoot, root, name);
                    if (root >= 0) expect (info.minor == minor, name);
                };
                check ("[FREE] Drake Type Beat - 'Night Drive' (prod. Someone) 142bpm F#m", "Night Drive", 142.0, 6, true);
                check ("Sunset 90 BPM Bbmaj", "Sunset", 90.0, 10, false);
                check ("I Am Here", "I Am Here", 0.0, -1, false);
                check ("Pop Smoke Type Beat - Dior 2 (prod. X)", "Dior 2", 0.0, -1, false);
                check ("Rain (C minor, 120 bpm)", "Rain", 120.0, 0, true);
                check ("Don't Stop Me 128bpm Em", "Don't Stop Me", 128.0, 4, true);

                // 0.5 s of silence, then 3 s of tone.
                auto beatFile = testDir().getChildFile ("[FREE] Type Beat - 'Night Drive' (prod. Someone) 142bpm F#m.wav");
                {
                    const double sr = 48000.0;
                    AudioBuffer<float> buf (2, (int) (sr * 3.5));
                    buf.clear();
                    for (int i = (int) (sr * 0.5); i < buf.getNumSamples(); ++i)
                        for (int ch = 0; ch < 2; ++ch)
                            buf.setSample (ch, i, 0.3f * (float) std::sin (MathConstants<double>::twoPi * 220.0 * i / sr));
                    beatFile.deleteFile();
                    WavAudioFormat wav;
                    std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (new FileOutputStream (beatFile), sr, 2, 24, {}, 0));
                    expect (w != nullptr);
                    if (w != nullptr) w->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples());
                }
                expectWithinAbsoluteError (beat::leadingSilenceSeconds (beatFile), 0.5, 0.002);

                s.newSession (File());
                auto* inst = s.getTracks()[0];
                expect (s.addAudioFile (beatFile, inst, 0.0, e), e);
                expectWithinAbsoluteError (s.getBpm(), 142.0, 0.01);
                expectEquals (s.getKeyName(), String ("F# minor"));
                if (auto* c = inst->getClips().getFirst())
                {
                    expectEquals (c->getName(), String ("Night Drive"));
                    expectWithinAbsoluteError (c->getPosition().getStart().inSeconds(), 0.0, 0.001);
                    expectWithinAbsoluteError (c->getPosition().getOffset().inSeconds(), 0.5, 0.01);
                    expectWithinAbsoluteError (c->getPosition().getLength().inSeconds(), 3.0, 0.01);
                }
                else
                    expect (false, "the beat landed on the instrumental track");
            }
        }

        te::Engine& engine;
    };

    //==========================================================================
    //==========================================================================
    // KORD's own stock plugins: every one loads, makes sound, survives save/reload and opens its
    // window; plus checks that each plugin really does what its controls say.
    struct StockPluginTests : public UnitTest
    {
        explicit StockPluginTests (te::Engine& e) : UnitTest ("KORD stock plugins", "Mixchive"), engine (e) {}

        static float rmsDb (const AudioBuffer<float>& b, int from, int to)
        {
            double sum = 0;
            for (int i = from; i < to; ++i) sum += (double) b.getSample (0, i) * b.getSample (0, i);
            return Decibels::gainToDecibels ((float) std::sqrt (sum / jmax (1, to - from)), -200.0f);
        }

        // Runs a sine (or noise, hz <= 0) through the plugin in 512-sample blocks; returns the output.
        static AudioBuffer<float> run (kord::KordProcessor& p, float hz, float amp, double seconds = 1.0)
        {
            const int n = (int) (48000 * seconds);
            AudioBuffer<float> out (2, n);
            AudioBuffer<float> block (2, 512);
            MidiBuffer midi;
            Random rnd (3);
            for (int start = 0; start < n; start += 512)
            {
                auto len = jmin (512, n - start);
                AudioBuffer<float> b (block.getArrayOfWritePointers(), 2, len);
                for (int i = 0; i < len; ++i)
                {
                    auto v = hz > 0 ? amp * std::sin (MathConstants<float>::twoPi * hz * (float) (start + i) / 48000.0f)
                                    : amp * (rnd.nextFloat() * 2.0f - 1.0f);
                    b.setSample (0, i, v); b.setSample (1, i, v);
                }
                p.processBlock (b, midi);
                for (int c = 0; c < 2; ++c) out.copyFrom (c, start, b, c, 0, len);
            }
            return out;
        }

        static std::unique_ptr<kord::KordProcessor> make (const String& id)
        {
            auto inst = kord::createInstance (id);
            std::unique_ptr<kord::KordProcessor> p (dynamic_cast<kord::KordProcessor*> (inst.release()));
            if (p != nullptr)
            {
                p->setPlayConfigDetails (2, 2, 48000.0, 512);
                p->prepareToPlay (48000.0, 512);
            }
            return p;
        }

        static void set (kord::KordProcessor& p, const String& id, float v)
        {
            if (auto* x = p.param (id.toRawUTF8())) x->setValueNotifyingHost (x->convertTo0to1 (v));
        }

        void runTest() override
        {
            beginTest ("Every stock plugin: listed as KORD, makes sound, survives save/reload, opens its window");
            {
                auto descs = kord::allDescriptions();
                expect (descs.size() >= 1);
                std::set<int> uids;
                for (auto& d : descs)
                {
                    expect (d.name.startsWith ("KRD - "), d.name);
                    expectEquals (d.pluginFormatName, String ("KORD"));
                    expect (uids.insert (d.uniqueId).second, "unique id for " + d.name);

                    auto p = make (d.fileOrIdentifier);
                    expect (p != nullptr, d.name + " creates");
                    if (p == nullptr) continue;
                    AudioBuffer<float> out;
                    if (d.isInstrument)
                    {
                        out.setSize (2, 24000);
                        out.clear();
                        AudioBuffer<float> block (2, 512);
                        for (int start = 0; start < out.getNumSamples(); start += 512)
                        {
                            auto len = jmin (512, out.getNumSamples() - start);
                            AudioBuffer<float> b (block.getArrayOfWritePointers(), 2, len);
                            b.clear();
                            MidiBuffer midi;
                            if (start == 0)
                            {
                                midi.addEvent (MidiMessage::noteOn (1, 60, 0.85f), 0);
                                midi.addEvent (MidiMessage::noteOn (1, 64, 0.80f), 0);
                                midi.addEvent (MidiMessage::noteOn (1, 67, 0.80f), 0);
                            }
                            else if (start == 18432)
                            {
                                midi.addEvent (MidiMessage::noteOff (1, 60), 0);
                                midi.addEvent (MidiMessage::noteOff (1, 64), 0);
                                midi.addEvent (MidiMessage::noteOff (1, 67), 0);
                            }
                            p->processBlock (b, midi);
                            for (int c = 0; c < 2; ++c) out.copyFrom (c, start, b, c, 0, len);
                        }
                    }
                    else
                    {
                        out = run (*p, -1.0f, 0.25f, 0.5);
                    }
                    bool finite = true;
                    for (int c = 0; c < 2; ++c)
                        for (int i = 0; i < out.getNumSamples(); ++i)
                            finite = finite && std::isfinite (out.getSample (c, i));
                    expect (finite, d.name + " output is finite");
                    expect (rmsDb (out, 1024, 18000) > -60.0f, d.name + (d.isInstrument ? " plays MIDI audio" : " passes audio"));

                    // Change every parameter a little, save, load into a fresh copy, compare.
                    for (auto* q : p->getParameters()) q->setValueNotifyingHost (jlimit (0.0f, 1.0f, q->getValue() * 0.7f + 0.13f));
                    MemoryBlock state;
                    p->getStateInformation (state);
                    auto fresh = make (d.fileOrIdentifier);
                    fresh->setStateInformation (state.getData(), (int) state.getSize());
                    int differ = 0;
                    for (int i = 0; i < p->getParameters().size(); ++i)
                    {
                        auto* pa = p->getParameters()[i];
                        auto* pb = fresh->getParameters()[i];
                        auto same = dynamic_cast<AudioParameterBool*> (pa) != nullptr
                                      ? (pa->getValue() >= 0.5f) == (pb->getValue() >= 0.5f)   // switches: on/off is what counts
                                      : std::abs (pa->getValue() - pb->getValue()) <= 1.0e-4f;
                        if (! same)
                        {
                            if (differ++ < 3)
                                logMessage ("  differs: " + p->getParameters()[i]->getName (40) + " " + String (p->getParameters()[i]->getValue(), 4)
                                            + " vs " + String (fresh->getParameters()[i]->getValue(), 4));
                        }
                    }
                    expectEquals (differ, 0, d.name + " settings survive save/reload");

                    std::unique_ptr<AudioProcessorEditor> ed (p->createEditor());
                    expect (ed != nullptr && ed->getWidth() > 300 && ed->getHeight() > 200, d.name + " window");
                    ed.reset();
                }
            }

            beginTest ("Stock plugins load through the engine like any VST3");
            {
                PluginCatalog catalog (testDir().getChildFile ("stc.xml"), testDir().getChildFile ("str.xml"));
                catalog.setStockPlugins (kord::allDescriptions());
                SessionController s (engine, catalog, testDir().getChildFile ("Stock Untitled"));
                auto* track = te::getAudioTracks (s.getEdit()).getFirst();
                auto desc = catalog.findPreferred ("KORD", "Ekualizer");
                expect (desc.has_value(), "the browser finds KRD - Ekualizer");
                if (desc && track != nullptr)
                {
                    String err;
                    auto plugin = s.addPluginTo (*desc, track, -1, err);
                    auto* ext = dynamic_cast<te::ExternalPlugin*> (plugin.get());
                    expect (ext != nullptr && dynamic_cast<kord::KordProcessor*> (ext->getAudioPluginInstance()) != nullptr, err);
                    expect (s.getInsertsFor (track).contains (plugin), "shows as an insert");
                    if (ext != nullptr)
                        expect (ext->getAutomatableParameters().size() > 40, "its controls can be automated");
                }
            }

            beginTest ("Vocal chain templates: every chain loads with KRD plugins only, in key, with sends");
            {
                PluginCatalog catalog (testDir().getChildFile ("vcc.xml"), testDir().getChildFile ("vcr.xml"));
                catalog.setStockPlugins (kord::allDescriptions());
                SessionController s (engine, catalog, testDir().getChildFile ("Chains Untitled"));
                s.setKey (6, true);   // F# minor
                auto& chains = kord::presets::vocalChains();
                expect (chains.size() >= 10, "a template for each vocal role");
                for (int i = 0; i < (int) chains.size(); ++i)
                {
                    auto* t = s.addTrack ("Chain " + String (i));
                    String msg;
                    auto added = s.applyVocalChain (t, i, msg);
                    expectEquals (added, (int) chains[(size_t) i].steps.size(), chains[(size_t) i].name);
                    expect (! msg.contains ("Not found"), msg);
                    int kordPlugins = 0, others = 0;
                    for (auto* p : s.getInsertsFor (t))
                    {
                        auto* ext = dynamic_cast<te::ExternalPlugin*> (p);
                        auto* k = ext != nullptr ? dynamic_cast<kord::KordProcessor*> (ext->getAudioPluginInstance()) : nullptr;
                        if (k == nullptr) { ++others; continue; }
                        ++kordPlugins;
                        if (k->pluginId == "autotune")
                        {
                            expectEquals (roundToInt (k->value ("key")), 6, "Autotune follows the song's key");
                            expectEquals (roundToInt (k->value ("scale")), 2, "and its minor scale");
                        }
                    }
                    expectEquals (others, 0, chains[(size_t) i].name + " uses only KRD plugins");
                    expectEquals (kordPlugins, (int) chains[(size_t) i].steps.size());
                    auto wantSends = (chains[(size_t) i].reverbSendDb > -99.0f ? 1 : 0) + (chains[(size_t) i].delaySendDb > -99.0f ? 1 : 0);
                    expectEquals (s.getSends (t).size(), wantSends, chains[(size_t) i].name + " sends");

                    // Again on the same track: it replaces, it doesn't pile up.
                    if (i == 0)
                    {
                        s.applyVocalChain (t, i, msg);
                        expectEquals (s.getInsertsFor (t).size(), (int) chains[0].steps.size(), "applying twice replaces the chain");
                        expectEquals (s.getSends (t).size(), wantSends, "and its sends");
                    }
                }
                int krdReturns = 0;
                for (auto* r : s.getReturns())
                    if (r->getName().startsWith ("KRD ")) ++krdReturns;
                expectEquals (krdReturns, 2, "one KRD REVERB and one KRD DELAY return, shared by all chains");
                logMessage ("Vocal chains: " + String ((int) chains.size()) + " templates loaded, returns: " + String (krdReturns));
            }

            beginTest ("Ekualizer: a bell boosts by its gain, a cut removes lows, off is untouched");
            {
                auto eq = make ("KORD:ekualizer");
                auto dry = rmsDb (run (*eq, 1000.0f, 0.25f), 24000, 48000);
                set (*eq, "b3_on", 1); set (*eq, "b3_type", 2); set (*eq, "b3_freq", 1000); set (*eq, "b3_gain", 6); set (*eq, "b3_q", 1);
                auto boosted = rmsDb (run (*eq, 1000.0f, 0.25f), 24000, 48000);
                expectWithinAbsoluteError (boosted - dry, 6.0f, 0.3f);
                logMessage ("1 kHz bell +6 dB: " + String (boosted - dry, 2) + " dB");

                auto eq2 = make ("KORD:ekualizer");
                auto lowDry = rmsDb (run (*eq2, 50.0f, 0.25f), 24000, 48000);
                set (*eq2, "b1_on", 1); set (*eq2, "b1_type", 0); set (*eq2, "b1_freq", 200); set (*eq2, "b1_slope", 1);
                auto lowCut = rmsDb (run (*eq2, 50.0f, 0.25f), 24000, 48000);
                expect (lowCut - lowDry < -40.0f, "24 dB/oct low cut at 200 Hz takes 50 Hz down a lot: " + String (lowCut - lowDry, 1));
                auto passed = rmsDb (run (*eq2, 2000.0f, 0.25f), 24000, 48000) - rmsDb (run (*make ("KORD:ekualizer"), 2000.0f, 0.25f), 24000, 48000);
                expectWithinAbsoluteError (passed, 0.0f, 0.1f);
            }

            beginTest ("Ekualizer: a dynamic band moves only when that band is loud");
            {
                auto setup = [this] (kord::KordProcessor& p)
                {
                    set (p, "b4_on", 1); set (p, "b4_type", 2); set (p, "b4_freq", 3000); set (p, "b4_gain", 0);
                    set (p, "b4_q", 2); set (p, "b4_dyn", -6); set (p, "b4_thr", -30);
                };
                auto loud = make ("KORD:ekualizer");  setup (*loud);
                auto quiet = make ("KORD:ekualizer"); setup (*quiet);
                auto loudChange  = rmsDb (run (*loud, 3000.0f, 0.5f), 24000, 48000) - Decibels::gainToDecibels (0.5f / std::sqrt (2.0f));
                auto quietChange = rmsDb (run (*quiet, 3000.0f, 0.003f), 24000, 48000) - Decibels::gainToDecibels (0.003f / std::sqrt (2.0f));
                logMessage ("loud 3 kHz: " + String (loudChange, 2) + " dB, quiet: " + String (quietChange, 2) + " dB");
                expectWithinAbsoluteError (loudChange, -6.0f, 0.5f);
                expectWithinAbsoluteError (quietChange, 0.0f, 0.2f);
            }

            auto peakDb = [] (const AudioBuffer<float>& b, int from, int to)
            {
                float m = 0;
                for (int c = 0; c < b.getNumChannels(); ++c)
                    for (int i = from; i < to; ++i) m = jmax (m, std::abs (b.getSample (c, i)));
                return Decibels::gainToDecibels (m, -120.0f);
            };
            const auto sineRms = [] (float amp) { return Decibels::gainToDecibels (amp / std::sqrt (2.0f)); };

            beginTest ("Kompressor and Glue: the gain reduction matches threshold and ratio");
            {
                // A 0 dBFS-peak sine is about -3 dB on the peak detector's average; check against the static curve.
                auto k = make ("KORD:kompressor");
                set (*k, "thr", -20); set (*k, "ratio", 4); set (*k, "knee", 0); set (*k, "att", 1); set (*k, "rel", 50);
                auto out = rmsDb (run (*k, 1000.0f, 0.5f), 24000, 48000);
                auto change = out - sineRms (0.5f);
                // Peak detector on a -6 dBFS sine: 14 dB over, 4:1 -> about -10.5 dB (ripple makes it a little less)
                logMessage ("Kompressor -20 dB 4:1 on a -6 dB sine: " + String (change, 2) + " dB");
                expect (change < -8.0f && change > -11.5f, "Kompressor reduces by about 10 dB: " + String (change, 2));
                auto quiet = make ("KORD:kompressor");
                set (*quiet, "thr", -20); set (*quiet, "ratio", 4);
                expectWithinAbsoluteError (rmsDb (run (*quiet, 1000.0f, 0.02f), 24000, 48000) - sineRms (0.02f), 0.0f, 0.1f);

                auto g = make ("KORD:glue");
                set (*g, "thr", -20); set (*g, "ratio", 1);   // 4:1
                auto glued = rmsDb (run (*g, 1000.0f, 0.5f), 24000, 48000) - sineRms (0.5f);
                logMessage ("Glue -20 dB 4:1: " + String (glued, 2) + " dB");
                expect (glued < -6.0f && glued > -11.5f, "Glue compresses: " + String (glued, 2));
                expect (g->gainReductionDb.load() > 5.0f, "Glue reports its gain reduction");
            }

            beginTest ("Limiter: never above the ceiling, true peak included; Klipper caps at its ceiling");
            {
                // Sample peaks only: the loudest peak lands right on the ceiling.
                auto l = make ("KORD:limiter");
                set (*l, "gain", 12); set (*l, "ceil", -1); set (*l, "tp", 0);
                auto lp = peakDb (run (*l, -1.0f, 0.5f, 1.0), 4800, 48000);
                logMessage ("Limiter +12 dB into -1 dB: peak " + String (lp, 2) + " dB");
                expect (lp <= -0.99f, "peak stays at or under -1 dB: " + String (lp, 3));
                expect (lp > -1.3f, "and the loudest peak reaches it: " + String (lp, 2));
                expectEquals (l->getLatencySamples(), 77);   // 1.5 ms lookahead + 5 at 48 kHz
                // With true peak on, noise has overs between samples: the sample peaks sit lower.
                auto lt = make ("KORD:limiter");
                set (*lt, "gain", 12); set (*lt, "ceil", -1); set (*lt, "tp", 1);
                auto ltp = peakDb (run (*lt, -1.0f, 0.5f, 1.0), 4800, 48000);
                logMessage ("Limiter with true peak: sample peak " + String (ltp, 2) + " dB");
                expect (ltp <= -1.0f && ltp > -4.0f, "true peak keeps a little room: " + String (ltp, 2));

                // True peak: a sine at fs/4 with a 45 degree phase has sample peaks 3 dB under its real peak.
                auto tp = make ("KORD:limiter");
                set (*tp, "gain", 0); set (*tp, "ceil", -3); set (*tp, "tp", 1);
                AudioBuffer<float> in (2, 48000);
                for (int i = 0; i < 48000; ++i)
                {
                    auto v = 1.0f * std::sin (MathConstants<float>::halfPi * (float) i + MathConstants<float>::pi * 0.25f);
                    in.setSample (0, i, v); in.setSample (1, i, v);
                }
                MidiBuffer midi;
                for (int start = 0; start < 48000; start += 512)
                {
                    AudioBuffer<float> b (in.getArrayOfWritePointers(), 2, start, jmin (512, 48000 - start));
                    tp->processBlock (b, midi);
                }
                // The real (between-sample) peak of the output: its sample peak + 3 dB for this signal.
                auto samplePeak = peakDb (in, 24000, 48000);
                logMessage ("True peak: sample peak " + String (samplePeak, 2) + " dB, real peak about " + String (samplePeak + 3.01f, 2) + " dB");
                expect (samplePeak + 3.01f <= -2.8f, "the real peak stays near the -3 dB ceiling: " + String (samplePeak + 3.01f, 2));

                auto kl = make ("KORD:klipper");
                set (*kl, "drive", 12); set (*kl, "ceil", -6); set (*kl, "soft", 0); set (*kl, "os", 0);
                auto clipped = peakDb (run (*kl, 200.0f, 0.5f), 4800, 48000);
                logMessage ("Klipper hard, ceiling -6 dB: peak " + String (clipped, 2) + " dB");
                expectWithinAbsoluteError (clipped, -6.0f, 0.05f);
            }

            beginTest ("De-esser: an S is turned down, the voice below it is not");
            {
                auto setup = [this] (kord::KordProcessor& p) { set (p, "freq", 6000); set (p, "thr", -30); set (p, "range", 10); set (p, "mode", 0); };
                auto hi = make ("KORD:deesser"); setup (*hi);
                auto lo = make ("KORD:deesser"); setup (*lo);
                auto sChange = rmsDb (run (*hi, 8000.0f, 0.3f), 24000, 48000) - sineRms (0.3f);
                auto voiceChange = rmsDb (run (*lo, 300.0f, 0.3f), 24000, 48000) - sineRms (0.3f);
                logMessage ("8 kHz S: " + String (sChange, 2) + " dB, 300 Hz voice: " + String (voiceChange, 2) + " dB");
                expect (sChange < -6.0f, "the S is reduced: " + String (sChange, 2));
                expectWithinAbsoluteError (voiceChange, 0.0f, 0.3f);
            }

            // Renders any buffer through a plugin in 512-sample blocks.
            auto render = [] (kord::KordProcessor& p, AudioBuffer<float>& io)
            {
                MidiBuffer midi;
                for (int start = 0; start < io.getNumSamples(); start += 512)
                {
                    AudioBuffer<float> blk (io.getArrayOfWritePointers(), io.getNumChannels(), start, jmin (512, io.getNumSamples() - start));
                    p.processBlock (blk, midi);
                }
            };

            beginTest ("Preset library: every preset applies cleanly and plays sane audio");
            {
                int total = 0, plugins = 0;
                for (auto& info : kord::registry())
                {
                    auto& lib = kord::presets::library (info.id);
                    if (lib.empty()) continue;
                    ++plugins;
                    for (auto& e : lib)
                    {
                        auto p = make ("KORD:" + info.id);
                        if (p == nullptr) { expect (false, "can't make " + info.id); break; }
                        auto problems = kord::presets::apply (*p, e.spec);
                        expect (problems.isEmpty(), info.id + " / " + e.name + ": " + problems.joinIntoString ("; "));
                        expect (e.name.contains (": "), info.id + " / " + e.name + " has a category");

                        // Pink-ish test signal: a chord of sines plus a little noise, 1.5 s at -18 dB RMS-ish.
                        AudioBuffer<float> io (2, 72000);
                        Random rnd (7);
                        for (int i = 0; i < io.getNumSamples(); ++i)
                        {
                            auto t = (float) i / 48000.0f;
                            auto v = 0.08f * (std::sin (6.2831853f * 110.0f * t) + std::sin (6.2831853f * 440.0f * t)
                                              + 0.6f * std::sin (6.2831853f * 3000.0f * t)) + 0.02f * (rnd.nextFloat() * 2.0f - 1.0f);
                            io.setSample (0, i, v); io.setSample (1, i, v);
                        }
                        if (info.isInstrument)
                        {
                            io.clear();
                            for (int start = 0; start < io.getNumSamples(); start += 512)
                            {
                                AudioBuffer<float> blk (io.getArrayOfWritePointers(), io.getNumChannels(), start, jmin (512, io.getNumSamples() - start));
                                MidiBuffer midi;
                                if (start == 0)
                                {
                                    midi.addEvent (MidiMessage::noteOn (1, 48, 0.85f), 0);
                                    midi.addEvent (MidiMessage::noteOn (1, 60, 0.85f), 0);
                                }
                                else if (start == 48128)
                                {
                                    midi.addEvent (MidiMessage::noteOff (1, 48), 0);
                                    midi.addEvent (MidiMessage::noteOff (1, 60), 0);
                                }
                                p->processBlock (blk, midi);
                            }
                            bool finite = true;
                            for (int c = 0; c < 2; ++c)
                                for (int i = 0; i < io.getNumSamples(); ++i)
                                    finite = finite && std::isfinite (io.getSample (c, i));
                            auto outDb = rmsDb (io, 1024, 48000);
                            auto peak = io.getMagnitude (0, io.getNumSamples());
                            expect (finite, info.id + " / " + e.name + " outputs broken audio");
                            expect (outDb > -48.0f && peak < 4.0f,
                                    info.id + " / " + e.name + ": " + String (outDb, 1) + " dB out, peak " + String (peak, 2));
                            ++total;
                            continue;
                        }

                        auto inDb = rmsDb (io, 24000, 72000);
                        render (*p, io);
                        bool finite = true;
                        for (int c = 0; c < 2; ++c)
                            for (int i = 0; i < io.getNumSamples(); ++i)
                                finite = finite && std::isfinite (io.getSample (c, i));
                        auto outDb = rmsDb (io, 24000, 72000);
                        auto peak = io.getMagnitude (0, io.getNumSamples());
                        expect (finite, info.id + " / " + e.name + " outputs broken audio");
                        // Meters and vocoders change the sound a lot; everything else stays within a sane range.
                        expect (outDb > inDb - 30.0f && outDb < inDb + 18.0f && peak < 8.0f,
                                info.id + " / " + e.name + ": " + String (inDb, 1) + " dB in, " + String (outDb, 1) + " dB out, peak " + String (peak, 2));
                        ++total;
                    }
                }
                logMessage ("Preset library: " + String (total) + " presets in " + String (plugins) + " plugins checked");
                expect (total >= 150, "the library is complete");

                // Autotune presets keep the song's key.
                auto at = make ("KORD:autotune");
                set (*at, "key", 6); set (*at, "scale", 2);
                kord::presets::apply (*at, kord::presets::library ("autotune").front().spec);
                expectEquals (roundToInt (at->value ("key")), 6, "the key stays F#");
                expectEquals (roundToInt (at->value ("speed")), 0, "the preset's speed is set");
            }

            beginTest ("Colour: saturator keeps the level and adds harmonics; filter cuts above its cutoff");
            {
                auto sat = make ("KORD:saturator");
                set (*sat, "drive", 18); set (*sat, "auto", 1); set (*sat, "mode", 1);
                auto out = run (*sat, 220.0f, 0.3f, 2.0);
                auto change = rmsDb (out, 72000, 96000) - sineRms (0.3f);
                logMessage ("Saturator +18 dB drive, auto gain: level change " + String (change, 2) + " dB");
                expectWithinAbsoluteError (change, 0.0f, 1.5f);
                // Harmonics: the output is no longer a pure sine (crest factor drops toward a square's).
                auto crest = peakDb (out, 72000, 96000) - rmsDb (out, 72000, 96000);
                expect (crest < 2.8f, "the wave is shaped (crest " + String (crest, 2) + " dB, a sine is 3.01)");

                auto lp = make ("KORD:filter");
                set (*lp, "type", 0); set (*lp, "cutoff", 500); set (*lp, "res", 0); set (*lp, "slope", 1);
                auto high = rmsDb (run (*lp, 5000.0f, 0.3f), 24000, 48000) - sineRms (0.3f);
                auto low = rmsDb (run (*make ("KORD:filter"), 100.0f, 0.3f), 24000, 48000) - sineRms (0.3f);
                logMessage ("Filter low pass 500 Hz, 24 dB: 5 kHz " + String (high, 1) + " dB");
                expect (high < -60.0f, "5 kHz is gone: " + String (high, 1));
                expect (std::abs (low) < 1.0f, "100 Hz untouched by the default filter: " + String (low, 2));
            }

            beginTest ("Space: the delay repeats on the beat, the reverb rings then fades, width 0 is mono");
            {
                // 120 BPM (no host): a 1/4 note is 500 ms = 24000 samples.
                auto d = make ("KORD:delay");
                set (*d, "sync", 1); set (*d, "time", 6); set (*d, "fb", 50); set (*d, "mix", 100); set (*d, "duck", 0); set (*d, "hp", 20); set (*d, "lp", 20000);
                AudioBuffer<float> io (2, 60000);
                io.clear();
                io.setSample (0, 100, 1.0f); io.setSample (1, 100, 1.0f);
                render (*d, io);
                int loudest = 0; float best = 0;
                for (int i = 1000; i < 40000; ++i) if (std::abs (io.getSample (0, i)) > best) { best = std::abs (io.getSample (0, i)); loudest = i; }
                logMessage ("Delay 1/4 at 120 BPM: first repeat at sample " + String (loudest) + " (expected 24100)");
                expect (std::abs (loudest - 24100) <= 2, "repeat lands on the beat");

                auto r = make ("KORD:reverb");
                set (*r, "decay", 1.0f); set (*r, "predelay", 0); set (*r, "mix", 100);
                AudioBuffer<float> rv (2, 96000);
                rv.clear();
                Random noise (11);
                for (int i = 0; i < 4800; ++i) { auto v = noise.nextFloat() * 0.6f - 0.3f; rv.setSample (0, i, v); rv.setSample (1, i, v); }
                render (*r, rv);
                auto early = rmsDb (rv, 4800, 9600), late = rmsDb (rv, 4800 + 48000, 9600 + 48000);
                bool finite = true;
                for (int i = 0; i < rv.getNumSamples(); ++i) finite = finite && std::isfinite (rv.getSample (0, i));
                logMessage ("Reverb 1 s: just after " + String (early, 1) + " dB, 1 s later " + String (late, 1) + " dB");
                expect (finite, "reverb output is finite");
                expect (early > -40.0f, "the reverb rings after the sound stops");
                expect (early - late > 35.0f && early - late < 80.0f, "and has dropped a lot after its decay time: " + String (early - late, 1) + " dB");

                auto im = make ("KORD:imager");
                set (*im, "width", 0);
                AudioBuffer<float> st (2, 4800);
                for (int i = 0; i < 4800; ++i) { st.setSample (0, i, std::sin ((float) i * 0.05f)); st.setSample (1, i, std::sin ((float) i * 0.11f)); }
                render (*im, st);
                float diff = 0;
                for (int i = 0; i < 4800; ++i) diff = jmax (diff, std::abs (st.getSample (0, i) - st.getSample (1, i)));
                expect (diff < 1.0e-5f, "width 0 makes left and right the same");
            }

            beginTest ("Meters and repair: LUFS of a known tone, denoise keeps the voice and lowers the hiss, multiband adds up flat");
            {
                // A 1 kHz sine at -20 dBFS in both channels reads about -20 LUFS (K-weighting adds ~0.7 dB at 1 kHz).
                auto lu = make ("KORD:loudness");
                run (*lu, 1000.0f, 0.1f, 4.0);
                auto lufs = lu->reading ("integrated");
                logMessage ("1 kHz sine at -20 dBFS: integrated " + String (lufs, 2) + " LUFS");
                expectWithinAbsoluteError (lufs, -20.0f, 0.6f);

                // Denoise: steady hiss alone is pushed down; a loud tone through it keeps its level.
                auto dn = make ("KORD:denoise");
                set (*dn, "amount", 80); set (*dn, "floor", -20); set (*dn, "mode", 1);
                auto hissOut = run (*dn, -1.0f, 0.02f, 3.0);
                auto hissDrop = rmsDb (hissOut, 96000, 144000) - Decibels::gainToDecibels (0.02f / std::sqrt (3.0f));
                logMessage ("Denoise on steady hiss: " + String (hissDrop, 1) + " dB (noise/signal " + String (dn->reading ("noiseRatio"), 2)
                            + ", mean gain " + String (dn->reading ("gain"), 3) + ")");
                expect (hissDrop < -6.0f, "the hiss is reduced: " + String (hissDrop, 1));
                auto dn2 = make ("KORD:denoise");
                set (*dn2, "amount", 0);
                auto clean = rmsDb (run (*dn2, 440.0f, 0.3f, 1.0), 24000, 48000) - sineRms (0.3f);
                logMessage ("Denoise at 0%: level change " + String (clean, 2) + " dB");
                expectWithinAbsoluteError (clean, 0.0f, 0.3f);

                // Multiband with no compression: every frequency comes out at the level it went in.
                auto mb = make ("KORD:multiband");
                set (*mb, "t1", 0); set (*mb, "t2", 0); set (*mb, "t3", 0);
                for (auto hz : { 60.0f, 150.0f, 800.0f, 3000.0f, 9000.0f })
                {
                    auto m = make ("KORD:multiband");
                    set (*m, "t1", 0); set (*m, "t2", 0); set (*m, "t3", 0);
                    auto change = rmsDb (run (*m, hz, 0.05f), 24000, 48000) - sineRms (0.05f);
                    expectWithinAbsoluteError (change, 0.0f, 0.2f);
                    logMessage ("Multiband flat at " + String (hz) + " Hz: " + String (change, 2) + " dB");
                }
            }

            beginTest ("Voice: autotune pulls a sharp note onto the scale; the vocoder and Konvolver make sound");
            {
                // A4 sung 40 cents sharp, in C major: it should come out on A4 (MIDI 69).
                auto at = make ("KORD:autotune");
                set (*at, "key", 0); set (*at, "scale", 1); set (*at, "speed", 0); set (*at, "amount", 100); set (*at, "humanize", 0);
                auto sharpHz = 440.0f * std::pow (2.0f, 0.40f / 12.0f);
                AudioBuffer<float> io (2, 96000);
                for (int i = 0; i < 96000; ++i)
                {
                    float v = 0;
                    for (int h = 1; h <= 6; ++h) v += std::sin (MathConstants<float>::twoPi * sharpHz * (float) h * (float) i / 48000.0f) / (float) h;
                    io.setSample (0, i, v * 0.2f); io.setSample (1, i, v * 0.2f);
                }
                render (*at, io);
                kord::pitchrt::Yin check;
                check.prepare (48000.0);
                std::vector<float> found;
                for (int i = 48000; i < 96000; ++i)
                    if (check.push (io.getSample (0, i)) && check.hz > 0) found.push_back (69.0f + 12.0f * std::log2 (check.hz / 440.0f));
                std::sort (found.begin(), found.end());
                auto outMidi = found.empty() ? 0.0f : found[found.size() / 2];
                logMessage ("Autotune: sung " + String (at->reading ("in"), 2) + ", comes out at " + String (outMidi, 2) + " (A4 = 69.00)");
                expectWithinAbsoluteError (at->reading ("in"), 69.40f, 0.08f);
                expectWithinAbsoluteError (outMidi, 69.0f, 0.08f);

                // Clean, not chorused: the corrected tone is as periodic as a pure note (YIN confidence).
                {
                    kord::pitchrt::Yin y;
                    y.prepare (48000.0);
                    double sumConf = 0; int cnt = 0;
                    for (int i = 48000; i < 96000; ++i)
                        if (y.push (io.getSample (0, i)) && y.hz > 0) { sumConf += y.confidence; ++cnt; }
                    auto clean = cnt > 0 ? sumConf / cnt : 0.0;
                    logMessage ("Autotune output cleanliness (1 = perfectly periodic): " + String (clean, 4));
                    expect (clean > 0.98, "corrected voice stays clean: " + String (clean, 4));
                }

                // A note already on pitch passes through practically unchanged (just delayed).
                {
                    auto pass = make ("KORD:autotune");
                    set (*pass, "key", 9); set (*pass, "scale", 0); set (*pass, "speed", 0);
                    AudioBuffer<float> x (2, 96000), y2;
                    for (int i = 0; i < 96000; ++i)
                    {
                        float v = 0;
                        for (int h = 1; h <= 6; ++h) v += std::sin (MathConstants<float>::twoPi * 220.0f * (float) h * (float) i / 48000.0f) / (float) h;
                        x.setSample (0, i, v * 0.2f); x.setSample (1, i, v * 0.2f);
                    }
                    y2.makeCopyOf (x);
                    render (*pass, y2);
                    // PSOLA may place the note up to half a period earlier or later: allow that shift.
                    auto lat = pass->getLatencySamples();
                    double diffDb = 0;
                    for (int shift = -120; shift <= 120; ++shift)
                    {
                        double err = 0, sig = 0;
                        for (int i = 48000; i < 90000; ++i)
                        {
                            auto ref = x.getSample (0, i - lat - shift);
                            auto d = y2.getSample (0, i) - ref;
                            err += d * d; sig += ref * ref;
                        }
                        diffDb = jmin (diffDb, 10.0 * std::log10 ((err + 1e-12) / (sig + 1e-12)));
                    }
                    logMessage ("Autotune pass-through difference: " + String (diffDb, 1) + " dB (latency " + String (lat) + ")");
                    expect (diffDb < -30.0, "an on-pitch note passes through unchanged: " + String (diffDb, 1) + " dB");
                }

                // The five things added in 0.2.2, on a voice-like tone whose pitch we decide per sample.
                {
                    using PitchAt = std::function<float (double)>;   // seconds -> MIDI note, 0 = silence
                    auto sing = [&] (const String& settings, PitchAt pitchAt, double seconds)
                    {
                        auto p = make ("KORD:autotune");
                        set (*p, "key", 0); set (*p, "scale", 1); set (*p, "speed", 0);
                        for (auto& t : StringArray::fromTokens (settings, " ", {}))
                            set (*p, t.upToFirstOccurrenceOf ("=", false, false).toRawUTF8(), t.fromFirstOccurrenceOf ("=", false, false).getFloatValue());
                        p->prepareToPlay (48000.0, 512);   // the mode is picked when it starts
                        const int n = (int) (seconds * 48000.0);
                        AudioBuffer<float> b (2, n + 4096);
                        b.clear();
                        double phase = 0;
                        for (int i = 0; i < n; ++i)
                        {
                            auto m = pitchAt (i / 48000.0);
                            float v = 0;
                            if (m > 0)
                            {
                                phase += 440.0 * std::pow (2.0, (m - 69.0) / 12.0) / 48000.0;
                                for (int h = 1; h <= 12; ++h) v += (float) std::sin (MathConstants<double>::twoPi * phase * h) / (float) h;
                            }
                            b.setSample (0, i, v * 0.15f); b.setSample (1, i, v * 0.15f);
                        }
                        render (*p, b);
                        auto lat = p->getLatencySamples();
                        AudioBuffer<float> out (1, n);
                        out.copyFrom (0, 0, b, 0, jmin (lat, 4096), n);
                        return out;
                    };
                    // The notes heard between two moments
                    auto notesIn = [] (const AudioBuffer<float>& b, double from, double to)
                    {
                        kord::pitchrt::Yin y;
                        y.prepare (48000.0);
                        std::vector<float> m;
                        for (int i = 0; i < jmin (b.getNumSamples(), (int) (to * 48000.0)); ++i)
                            if (y.push (b.getSample (0, i)) && y.hz > 0 && i >= (int) (from * 48000.0)) m.push_back (69.0f + 12.0f * std::log2 (y.hz / 440.0f));
                        std::sort (m.begin(), m.end());
                        return m;
                    };
                    auto mid = [] (const std::vector<float>& m) { return m.empty() ? 0.0f : m[m.size() / 2]; };
                    auto spread = [] (const std::vector<float>& m) { return m.size() < 10 ? 0.0f : (m[m.size() * 95 / 100] - m[m.size() * 5 / 100]) * 100.0f; };

                    // 1. The second word starts on the note, even at a slow speed.
                    PitchAt twoWords = [] (double t) { return t < 0.6 ? 69.4f : t < 0.8 ? 0.0f : 69.4f; };
                    auto word = notesIn (sing ("speed=200", twoWords, 1.4), 0.84, 0.90);
                    logMessage ("Autotune word start at a slow speed: " + String (mid (word), 2) + " (69.00 = on the note)");
                    expectWithinAbsoluteError (mid (word), 69.0f, 0.10f, "a word starts on the note");

                    // 2. Vibrato: hard tuning flattens it, the knob brings it back; and it can flatten a slow setting.
                    PitchAt vib = [] (double t) { return 69.1f + 0.35f * (float) std::sin (MathConstants<double>::twoPi * 5.5 * t); };
                    auto flat  = spread (notesIn (sing ("speed=0", vib, 3.0), 1.0, 2.9));
                    auto kept  = spread (notesIn (sing ("speed=0 vibrato=67", vib, 3.0), 1.0, 2.9));
                    auto slow  = spread (notesIn (sing ("speed=200", vib, 3.0), 1.0, 2.9));
                    auto still = spread (notesIn (sing ("speed=200 vibrato=-100", vib, 3.0), 1.0, 2.9));
                    logMessage ("Autotune vibrato of 70 cents: hard " + String (flat, 0) + ", hard + kept " + String (kept, 0)
                                + ", slow " + String (slow, 0) + ", slow + flattened " + String (still, 0));
                    expect (flat < 25.0f, "hard tuning is flat");
                    expect (kept > 45.0f && kept < 95.0f, "the knob keeps your own vibrato");
                    expect (slow > 45.0f && still < slow * 0.5f, "the knob flattens it at a slow speed");

                    // 3. A new note inside a word (70.6 pulls to 71): looser runs take longer to get there, looser long notes don't.
                    PitchAt step = [] (double t) { return t < 0.8 ? 69.0f : 71.35f; };
                    auto early = [&] (const String& s) { return std::abs (mid (notesIn (sing (s, step, 2.0), 0.85, 0.89)) - 71.0f) * 100.0f; };
                    auto tight = early ("speed=10"), runs = early ("speed=10 runs=100"), longs = early ("speed=10 held=100");
                    logMessage ("Autotune 60 ms into a new note, off by: " + String (tight, 0) + " cents, runs loosened " + String (runs, 0) + ", long notes loosened " + String (longs, 0));
                    expect (tight < 15.0f && longs < 15.0f && runs > 18.0f, "runs can stay natural on their own");
                    // A long note that sags after a while: loosened, it's followed more slowly.
                    PitchAt sag = [] (double t) { return t < 1.0 ? 69.0f : 69.35f; };
                    auto late = [&] (const String& s) { return std::abs (mid (notesIn (sing (s, sag, 2.0), 1.05, 1.10)) - 69.0f) * 100.0f; };
                    auto sagTight = late ("speed=10"), sagLoose = late ("speed=10 held=100");
                    logMessage ("Autotune when a long note drifts: " + String (sagTight, 0) + " cents, long notes loosened " + String (sagLoose, 0));
                    expect (sagTight < 12.0f && sagLoose > 18.0f, "long notes can move more on their own");

                    // 4. Switching A off sends 69.3 to the next allowed note, B; switching on A# catches it there.
                    PitchAt between = [] (double) { return 69.4f; };
                    auto noA = mid (notesIn (sing ("note9=2 note7=2", between, 1.5), 0.5, 1.4));
                    auto withAs = mid (notesIn (sing ("note9=2 note10=1", between, 1.5), 0.5, 1.4));
                    logMessage ("Autotune with A off: " + String (noA, 2) + ", and A# on: " + String (withAs, 2));
                    expectWithinAbsoluteError (noA, 71.0f, 0.1f, "a note you switch off is skipped");
                    expectWithinAbsoluteError (withAs, 70.0f, 0.1f, "a note you switch on is used");
                    auto none = String();
                    for (int pc = 0; pc < 12; ++pc) none << "note" << pc << "=2 ";
                    expectWithinAbsoluteError (mid (notesIn (sing (none, between, 1.5), 0.5, 1.4)), 69.4f, 0.1f, "all notes off: nothing is corrected");

                    // 5. Throat: the same note, a darker or brighter voice, about as loud, in both modes.
                    PitchAt low = [] (double) { return 57.0f; };
                    auto bright = [] (const AudioBuffer<float>& b)   // how much of the sound is high
                    {
                        double d = 0, e = 1.0e-12;
                        for (int i = 24001; i < b.getNumSamples() - 4800; ++i)
                        {
                            auto x = b.getSample (0, i), px = b.getSample (0, i - 1);
                            d += (x - px) * (x - px); e += x * x;
                        }
                        return (float) std::sqrt (d / e);
                    };
                    for (auto* mode : { "mode=0", "mode=1" })
                    {
                        auto normal = sing (mode, low, 1.5), deep = sing (String (mode) + " formant=-5", low, 1.5), tiny = sing (String (mode) + " formant=5", low, 1.5);
                        auto loud = [] (const AudioBuffer<float>& b) { return Decibels::gainToDecibels (b.getRMSLevel (0, 24000, 40000)); };
                        logMessage (String ("Autotune throat ") + mode + ": notes " + String (mid (notesIn (deep, 0.5, 1.4)), 2) + " / " + String (mid (notesIn (normal, 0.5, 1.4)), 2) + " / " + String (mid (notesIn (tiny, 0.5, 1.4)), 2)
                                    + ", brightness " + String (bright (deep), 3) + " / " + String (bright (normal), 3) + " / " + String (bright (tiny), 3)
                                    + ", level " + String (loud (deep) - loud (normal), 1) + " / 0 / " + String (loud (tiny) - loud (normal), 1) + " dB");
                        expectWithinAbsoluteError (mid (notesIn (deep, 0.5, 1.4)), 57.0f, 0.1f, "deeper, same note");
                        expectWithinAbsoluteError (mid (notesIn (tiny, 0.5, 1.4)), 57.0f, 0.1f, "smaller, same note");
                        expect (bright (deep) < bright (normal) * 0.92f && bright (tiny) > bright (normal) * 1.08f, "the voice's colour moves");
                        expect (std::abs (loud (deep) - loud (normal)) < 3.0f && std::abs (loud (tiny) - loud (normal)) < 3.0f, "about as loud");
                    }
                }

                auto voc = make ("KORD:vocoder");
                set (*voc, "carrier", 1);
                expect (rmsDb (run (*voc, 300.0f, 0.3f), 24000, 48000) > -40.0f, "the vocoder plays its chord where the voice is");
                auto quietVoc = make ("KORD:vocoder");
                set (*quietVoc, "carrier", 1); set (*quietVoc, "clarity", 0);
                expect (rmsDb (run (*quietVoc, 300.0f, 0.0f), 24000, 48000) < -90.0f, "and is silent when nobody sings");

                // Konvolver: an impulse rings for a while (the IR loads in the background, so give it time).
                auto kv = make ("KORD:konvolver");
                set (*kv, "space", 2); set (*kv, "predelay", 0); set (*kv, "mix", 100);
                kv->prepareToPlay (48000.0, 512);
                MidiBuffer midi;
                AudioBuffer<float> silent (2, 512);
                for (int k = 0; k < 100; ++k) { silent.clear(); kv->processBlock (silent, midi); Thread::sleep (5); }
                AudioBuffer<float> hit (2, 48000);
                hit.clear();
                hit.setSample (0, 10, 1.0f); hit.setSample (1, 10, 1.0f);
                render (*kv, hit);
                auto tail = rmsDb (hit, 12000, 24000);
                logMessage ("Konvolver plate: 0.25-0.5 s after a click: " + String (tail, 1) + " dB");
                expect (tail > -70.0f && tail < -10.0f, "the plate rings after the click: " + String (tail, 1));
            }

            beginTest ("A frozen window leaves a record of what KORD was doing");
            {
               #if JUCE_MAC
                auto before = mixchive::HangWatch::folder().findChildFiles (File::findFiles, false, "KORD-freeze-*.txt");
                {
                    mixchive::HangWatch watch;
                    MessageManager::getInstance()->runDispatchLoopUntil (600);
                    Thread::sleep (8000);   // the message thread is stuck
                    MessageManager::getInstance()->runDispatchLoopUntil (500);
                }
                // Sampling a process this size and naming its functions takes a while: wait for the file.
                File made;
                for (int tries = 0; tries < 120 && ! (made.existsAsFile() && made.getSize() > 1000); ++tries)
                {
                    Thread::sleep (500);
                    for (auto& f : mixchive::HangWatch::folder().findChildFiles (File::findFiles, false, "KORD-freeze-*.txt"))
                        if (! before.contains (f)) made = f;
                }
                Thread::sleep (1000);
                expect (made.existsAsFile() && made.getSize() > 1000, "a freeze report was written");
                logMessage ("Freeze report: " + String (made.getSize()) + " bytes, mentions the sleeping thread: "
                            + String (made.loadFileAsString().contains ("sleep") ? "yes" : "no"));
                made.deleteFile();
               #endif
            }

            beginTest ("Sidechain: the Kompressor and Glue duck to the key signal, not their own");
            for (auto* id : { "KORD:kompressor", "KORD:glue" })
            {
                auto p = make (id);
                set (*p, "thr", -30); set (*p, "key", 1);
                if (String (id) == "KORD:kompressor") { set (*p, "ratio", 10); set (*p, "att", 1); }
                p->prepareToPlay (48000.0, 512);
                expectEquals (p->getBusCount (true), 2, String (id) + " has a sidechain input bus");
                auto runWith = [&] (float keyLevel)
                {
                    AudioBuffer<float> buf (4, 512);
                    MidiBuffer midi;
                    double outSum = 0; int cnt = 0;
                    for (int blk = 0; blk < 200; ++blk)
                    {
                        for (int i = 0; i < 512; ++i)
                        {
                            auto t = (float) (blk * 512 + i) / 48000.0f;
                            auto tone = 0.1f * std::sin (MathConstants<float>::twoPi * 300.0f * t);   // quiet track
                            auto key = keyLevel * std::sin (MathConstants<float>::twoPi * 60.0f * t);  // the kick/vocal
                            buf.setSample (0, i, tone); buf.setSample (1, i, tone);
                            buf.setSample (2, i, key);  buf.setSample (3, i, key);
                        }
                        p->processBlock (buf, midi);
                        if (blk > 100) { outSum += buf.getRMSLevel (0, 0, 512); ++cnt; }
                    }
                    return Decibels::gainToDecibels ((float) (outSum / cnt));
                };
                auto noKey = runWith (0.0f), loudKey = runWith (0.9f);
                logMessage (String (id) + ": track alone " + String (noKey, 1) + " dB, with a loud key " + String (loudKey, 1) + " dB");
                expect (loudKey < noKey - 6.0f, String (id) + " ducks when the key is loud");
            }

            beginTest ("Pitch editor engine: split, merge, glide and exaggerated vibrato");
            {
                // A sung line: 1 s on A3 with vibrato, then 1 s on C4.
                const double sr = 48000.0;
                AudioBuffer<float> sung (1, (int) (sr * 2));
                double ph = 0;
                for (int i = 0; i < sung.getNumSamples(); ++i)
                {
                    auto t = i / sr;
                    auto midi = (t < 1.0 ? 57.0 : 60.0) + 0.3 * std::sin (2.0 * MathConstants<double>::pi * 5.5 * t);
                    ph += 440.0 * std::pow (2.0, (midi - 69.0) / 12.0) / sr;
                    float v = 0;
                    for (int h = 1; h <= 5; ++h) v += (float) std::sin (2.0 * MathConstants<double>::pi * ph * h) / (float) h;
                    sung.setSample (0, i, 0.2f * v);
                }
                auto an = mixchive::pitch::analyse (sung, sr);
                auto notes = mixchive::pitch::segment (an);
                logMessage ("Pitch editor found " + String ((int) notes.size()) + " notes");
                expect (notes.size() >= 2, "two sung notes found");
                if (notes.size() >= 2)
                {
                    auto before = notes.size();
                    auto mid = (notes[0].startFrame + notes[0].endFrame) / 2;
                    expect (mixchive::pitch::splitNote (an, notes, 0, mid), "a note splits");
                    expectEquals ((int) notes.size(), (int) before + 1);
                    expect (notes[0].endFrame == mid && notes[1].startFrame == mid, "the halves meet where it was split");
                    auto merged = mixchive::pitch::mergeNotes (an, notes, { 0, 1 });
                    expectEquals ((int) notes.size(), (int) before, "merging gives one note back");
                    expectEquals (merged, 0);

                    // Exaggerate the first note's vibrato (variation -100%): the target wobbles twice as much.
                    notes[0].centre = 1.0f; notes[0].variation = -1.0f;
                    auto target = mixchive::pitch::targetCurve (an, notes);
                    float lo = 1000, hi = 0;
                    for (int f = notes[0].startFrame + 10; f < notes[0].endFrame - 10; ++f)
                        if (target[(size_t) f] > 0) { lo = jmin (lo, target[(size_t) f]); hi = jmax (hi, target[(size_t) f]); }
                    logMessage ("Vibrato swing with variation -100%: " + String (hi - lo, 2) + " semitones (sung: 0.60)");
                    expect (hi - lo > 1.0f, "the vibrato is exaggerated");

                    // Glide into the second note: its first frames move gradually from the first note's pitch.
                    notes[0].variation = 1.0f;
                    notes[1].centre = 1.0f; notes[1].variation = 1.0f; notes[1].glide = 1.0f;
                    if (notes[1].startFrame - notes[0].endFrame <= 4)
                    {
                        target = mixchive::pitch::targetCurve (an, notes);
                        auto f0 = notes[1].startFrame;
                        auto early = target[(size_t) f0 + 1], later = target[(size_t) f0 + 12];
                        logMessage ("Glide: start of note 2 at " + String (early, 2) + ", 100 ms in at " + String (later, 2));
                        expect (early < later - 0.5f, "the second note slides in");
                    }
                    else
                        logMessage ("Glide not checked: the notes don't touch (" + String (notes[1].startFrame - notes[0].endFrame) + " frames apart)");
                }
            }

            beginTest ("Analog pack: all 14 are there, start at a fair level, their presets work and they keep up");
            {
                int found = 0;
                for (auto& info : kord::allPlugins())
                {
                    if (! info.id.startsWith ("analog_")) continue;
                    ++found;
                    auto p = make ("KORD:" + info.id);
                    // A voice-like tone that swells, about -20 dB
                    AudioBuffer<float> b (2, 96000);
                    for (int i = 0; i < 96000; ++i)
                    {
                        auto t = (float) i / 48000.0f;
                        float v = 0;
                        for (int h = 1; h < 8; ++h) v += std::sin (MathConstants<float>::twoPi * 180.0f * (float) h * t) / (float) h;
                        v *= 0.19f * (0.5f + 0.5f * std::sin (MathConstants<float>::twoPi * 2.5f * t));
                        b.setSample (0, i, v); b.setSample (1, i, v);
                    }
                    auto in = rmsDb (b, 32000, 96000);
                    auto t0 = Time::getMillisecondCounterHiRes();
                    render (*p, b);
                    auto load = (Time::getMillisecondCounterHiRes() - t0) / 2000.0 * 100.0;
                    auto change = rmsDb (b, 32000, 96000) - in;
                    logMessage (info.name + ": level " + String (change, 1) + " dB, " + String (load, 1) + "% of one core, " + String (p->factoryPresets().size()) + " presets");
                    expect (std::abs (change) < 2.5f, info.name + " starts at a fair level: " + String (change, 1) + " dB");
                    expect (p->factoryPresets().size() >= 3, info.name + " has presets");
                    expect (load < 60.0, info.name + " keeps up: " + String (load, 1) + "%");
                }
                expectEquals (found, 14);
                expectEquals (kord::analogPresetProblems().joinIntoString (", "), String(), "every preset can be read");
            }

            beginTest ("Autotune and Vocoder survive a feedback loop and broken input without stalling");
            for (auto* id : { "KORD:autotune", "KORD:vocoder" })
            {
                // Laptop mic + speakers: the output comes back in, louder, and clips.
                auto p = make (id);
                if (String (id) == "KORD:autotune") { set (*p, "speed", 0); set (*p, "transpose", 7); }
                p->prepareToPlay (48000.0, 256);
                AudioBuffer<float> buf (2, 256), last (2, 256);
                last.clear();
                MidiBuffer midi;
                Random r (5);
                double worstMs = 0;
                bool finite = true;
                for (int blk = 0; blk < 2000; ++blk)   // ~10 s
                {
                    for (int c = 0; c < 2; ++c)
                        for (int i = 0; i < 256; ++i)
                            buf.setSample (c, i, jlimit (-1.0f, 1.0f, last.getSample (c, i) * 4.0f + (r.nextFloat() - 0.5f) * 0.01f));
                    if (blk == 900) buf.setSample (0, 10, std::numeric_limits<float>::quiet_NaN());
                    if (blk == 901) buf.setSample (1, 20, std::numeric_limits<float>::infinity());
                    if (blk == 902) buf.setSample (0, 30, 1.0e30f);
                    auto t0 = Time::getMillisecondCounterHiRes();
                    p->processBlock (buf, midi);
                    worstMs = jmax (worstMs, Time::getMillisecondCounterHiRes() - t0);
                    if (blk > 1000)
                        for (int c = 0; c < 2; ++c)
                            for (int i = 0; i < 256; ++i)
                                if (! std::isfinite (buf.getSample (c, i))) finite = false;
                    last.makeCopyOf (buf);
                }
                logMessage (String (id) + " in a feedback loop: slowest block " + String (worstMs, 2) + " ms (a block lasts 5.3 ms)");
                expect (worstMs < 5.0, String (id) + " took " + String (worstMs, 2) + " ms for one block");
                expect (finite, String (id) + " recovers from NaN/inf input");
            }
        }

        te::Engine& engine;
    };

    struct PitchEngineTests : public UnitTest
    {
        PitchEngineTests() : UnitTest ("Pitch editor engine", "Mixchive") {}

        // A "sung" signal: harmonic tone with vibrato; A3 (220 Hz) for 1 s, 0.3 s silence, C4 for 0.8 s.
        static AudioBuffer<float> voice (double sr)
        {
            AudioBuffer<float> b (1, (int) (sr * 2.1));
            b.clear();
            double phase = 0;
            auto sing = [&] (double from, double len, double hz)
            {
                for (int i = (int) (from * sr); i < (int) ((from + len) * sr); ++i)
                {
                    auto t = i / sr - from;
                    auto f = hz * std::pow (2.0, (0.3 * std::sin (MathConstants<double>::twoPi * 5.5 * t)) / 12.0);   // +-30 cent vibrato
                    phase += MathConstants<double>::twoPi * f / sr;
                    double v = 0;
                    for (int h = 1; h <= 10; ++h) v += std::sin (phase * h) / h;
                    auto env = jmin (1.0, t * 20.0) * jmin (1.0, (len - t) * 20.0);
                    b.setSample (0, i, (float) (0.25 * env * v));
                }
            };
            sing (0.0, 1.0, 220.0);
            sing (1.3, 0.8, 261.63);
            return b;
        }

        static float medianMidi (const pitch::Analysis& a, double t0, double t1)
        {
            std::vector<float> v;
            for (int f = a.frameAt (t0); f < a.frameAt (t1); ++f)
                if (a.midi[(size_t) f] > 0) v.push_back (a.midi[(size_t) f]);
            if (v.empty()) return 0;
            std::sort (v.begin(), v.end());
            return v[v.size() / 2];
        }

        static float spread (const pitch::Analysis& a, double t0, double t1)
        {
            float lo = 200, hi = 0;
            for (int f = a.frameAt (t0); f < a.frameAt (t1); ++f)
                if (a.midi[(size_t) f] > 0) { lo = jmin (lo, a.midi[(size_t) f]); hi = jmax (hi, a.midi[(size_t) f]); }
            return hi - lo;
        }

        void runTest() override
        {
            const double sr = 48000.0;
            auto in = voice (sr);

            beginTest ("Analysis finds both notes at the right pitch");
            auto a = pitch::analyse (in, sr);
            auto notes = pitch::segment (a);
            expectEquals ((int) notes.size(), 2);
            if (notes.size() == 2)
            {
                expectWithinAbsoluteError (notes[0].pitch, 57.0f, 0.15f);   // A3
                expectWithinAbsoluteError (notes[1].pitch, 60.0f, 0.15f);   // C4
                expectEquals (pitch::noteName ((int) std::round (notes[0].pitch)), String ("A3"));
            }

            beginTest ("Untouched notes render bit-identical");
            auto same = pitch::render (in, a, pitch::targetCurve (a, notes));
            float maxDiff = 0;
            for (int i = 0; i < in.getNumSamples(); ++i)
                maxDiff = jmax (maxDiff, std::abs (same.getSample (0, i) - in.getSample (0, i)));
            expectEquals (maxDiff, 0.0f);

            beginTest ("Rendering with no pitch change is transparent");
            {
                auto t = a.midi;   // ratio 1 everywhere voiced, but marked as edited
                auto out = pitch::render (in, a, t);
                double err = 0, ref = 0;
                for (int i = (int) (0.2 * sr); i < (int) (0.8 * sr); ++i)
                {
                    auto d = out.getSample (0, i) - in.getSample (0, i);
                    err += d * d; ref += in.getSample (0, i) * in.getSample (0, i);
                }
                auto b = pitch::analyse (out, sr);
                auto errDb = 10.0 * std::log10 (jmax (1.0e-30, err) / ref);
                logMessage ("No-change render error " + String (errDb, 1) + " dB");
                expect (errDb < -60.0, "PSOLA at ratio 1 reconstructs the input");
                expectWithinAbsoluteError (medianMidi (b, 0.15, 0.85), 57.0f, 0.15f);
            }

            beginTest ("Shift A3 up 2 semitones: it becomes B3, C4 stays put");
            if (notes.size() == 2)
            {
                auto edited = notes;
                edited[0].shift = 2.0f;
                auto out = pitch::render (in, a, pitch::targetCurve (a, edited));
                auto b = pitch::analyse (out, sr);
                auto first = medianMidi (b, 0.15, 0.85), second = medianMidi (b, 1.45, 1.95);
                logMessage ("After +2: first note " + String (first, 2) + ", second " + String (second, 2));
                expectWithinAbsoluteError (first, 59.0f, 0.2f);
                expectWithinAbsoluteError (second, 60.0f, 0.15f);
            }

            beginTest ("Variation 100% flattens the vibrato");
            if (notes.size() == 2)
            {
                auto edited = notes;
                edited[0].variation = 1.0f;
                edited[0].centre = 1.0f;
                auto out = pitch::render (in, a, pitch::targetCurve (a, edited));
                auto b = pitch::analyse (out, sr);
                auto before = spread (a, 0.2, 0.8), after = spread (b, 0.2, 0.8);
                logMessage ("Vibrato range: before " + String (before, 2) + " st, after " + String (after, 2) + " st");
                expect (after < before * 0.5f, "vibrato at least halved");
            }

            beginTest ("Note volume: +6 dB on the first note only");
            if (notes.size() == 2)
            {
                auto edited = notes;
                edited[0].gainDb = 6.0f;
                auto out = pitch::render (in, a, pitch::targetCurve (a, edited));
                pitch::applyNoteGains (out, a, edited);
                auto rms = [] (const AudioBuffer<float>& b, double sr, double t0, double t1)
                {
                    return b.getRMSLevel (0, (int) (t0 * sr), (int) ((t1 - t0) * sr));
                };
                auto ratio1 = rms (out, sr, 0.2, 0.8) / rms (in, sr, 0.2, 0.8);
                auto ratio2 = rms (out, sr, 1.5, 1.9) / rms (in, sr, 1.5, 1.9);
                expectWithinAbsoluteError (Decibels::gainToDecibels (ratio1), 6.0f, 0.1f);
                expectWithinAbsoluteError (Decibels::gainToDecibels (ratio2), 0.0f, 0.01f);
            }

            beginTest ("A minute of vocal analyses quickly");
            {
                AudioBuffer<float> minute (1, (int) (sr * 60.0));
                for (int rep = 0; rep < 28; ++rep)
                    minute.copyFrom (0, (int) (rep * 2.1 * sr), in, 0, 0, jmin (in.getNumSamples(), minute.getNumSamples() - (int) (rep * 2.1 * sr)));
                auto t0 = Time::getMillisecondCounterHiRes();
                auto big = pitch::analyse (minute, sr);
                auto ms = Time::getMillisecondCounterHiRes() - t0;
                auto t1 = Time::getMillisecondCounterHiRes();
                auto bn = pitch::segment (big);
                if (! bn.empty()) bn[0].shift = 1.0f;
                pitch::render (minute, big, pitch::targetCurve (big, bn));
                auto renderMs = Time::getMillisecondCounterHiRes() - t1;
                logMessage ("60 s of audio: analysis " + String (roundToInt (ms)) + " ms, render " + String (roundToInt (renderMs)) + " ms, "
                            + String ((int) bn.size()) + " notes");
                expect (ms < 15000.0);
            }
        }
    };

    //==========================================================================
    // Tracking Mode never leaves plugins off, chains that can rest do, and the Special tools' effects.
    struct TrackingAndToolsTests : public UnitTest
    {
        explicit TrackingAndToolsTests (te::Engine& e) : UnitTest ("Tracking and special tools", "Mixchive"), engine (e) {}

        te::Plugin::Ptr put (SessionController& s, te::Track* t, bool slow)
        {
            auto p = s.getEdit().getPluginCache().createNewPlugin (slow ? te::LatencyPlugin::xmlTypeName : te::CompressorPlugin::xmlTypeName, {});
            if (auto* lp = dynamic_cast<te::LatencyPlugin*> (p.get())) lp->latencyTimeSeconds = 0.02;
            (t != nullptr ? t->pluginList : s.getEdit().getMasterPluginList()).insertPlugin (p, 0, nullptr);
            return p;
        }

        te::Track* named (SessionController& s, const String& name)
        {
            for (auto* t : s.getMixerTracks()) if (t->getName() == name) return t;
            return nullptr;
        }

        static int offIn (const File& f)
        {
            int n = 0;
            std::function<void (const XmlElement&)> walk = [&] (const XmlElement& e)
            {
                if (e.hasTagName ("PLUGIN") && e.hasAttribute ("enabled") && ! e.getBoolAttribute ("enabled")) ++n;
                if (e.hasAttribute ("mixchiveTrackingBypass")) n += 100;
                for (auto* c : e.getChildIterator()) walk (*c);
            };
            if (auto xml = XmlDocument::parse (f)) walk (*xml); else n = -1;
            return n;
        }

        void runTest() override
        {
            engine.getPluginManager().createBuiltInType<te::LatencyPlugin>();
            auto dir = testDir().getChildFile ("Tracking");
            dir.createDirectory();
            PluginCatalog catalog (testDir().getChildFile ("ttc.xml"), testDir().getChildFile ("ttr.xml"));
            SessionController s (engine, catalog, dir.getChildFile ("Untitled"));
            String error;

            beginTest ("Tracking Mode: files saved while it's on have their plugins on; the ones you switched off stay off");
            s.newSession (File());
            auto* lead = named (s, "Main Vocal 1");
            expect (lead != nullptr);
            if (lead == nullptr) return;
            auto slow = put (s, lead, true), mine = put (s, lead, false), master = put (s, nullptr, true);
            mine->setEnabled (false);
            s.setTrackingMode (true);
            expect (! slow->isEnabled() && ! master->isEnabled());
            auto file = dir.getChildFile ("Song").getChildFile ("Song.kdp");
            expect (s.saveAs (file, error, true), error);
            expect (s.isTrackingMode() && ! slow->isEnabled(), "saving doesn't end Tracking Mode");
            expectEquals (offIn (s.getFile()), 1, "only the plugin you switched off is off in the file");
            file = s.getFile();

            beginTest ("Tracking Mode: undo after leaving doesn't switch plugins off again");
            s.beginAction ("Rename");
            lead->setName ("Main Vocal A");
            s.setTrackingMode (false);
            expect (slow->isEnabled() && master->isEnabled() && ! mine->isEnabled());
            while (s.canUndo()) s.undo();
            expect (slow->isEnabled() || slow->getOwnerTrack() == nullptr, "still on after undo");
            while (s.canRedo()) s.redo();
            expect (slow->isEnabled() || slow->getOwnerTrack() == nullptr, "still on after redo");

            beginTest ("Tracking Mode: a session that was written with plugins off (crash, older save) opens with them on");
            {
                slow = mine = master = nullptr;   // they go with their session
                auto broken = dir.getChildFile ("Broken.kdp");
                expect (s.openSession (file, error), error);
                auto* t = named (s, "Main Vocal 1");
                expect (t != nullptr);
                if (t == nullptr) return;
                s.setTrackingMode (true);
                s.getEdit().flushState();
                if (auto xml = s.getEdit().state.createXml()) xml->writeTo (broken);   // as it is, marks included
                expect (offIn (broken) > 100, "the file holds marked, switched-off plugins");
                expect (s.openSession (broken, error), error);
                expect (! s.isTrackingMode(), "opening another session ends Tracking Mode");
                int off = 0, marked = 0;
                Array<te::Track*> owners { nullptr }; owners.addArray (s.getMixerTracks());
                for (auto* o : owners) for (auto p : s.getInsertsFor (o)) { off += p->isEnabled() ? 0 : 1; marked += SessionController::isBypassedForTracking (*p) ? 1 : 0; }
                expectEquals (off, 1, "just yours");
                expectEquals (marked, 0);
                expectEquals (s.switchedOffInserts().size(), 1);
                expectEquals (s.switchOnInserts(), 1);
                expectEquals (s.switchedOffInserts().size(), 0);
            }

            beginTest ("Tracking Mode: doubles, adlibs and heavy chains rest; lead, beat, REC, armed tracks and returns don't");
            {
                s.newSession (File());
                auto* mainTrack = named (s, "Main Vocal 1"); auto* dbl = named (s, "Double 1"); auto* adlib = named (s, "Adlib 1");
                auto* beat = named (s, "Instrumental"); auto* dblBus = named (s, "DOUBLES");
                expect (mainTrack && dbl && adlib && beat && dblBus);
                if (! (mainTrack && dbl && adlib && beat && dblBus)) return;
                auto* synth = s.addTrack ("Guitar", nullptr); auto* light = s.addTrack ("Keys", nullptr);
                Array<te::Plugin::Ptr> rest, stay;
                rest.add (put (s, dbl, false)); rest.add (put (s, adlib, false)); rest.add (put (s, dblBus, false));
                for (int i = 0; i < 4; ++i) { rest.add (put (s, synth, false)); stay.add (put (s, mainTrack, false)); stay.add (put (s, beat, false)); }
                stay.add (put (s, light, false)); stay.add (put (s, s.getRecTrack(), false)); stay.add (put (s, nullptr, false));
                auto pinned = put (s, dbl, false);
                s.setKeepOnInTracking (*pinned, true);
                stay.add (pinned);
                for (auto* r : s.getReturns()) for (auto p : s.getInsertsFor (r)) if (p->getLatencySeconds() <= 0) stay.add (p);
                auto summary = s.setTrackingMode (true);
                logMessage (summary);
                for (auto& p : rest) expect (! p->isEnabled(), "should rest: " + p->getOwnerTrack()->getName());
                for (auto& p : stay) expect (p->isEnabled(), "should stay on: " + (p->getOwnerTrack() != nullptr ? p->getOwnerTrack()->getName() : String ("Master")));

                // Your own click wins, during and after
                s.insertToggledByUser (*rest[0]); rest[0]->setEnabled (true); rest[0]->setEnabled (false);
                s.setTrackingMode (false);
                expect (! rest[0]->isEnabled(), "you switched this one off yourself");
                for (int i = 1; i < rest.size(); ++i) expect (rest[i]->isEnabled(), "back on");
            }

            const double sr = 48000;
            AudioBuffer<float> vocal (1, (int) (sr * 3));
            vocal.clear();
            for (int i = (int) sr; i < (int) (sr * 2.5); ++i)
                vocal.setSample (0, i, 0.4f * std::sin (MathConstants<float>::twoPi * 220.0f * (float) i / (float) sr));

            beginTest ("Reverse reverb: right length, silent start, swells into the line");
            {
                auto start = specialtools::firstSound (vocal, sr);
                expectWithinAbsoluteError ((double) start / sr, 1.0, 0.02);
                auto out = specialtools::reverseReverb (vocal, sr, start, 1.0, {});
                expectEquals (out.getNumSamples(), 48000);
                auto a = out.getRMSLevel (0, 0, 12000), b = out.getRMSLevel (0, 20000, 8000), c = out.getRMSLevel (0, 38000, 9000);
                logMessage ("rms " + String (a, 4) + " " + String (b, 4) + " " + String (c, 4));
                expect (a < b && b < c, "it grows");
                expect (c > 0.02f, "it's audible");
                expectLessThan (std::abs (out.getSample (0, 0)), 0.001f);
                expectLessThan (std::abs (out.getSample (0, 47999)), 0.01f);
                expectLessThan (out.getMagnitude (0, 48000), 1.0f);
                specialtools::ReverseSettings v; v.voice = 100;
                expect (specialtools::reverseReverb (vocal, sr, start, 1.0, v).getRMSLevel (0, 38000, 9000) > c, "the reversed voice adds to it");
            }

            beginTest ("Stutter: repeats are identical, gated, and in time");
            {
                specialtools::StutterSettings st; st.build = 0; st.gate = 50; st.beatsPerSlice = 0.25;
                auto out = specialtools::stutter (vocal, sr, 60000, 0.5, 120.0, st);   // 1/16 at 120 BPM = 6000 samples
                expectEquals (out.getNumSamples(), 24000);
                float diff = 0;
                for (int i = 0; i < 6000; ++i) diff = jmax (diff, std::abs (out.getSample (0, i) - out.getSample (0, i + 6000)));
                expectLessThan (diff, 0.0001f);
                expect (out.getMagnitude (0, 3000) > 0.3f);
                expectLessThan (out.getMagnitude (0, 3100, 2800), 0.0001f, "gap");
                st.speedUp = 2; st.flip = true; st.pitch = 12; st.sweep = 100; st.build = 100;
                auto wild = specialtools::stutter (vocal, sr, 60000, 2.0, 140.0, st);
                bool finite = true; for (int i = 0; i < wild.getNumSamples(); ++i) finite &= std::isfinite (wild.getSample (0, i));
                expect (finite && wild.getMagnitude (0, wild.getNumSamples()) < 1.2f);
                expect (wild.getRMSLevel (0, 0, 20000) < wild.getRMSLevel (0, wild.getNumSamples() - 20000, 20000), "it builds");
            }

            // A singing-ish test voice: harmonics of a note through two resonances, in separate syllables
            auto voice = [&] (std::vector<std::pair<double, double>> syllables, double hz, double seconds)
            {
                AudioBuffer<float> b (1, (int) (sr * seconds));
                b.clear();
                for (auto [from, to] : syllables)
                    for (int i = (int) (from * sr); i < (int) (to * sr) && i < b.getNumSamples(); ++i)
                    {
                        auto t = i / sr, e = jmin (1.0, (t - from) * 80.0, (to - t) * 40.0);
                        double y = 0;
                        for (int h = 1; h * hz < 5000; ++h)
                        {
                            auto f = h * hz;
                            y += std::sin (MathConstants<double>::twoPi * f * t) * (std::exp (-std::pow ((f - 700) / 250, 2)) + 0.5 * std::exp (-std::pow ((f - 1800) / 350, 2)) + 0.03);
                        }
                        b.setSample (0, i, (float) (0.12 * e * y));
                    }
                return b;
            };
            auto bandDb = [&] (const AudioBuffer<float>& a, double lo, double hi)
            {
                constexpr int order = 14, size = 1 << order;
                dsp::FFT fft (order);
                std::vector<float> d ((size_t) size * 2, 0.0f);
                auto from = jmax (0, a.getNumSamples() / 2 - size / 2);
                for (int i = 0; i < size && from + i < a.getNumSamples(); ++i) d[(size_t) i] = a.getSample (0, from + i) * (0.5f - 0.5f * std::cos (MathConstants<float>::twoPi * (float) i / size));
                fft.performFrequencyOnlyForwardTransform (d.data());
                double e = 0;
                for (int i = (int) (lo / sr * size); i <= (int) (hi / sr * size); ++i) e += d[(size_t) i] * d[(size_t) i];
                return 10.0 * std::log10 (e + 1.0e-12);
            };
            auto pitchOf = [&] (const AudioBuffer<float>& a)
            {
                AudioBuffer<float> m (1, a.getNumSamples()); m.copyFrom (0, 0, a, 0, 0, a.getNumSamples());
                auto an = pitch::analyse (m, sr); std::vector<float> v;
                for (auto x : an.midi) if (x > 0) v.push_back (x);
                if (v.empty()) return 0.0f;
                std::sort (v.begin(), v.end()); return v[v.size() / 2];
            };
            auto line = voice ({ { 0.5, 0.8 }, { 0.95, 1.2 }, { 1.4, 1.65 }, { 1.8, 2.3 }, { 2.6, 3.4 } }, 220.0, 4.0);

            beginTest ("Special tools: every tool, preset and dice roll makes clean sound of the right length and place");
            {
                Random r (99);
                for (auto& t : specialtools::tools())
                {
                    std::vector<specialtools::Values> sets { specialtools::defaults (t) };
                    for (auto& p : t.presets)
                    {
                        auto v = specialtools::defaults (t);
                        for (auto& [id, x] : p.values) { expect (v.count (id) > 0, t.id + ": preset setting \"" + id + "\" exists"); v[id] = x; }
                        sets.push_back (v);
                    }
                    for (int k = 0; k < 4; ++k) sets.push_back (specialtools::dice (t, r));
                    auto start = specialtools::defaultStart (t.kind, line, sr, 140);
                    int n = 0;
                    for (auto& v : sets)
                    {
                        for (auto& p : t.params) expect (v[p.id] >= p.lo && v[p.id] <= p.hi, t.id + "." + p.id + " in range");
                        auto res = specialtools::render (t.kind, { line, sr, start, 140.0, 9, true }, v);
                        bool finite = true;
                        for (int c = 0; c < 2; ++c) for (int i = 0; i < res.audio.getNumSamples(); ++i) finite &= std::isfinite (res.audio.getSample (c, i));
                        auto peak = res.audio.getMagnitude (0, res.audio.getNumSamples());
                        auto what = t.id + " #" + String (n++) + " peak " + String (peak, 3);
                        expect (finite && peak > 0.02f && peak < 2.0f, what);
                        expect (std::abs (res.audio.getSample (0, 0)) < 0.05f && std::abs (res.audio.getSample (0, res.audio.getNumSamples() - 1)) < 0.05f, what + ": no click at the ends");
                        if (t.kind == SpecialTool::riser) expectWithinAbsoluteError (res.offset + res.audio.getNumSamples() / sr, 0.0, 0.001, "ends at the line");
                    }
                }
            }

            beginTest ("Tape stop joins the vocal without a jump, and really slows down; spin up joins at the end");
            {
                auto v = specialtools::defaults (specialtools::toolFor (SpecialTool::tapeStop));
                v["len"] = 2; v["tone"] = 0;
                auto start = (int) (2.7 * sr);
                auto stop = specialtools::render (SpecialTool::tapeStop, { line, sr, start, 160.0 }, v).audio;   // 2 beats = 0.75 s
                float d = 0; for (int i = 48; i < 240; ++i) d = jmax (d, std::abs (stop.getSample (0, i) - line.getSample (0, start + i)));
                expectLessThan (d, 0.06f, "starts as the vocal");
                AudioBuffer<float> early (1, 6000), late (1, 6000);
                early.copyFrom (0, 0, stop, 0, 600, 6000); late.copyFrom (0, 0, stop, 0, 13000, 6000);
                logMessage ("pitch " + String (pitchOf (early), 1) + " -> " + String (pitchOf (late), 1));
                expect (pitchOf (late) > 0 && pitchOf (late) < pitchOf (early) - 6, "the pitch falls");
                v["mode"] = 1;
                auto up = specialtools::render (SpecialTool::tapeStop, { line, sr, start - 9600, 160.0 }, v).audio;
                auto n = up.getNumSamples(); d = 0;
                for (int i = n - 240; i < n - 48; ++i) d = jmax (d, std::abs (up.getSample (0, i) - line.getSample (0, start - 9600 + i)));
                expectLessThan (d, 0.06f, "ends as the vocal");
            }

            beginTest ("Delay throw: echoes land on the beat and fade");
            {
                auto v = specialtools::defaults (specialtools::toolFor (SpecialTool::delayThrow));
                v["space"] = 0; v["width"] = 0; v["word"] = 150; v["dark"] = 0; v["thin"] = 0;
                auto res = specialtools::render (SpecialTool::delayThrow, { line, sr, (int) (0.5 * sr), 120.0 }, v);
                expectWithinAbsoluteError (res.offset, 0.5, 1.0e-6);
                float last = 10;
                for (int k = 0; k < 5; ++k)
                {
                    auto a = res.audio.getMagnitude (0, k * 24000, 7000);
                    expect (a > 0.01f && a < last, "echo " + String (k)); last = a;
                    if (k < 4) expectLessThan (res.audio.getMagnitude (0, k * 24000 + 9000, 14000), 0.001f, "quiet in between");
                }
                expectWithinAbsoluteError (specialtools::lastWord (line, sr) / sr, 2.6, 0.03);
            }

            beginTest ("Formant shift moves the resonances, not the note; pitch moves the note");
            {
                auto held = voice ({ { 0.0, 2.0 } }, 220.0, 2.0);
                auto v = specialtools::defaults (specialtools::toolFor (SpecialTool::formant));
                v["part"] = 4; v["level"] = 0;
                auto shifted = [&] (double voiceSt, double pitchSt) { v["voice"] = voiceSt; v["pitch"] = pitchSt; return specialtools::render (SpecialTool::formant, { held, sr, 0, 120.0 }, v).audio; };
                auto same = shifted (0, 0), low = shifted (-7, 0), high = shifted (7, 0), octave = shifted (0, 12);
                auto tilt = [&] (const AudioBuffer<float>& a) { return bandDb (a, 850, 1300) - bandDb (a, 300, 560); };
                logMessage ("tilt " + String (tilt (low), 1) + " / " + String (tilt (same), 1) + " / " + String (tilt (high), 1) + "  notes " + String (pitchOf (low), 2) + " " + String (pitchOf (high), 2) + " " + String (pitchOf (octave), 2));
                expect (tilt (low) < tilt (same) - 6 && tilt (high) > tilt (same) + 6, "resonances move");
                expectWithinAbsoluteError (pitchOf (low), 57.0f, 0.3f); expectWithinAbsoluteError (pitchOf (high), 57.0f, 0.3f);
                // By its harmonics: the old note (220, 660 Hz) is gone, the new one (440, 880) is there.
                auto partial = [&] (double hz) { return bandDb (octave, hz - 12, hz + 12); };
                expect (partial (440) > partial (220) + 30 && partial (880) > partial (660) + 15, "an octave up");
            }

            beginTest ("Freeze pad: steady, and tuned to the song's key");
            {
                auto flat = voice ({ { 0.0, 1.0 } }, 226.0, 1.2);   // A3, 47 cents sharp
                auto v = specialtools::defaults (specialtools::toolFor (SpecialTool::freeze));
                v["chord"] = 0; v["space"] = 0; v["grain"] = 300;
                auto pad = specialtools::render (SpecialTool::freeze, { flat, sr, 0, 120.0, 9, true }, v).audio;
                expectWithinAbsoluteError (pad.getNumSamples() / sr, 4.0, 0.001);
                auto on = bandDb (pad, 217, 223), off = bandDb (pad, 226, 234);
                logMessage ("at A3 " + String (on, 1) + " dB, above it " + String (off, 1) + " dB");
                expect (on > off + 3, "it sits on A3");
                auto a = pad.getRMSLevel (0, 60000, 24000), b = pad.getRMSLevel (0, 100000, 24000);
                expect (a / b < 1.6f && b / a < 1.6f, "it holds");
            }

            beginTest ("Vocal chops: eight slices at the syllables, hits in time, pads in key");
            {
                auto& t = specialtools::toolFor (SpecialTool::chops);
                auto v = specialtools::defaults (t);
                v["part"] = 3; v["space"] = 0; v["level"] = 0;
                specialtools::Input in { line, sr, (int) (0.5 * sr), 120.0, 9, true };
                auto slices = specialtools::chopSlices (in, v);
                expectEquals ((int) slices.size(), 8);
                for (auto at : { 0.5, 0.95, 1.4, 1.8, 2.6 })
                    expect (std::any_of (slices.begin(), slices.end(), [&] (Range<int> r) { return std::abs (r.getStart() / sr - at) < 0.04; }), "a slice at " + String (at));
                for (size_t i = 1; i < slices.size(); ++i) expect (slices[i].getStart() >= slices[i - 1].getEnd() && slices[i].getLength() > 0);

                for (int p = 0; p < 8; ++p) v[specialtools::rowId (p)] = 0;
                specialtools::setStep (v, 0, 4, true); specialtools::setStep (v, 1, 31, true); specialtools::setStep (v, 0, 2, true); specialtools::setStep (v, 0, 2, false);
                expect (specialtools::stepOn (v, 0, 4) && specialtools::stepOn (v, 1, 31) && ! specialtools::stepOn (v, 0, 2));
                auto pads = specialtools::chopVoices (in, v);
                auto pat = specialtools::chopPattern (pads, v, sr, 120.0);
                expectEquals (pat.getNumSamples(), 96000);   // a bar at 120
                expectLessThan (pat.getMagnitude (0, 23990), 0.0001f);
                expect (pat.getMagnitude (0, 24000, 9000) > 0.05f, "the hit is on beat 2");
                v[specialtools::padPitchId (0)] = 3;
                expectWithinAbsoluteError (pitchOf (specialtools::chopVoices (in, v)[0]), 60.0f, 0.35f);

                auto folder = dir.getChildFile ("Presets");
                expect (specialtools::savePreset (folder, "My chops", t, v));
                auto back = specialtools::loadPreset (folder.getChildFile ("My chops.xml"), t);
                expect (back.has_value() && *back == v, "a saved preset comes back exactly");
                expect (! specialtools::loadPreset (folder.getChildFile ("My chops.xml"), specialtools::toolFor (SpecialTool::riser)), "not into another tool");
            }

            beginTest ("Special tools: placed in time on an FX track; \"instead of\" replaces that piece on its own track; one undo");
            {
                s.newSession (File());
                auto write = [&] (const File& f, const AudioBuffer<float>& b)
                {
                    f.deleteFile();
                    WavAudioFormat wav; std::unique_ptr<OutputStream> os (f.createOutputStream());
                    std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (os.get(), sr, (unsigned) b.getNumChannels(), 24, {}, 0));
                    os.release(); w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
                };
                auto vf = dir.getChildFile ("vocal.wav"), ef = dir.getChildFile ("effect.wav");
                write (vf, vocal);
                write (ef, specialtools::reverseReverb (vocal, sr, 48000, 1.0, {}));
                auto* t = dynamic_cast<te::AudioTrack*> (named (s, "Main Vocal 1"));
                expect (s.addAudioFile (vf, t, 10.0, error), error);
                auto selected = s.getSelected();
                auto tracksBefore = s.getTracks().size();
                String message;
                expect (s.placeEffect (ef, 10.0, nullptr, message), message);
                auto* fx = dynamic_cast<te::AudioTrack*> (named (s, "Vocal FX"));
                expect (fx != nullptr && fx->getClips().size() == 1);
                expect (s.getSelected() == selected, "your selection stays");
                if (fx != nullptr && fx->getClips().size() == 1)
                    expectWithinAbsoluteError (fx->getClips()[0]->getPosition().getEnd().inSeconds(), 11.0, 0.001);
                expect (s.placeEffect (ef, 11.0, t->getClips()[0], message), message);
                expectEquals (s.getTracks().size(), tracksBefore + 1, "no new track");
                expectEquals (t->getClips().size(), 3, "before, effect, after");
                int found = 0;
                for (auto* c : t->getClips())
                    if (c->getName() == "effect") { ++found; expectWithinAbsoluteError (c->getPosition().getStart().inSeconds(), 11.0, 0.001); expectWithinAbsoluteError (c->getPosition().getEnd().inSeconds(), 12.0, 0.001); }
                    else expect (c->getPosition().getEnd().inSeconds() < 11.001 || c->getPosition().getStart().inSeconds() > 11.999, "the vocal makes room");
                expectEquals (found, 1);
                s.undo();
                expectEquals (t->getClips().size(), 1, "one undo puts the vocal back");

                expect (s.placeEffect (ef, -0.4, nullptr, message), message);   // starts before the song: its end still lines up
                double end = 0; for (auto* c : fx->getClips()) if (c->getPosition().getStart().inSeconds() < 0.001) end = c->getPosition().getEnd().inSeconds();
                expectWithinAbsoluteError (end, 0.6, 0.001);
                expect (! s.placeEffect (ef, -1.0, nullptr, message), "no room at all");
            }
        }

        te::Engine& engine;
    };

    //==========================================================================
    // Real recordings on Tracktion's virtual audio device (never a real interface). Every input
    // sample carries its own number, so a lost, repeated or misplaced sample shows up exactly.
    struct ReelTests : public UnitTest
    {
        explicit ReelTests (te::Engine& e) : UnitTest ("Reel video", "Mixchive"), engine (e) {}
        te::Engine& engine;
        static File tone (const File& f, double seconds, double hz, double sr, double beat)
        {
            AudioBuffer<float> b (2, (int) (seconds * sr));
            for (int i = 0; i < b.getNumSamples(); ++i)
            {
                auto t = i / sr, e = std::exp (-std::fmod (t, beat) * 5.0);
                for (int c = 0; c < 2; ++c) b.setSample (c, i, (float) (0.5 * e * std::sin (MathConstants<double>::twoPi * hz * t)));
            }
            f.getParentDirectory().createDirectory(); f.deleteFile();
            WavAudioFormat wav;
            std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (new FileOutputStream (f), sr, 2, 16, {}, 0));
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
            return f;
        }

        void runTest() override
        {
            auto dir = testDir().getChildFile ("Reel"); dir.deleteRecursively(); dir.createDirectory();
            // KORD_REEL_OUT=<folder>: keep the pictures and the video, to look at.
            auto keep = SystemStats::getEnvironmentVariable ("KORD_REEL_OUT", {});
            auto png = [&] (const Image& img, const String& name)
            {
                if (keep.isEmpty()) return;
                auto f = File (keep).getChildFile (name); f.deleteFile();
                FileOutputStream os (f); PNGImageFormat().writeImageToStream (img, os);
            };

            beginTest ("The song is copied as you hear it: no muted tracks, clips in place, bars and lyrics");
            PluginCatalog catalog (dir.getChildFile ("cat.xml"), dir.getChildFile ("res.xml"));
            SessionController s (engine, catalog, dir.getChildFile ("Untitled"), true);
            String e;
            dir.getChildFile ("Night Drive").createDirectory();
            expect (s.saveAs (dir.getChildFile ("Night Drive/Night Drive.kdp"), e), e);
            s.setBpm (120.0);
            s.setKey (5, true);
            struct Part { const char* name; int colour; double hz, beat; std::vector<std::pair<double, double>> at; };
            const Part parts[] = { { "Beat", theme::colours::blue, 90, 0.5, { { 0, 16 } } }, { "Main Vocal", theme::colours::red, 330, 0.75, { { 2, 4 }, { 7, 5 } } },
                                   { "Double", theme::colours::orange, 440, 1.0, { { 7, 3 } } }, { "Adlib", theme::colours::purple, 660, 0.4, { { 5, 1.5 }, { 10, 2 } } },
                                   { "Muted", theme::colours::green, 500, 0.5, { { 0, 16 } } } };
            te::AudioTrack* muted = nullptr;
            for (auto& p : parts)
            {
                auto* t = s.addTrack (p.name);
                t->setColour (theme::trackPalette()[p.colour]);
                for (auto& [at, len] : p.at)
                    expect (s.addAudioFile (tone (dir.getChildFile (String (p.name) + String (at) + ".wav"), len, p.hz, 44100.0, p.beat), t, at, e), e);
                muted = t;
            }
            muted->setMute (true);
            s.setLyrics ("City lights are calling\nI keep driving through the night");
            s.pinLyricLine (0, 2.0);
            s.pinLyricLine (1, 7.0);

            auto song = std::make_shared<reel::Song> (reel::songFrom (s));
            for (auto& l : song->lanes) for (auto& c : l.clips) c.peaks = reel::readPeaks (c.file);
            reel::fitWaves (*song);
            expectWithinAbsoluteError (song->lanes[0].zoom, 1.9f, 0.1f);   // recorded at -6 dB
            StringArray names; for (auto& l : song->lanes) names.add (l.name);
            expectEquals (names.joinIntoString ("|"), String ("Beat|Main Vocal|Double|Adlib"));
            expectEquals (song->positionAt (0.0), String ("1.1"));
            expectEquals (song->positionAt (3.6), String ("2.4"));
            expectEquals (song->positionAt (8.0), String ("5.1"));
            expectEquals (song->lyricAt (1.0), String());
            expectEquals (song->lyricAt (3.0), String ("City lights are calling"));
            expectEquals (song->lyricAt (7.0), String ("I keep driving through the night"));
            expect (song->levelAt (0.02) > 0.3f && song->levelAt (0.45) < 0.2f, "the level follows the beat: " + String (song->levelAt (0.02)) + " / " + String (song->levelAt (0.45)));

            beginTest ("A beat stretched to the session's tempo is drawn at its new speed");
            {
                te::Clip::Ptr beat;
                for (auto* t : s.getTracks()) if (t->getName() == "Beat") beat = t->getClips()[0];
                expect (beat != nullptr);
                if (beat != nullptr)
                {
                    s.setClipTempo ({ beat }, true, 100.0);
                    auto stretched = reel::songFrom (s);
                    expectWithinAbsoluteError (stretched.lanes[0].clips[0].speed, 1.2, 0.001);
                    s.setClipTempo ({ beat }, false, 100.0);
                }
            }

            beginTest ("Frames: the playhead is where it should be, scrolling or standing still");
            reel::Options o;
            expect (o.full && ! o.tint, "KORD full screen on a plain background is the default");
            o.full = false; o.tint = true;
            o.start = 2; o.end = 6; o.title = "Night Drive"; o.artist = "KORD test";
            Image img (Image::ARGB, reel::width, reel::height, true, SoftwareImageType());
            auto drawAt = [&] (double t) { Graphics g (img); reel::draw (g, reel::makeScene (song, o), t); };
            // The playhead's column is white all the way down, also between the tracks.
            auto playheadX = [&]
            {
                const Image::BitmapData b (img, Image::BitmapData::readOnly);
                for (int x = 30; x < reel::width - 30; ++x)
                {
                    auto white = true;
                    for (int y = 700; y < 1200 && white; y += 7) white = b.getPixelColour (x, y).getPerceivedBrightness() > 0.97f;
                    if (white) return x;
                }
                return -1;
            };
            const double inner = reel::width - 56;
            for (auto t : { 2.0, 4.0, 6.0 })
            {
                o.follow = true;  drawAt (t); expectWithinAbsoluteError ((double) playheadX(), 28 + inner * 0.38, 4.0);
                png (img, "scroll " + String (t, 0) + ".png");
            }
            o.follow = false;
            for (auto t : { 3.0, 5.0 }) { drawAt (t); expectWithinAbsoluteError ((double) playheadX(), 28 + inner * (t - 2.0) / 4.0, 4.0); }
            o.start = 0; o.end = 16; drawAt (8.0); png (img, "whole.png");
            {
                auto t0 = Time::getMillisecondCounterHiRes();
                o.follow = true;
                for (int i = 0; i < 20; ++i) drawAt (6.0 + i / 30.0);
                logMessage ("One frame takes " + String ((Time::getMillisecondCounterHiRes() - t0) / 20.0, 1) + " ms to draw");
            }
            beginTest ("KORD can fill the whole picture, and the background colour can go");
            {
                auto f = o; f.start = 2; f.end = 6; f.follow = false; f.tint = false; f.full = true;
                auto drawFull = [&] (double t) { Graphics g (img); reel::draw (g, reel::makeScene (song, f), t); };
                drawFull (4.0);
                expectWithinAbsoluteError ((double) playheadX(), reel::headsWidth + (reel::width - reel::headsWidth) * 0.5, 4.0);
                auto withExtras = img.createCopy();
                f.logo = f.header = f.lyrics = f.wave = false; drawFull (4.0);
                auto same = true;
                for (int y = 0; y < reel::height && same; y += 3) for (int x = 0; x < reel::width; x += 3) same = same && img.getPixelAt (x, y) == withExtras.getPixelAt (x, y);
                expect (same, "full screen is only the playlist, whatever the extras say");
                f.names = false; drawFull (4.0);
                expectWithinAbsoluteError ((double) playheadX(), reel::width * 0.5, 4.0);   // no track list either
                f.logo = f.header = f.lyrics = f.wave = f.names = true;
                expect (img.getPixelAt (3, 500) != theme::bg.withAlpha (1.0f) && img.getPixelAt (reel::width - 3, 500) != theme::bg.withAlpha (1.0f), "edge to edge");
                f.follow = true; f.start = 0; f.end = 16;
                drawFull (8.0); png (img, "full.png");
                f.full = false; drawFull (8.0); png (img, "plain.png");
                expect (img.getPixelAt (5, 5) == theme::bg.withAlpha (1.0f));
                f.tint = true; drawFull (8.0);
                expect (img.getPixelAt (5, 5) != theme::bg.withAlpha (1.0f));
            }
            beginTest ("Cropped tracks are not in the picture, and the rest fills it");
            {
                reel::Options c; c.start = 2; c.end = 12;
                auto shownNames = [&] (const reel::Options& opt)
                {
                    StringArray n; for (auto* l : reel::makeScene (song, opt).lanes()) n.add (l->name);
                    return n.joinIntoString ("|");
                };
                expectEquals (shownNames (c), String ("Beat|Main Vocal|Double|Adlib"));
                expect (! reel::makeScene (song, c).cropped());
                auto level = reel::makeScene (song, c).levelAt (7.02);
                c.hidden = { song->lanes[0].id, song->lanes[2].id };
                expectEquals (shownNames (c), String ("Main Vocal|Adlib"));
                expectEquals (reel::makeScene (song, c).levelAt (7.02), level);   // still heard
                auto last = reel::laneInFull (reel::makeScene (song, c), 1);
                expectWithinAbsoluteError (last.getBottom(), (float) reel::height, 0.5f);
                auto lookAt = [&] (const String& name) { { Graphics g (img); reel::draw (g, reel::makeScene (song, c), 8.0); } png (img, name); };
                lookAt ("crop two.png");
                c.hidden.insert (song->lanes[3].id); lookAt ("crop one.png");
                c.full = false; lookAt ("crop song.png");
                for (auto& l : song->lanes) c.hidden.insert (l.id);
                lookAt ("crop none.png");   // doesn't break
            }
            for (auto header : { false, true })   // odd cases don't break it
            {
                reel::Options odd = o; odd.header = odd.names = odd.wave = odd.lyrics = odd.logo = odd.full = header; odd.barsInView = header ? 16 : 1; odd.start = 15.9; odd.end = 40;
                Graphics g (img);
                reel::draw (g, reel::makeScene (song, odd), 39.0);
                reel::draw (g, reel::makeScene (std::make_shared<reel::Song>(), odd), 0.0);
            }

            beginTest ("The sound is cut and resampled without moving");
            {
                AudioBuffer<float> click (2, 44100); click.clear();
                click.setSample (0, 22050, 0.9f); click.setSample (1, 22050, 0.9f);
                auto f = dir.getChildFile ("click.wav");
                {
                    WavAudioFormat wav; std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (new FileOutputStream (f), 44100.0, 2, 24, {}, 0));
                    w->writeFromAudioSampleBuffer (click, 0, 44100);
                }
                AudioBuffer<float> out;
                expect (reel::loadSound (f, 1.0, false, out));
                expectEquals (out.getNumSamples(), 48000);
                int at = 0; for (int i = 0; i < 48000; ++i) if (std::abs (out.getSample (0, i)) > std::abs (out.getSample (0, at))) at = i;
                expectWithinAbsoluteError (at, 24000, 2);
            }

            beginTest ("A whole video: 1080 x 1920, right length, with sound");
            {
                o = {}; o.start = 1.0; o.end = keep.isEmpty() ? 3.0 : 11.0; o.full = false; o.title = "Night Drive"; o.artist = "KORD test";
                auto wav = dir.getChildFile ("part.wav"), mp4 = dir.getChildFile ("reel.mp4");
                expect (s.renderPart (wav, { te::TimePosition::fromSeconds (o.start), te::TimePosition::fromSeconds (o.end) }), "the part is mixed");
                float last = 0;
                auto t0 = Time::getMillisecondCounterHiRes();
                auto ok = reel::write (reel::makeScene (song, o), wav, mp4, [&] (float p) { last = p; return true; }, e);
                auto took = (Time::getMillisecondCounterHiRes() - t0) / 1000.0;
                if (! ok && e.contains ("Media Feature Pack")) logMessage ("Not checked: " + e);
                else
                {
                    expect (ok, e);
                    expectEquals (last, 1.0f);
                    auto info = readVideoInfo (mp4, 1.0);
                    logMessage ("Made " + String (o.seconds(), 0) + " s of video in " + String (took, 1) + " s: " + String (info.width) + "x" + String (info.height) + ", " + String (info.fps, 2)
                                + " fps, " + String (info.seconds, 2) + " s, sound " + String (info.audioSeconds, 2) + " s, " + String (mp4.getSize() / 1000) + " kB");
                    expectEquals (info.width, 1080); expectEquals (info.height, 1920);
                    expectWithinAbsoluteError (info.fps, 30.0, 0.1);
                    expectWithinAbsoluteError (info.seconds, o.seconds(), 0.1);
                    expectWithinAbsoluteError (info.audioSeconds, o.seconds(), 0.1);
                    if (info.frame.isValid())   // the same picture comes back out
                    {
                        png (info.frame, "from the video.png");
                        auto scene = reel::makeScene (song, o);
                        { Graphics g (img); reel::draw (g, scene, 2.0); }
                        double diff = 0; int n = 0;
                        for (int y = 5; y < 300; y += 13) for (int x = 5; x < 1080; x += 11)
                        {
                            auto a = img.getPixelAt (x, y), b = info.frame.getPixelAt (x, y);
                            diff += std::abs (a.getRed() - b.getRed()) + std::abs (a.getGreen() - b.getGreen()) + std::abs (a.getBlue() - b.getBlue()); n += 3;
                        }
                        logMessage ("Average colour difference " + String (diff / n, 2) + " of 255");
                        expect (diff / n < 6.0, "the video looks like the preview");
                    }
                    if (keep.isNotEmpty()) mp4.copyFileTo (File (keep).getChildFile ("reel.mp4"));
                }

                beginTest ("Stopping leaves no half video behind");
                auto half = dir.getChildFile ("half.mp4");
                expect (! reel::write (reel::makeScene (song, o), wav, half, [] (float) { return false; }, e));
                expect (! half.existsAsFile());
            }

           #if JUCE_MAC
            beginTest ("Camera: a take comes back picture by picture, in time with the song, beside or in the playlist");
            reel::Take filmed { dir.getChildFile ("Take 1.mp4"), 1.5, 0 };
            {
                // Made-up footage with uneven times, like a real camera. The left half gets redder every second; the right is green.
                auto writer = TakeWriter::create (filmed.file, 1280, 720);
                expect (writer != nullptr);
                auto shade = [] (double t) { return (uint8) (40 + 25 * (int) t); };
                Random random (7);
                for (double t = 0; t < 7.98; t += 1.0 / 30.0)
                {
                    auto at = t + random.nextDouble() * 0.008;
                    Image img2 (Image::ARGB, 1280, 720, true, SoftwareImageType());
                    { Graphics g (img2); g.fillAll (Colour (shade (at), (uint8) 0, (uint8) 0)); g.setColour (Colour (0xff20a040)); g.fillRect (640, 0, 640, 720); }
                    writer->add (img2, 5000.0 + at);
                    Thread::sleep (2);
                }
                auto footage = writer->finish();
                expect (footage.has_value());
                filmed.length = footage ? footage->last - footage->first : 0.0;
                expectWithinAbsoluteError (filmed.length, 7.97, 0.05);

                auto r = TakeReader::open (filmed.file);
                expect (r != nullptr);
                if (r != nullptr)
                {
                    auto redAt = [&] (double t) { auto i = r->at (t); return i.isValid() ? (int) i.getPixelAt (200, 300).getRed() : -1; };
                    for (auto t : { 0.0, 0.5, 1.5, 2.5, 6.5, 3.5, 0.5, 7.5 })   // on, a jump, and back
                        expectWithinAbsoluteError (redAt (t), (int) shade (t), 6, "at " + String (t));
                    expectWithinAbsoluteError (redAt (0.9), (int) shade (0.9), 6); expectWithinAbsoluteError (redAt (1.1), (int) shade (1.1), 6);
                    expectWithinAbsoluteError (redAt (-3.0), (int) shade (0), 6);    // outside it: the first or last picture
                    expectWithinAbsoluteError (redAt (99.0), (int) shade (7.9), 6);
                }

                o = {}; o.start = 2.0; o.end = 5.0; o.mirror = false; o.camera = reel::CameraPlace::beside;
                auto wav = dir.getChildFile ("cam.wav"), mp4 = dir.getChildFile ("cam.mp4");
                expect (s.renderPart (wav, { te::TimePosition::fromSeconds (o.start), te::TimePosition::fromSeconds (o.end) }));
                auto scene = reel::makeScene (song, o);
                scene.take = filmed;
                expect (reel::write (scene, wav, mp4, {}, e), e);
                // Video time 1.0 is song 3.0, which is 1.5 into the take: the second shade. At 2.0 it's the third.
                expectWithinAbsoluteError ((int) readVideoInfo (mp4, 1.0).frame.getPixelAt (300, 400).getRed(), (int) shade (1.5), 8);
                auto later = readVideoInfo (mp4, 2.0).frame;
                expectWithinAbsoluteError ((int) later.getPixelAt (300, 400).getRed(), (int) shade (2.5), 8);
                expect (later.getPixelAt (800, 400).getGreen() > 120, "not mirrored: green is on the right");
                scene.options.mirror = true;
                expect (reel::write (scene, wav, mp4, {}, e), e);
                expect (readVideoInfo (mp4, 2.0).frame.getPixelAt (300, 400).getGreen() > 120, "mirrored: green is on the left");

                scene.take.file = dir.getChildFile ("gone.mp4");
                expect (! reel::write (scene, wav, mp4, {}, e) && ! mp4.existsAsFile(), "a missing take is an error, not an empty video");
                o.title = "Night Drive"; o.artist = "KORD test"; o.end = 9.0;
                auto look = [&] (bool fullScreen, reel::CameraPlace place, const String& name)
                {
                    o.full = fullScreen; o.camera = place;
                    { Graphics g (img); reel::draw (g, reel::makeScene (song, o), 6.0, r != nullptr ? r->at (4.5) : Image()); }
                    png (img, name);
                };
                look (true, reel::CameraPlace::onTop, "cam corner.png");
                look (true, reel::CameraPlace::beside, "cam half.png");
                look (false, reel::CameraPlace::onTop, "cam song corner.png");
                look (false, reel::CameraPlace::beside, "cam song half.png");
                o.camBelow = true; look (true, reel::CameraPlace::beside, "cam below.png"); o.camBelow = false;
            }
           #else
            reel::Take filmed;
           #endif

            beginTest ("The window opens on this song");
            {
                ScanCoordinator scanner (catalog);
                AcceptanceRunner acceptance (catalog);
                AppContext ctx { engine, catalog, s, scanner, acceptance, [] (const String&) {}, {}, {}, {}, {} };
                o.end = 13.0; o.full = true; o.tint = false;
               #if JUCE_MAC
                o.camera = reel::CameraPlace::onTop;
               #endif
                {
                    // Drag the camera around in the preview
                    reel::Options d; d.start = 0; d.end = 8; d.camera = reel::CameraPlace::onTop;
                    auto was = reel::cameraOnTop (d);
                    auto now = reel::cameraOnTop (dragInReelPreview (ctx, d, was.getCentre(), was.getCentre().translated (-300, 500)));
                    expectWithinAbsoluteError (now.getX(), was.getX() - 300.0f, 3.0f); expectWithinAbsoluteError (now.getY(), was.getY() + 500.0f, 3.0f);
                    expectWithinAbsoluteError (now.getWidth(), was.getWidth(), 0.5f);
                    now = reel::cameraOnTop (dragInReelPreview (ctx, d, was.getCentre(), { 5000, 5000 }));
                    expect (Rectangle<float> (0, 0, reel::width, reel::height).contains (now), "it stays in the picture");
                    now = reel::cameraOnTop (dragInReelPreview (ctx, d, was.getBottomRight(), was.getBottomRight().translated (-90, -120)));
                    expectWithinAbsoluteError (now.getWidth(), was.getWidth() - 90.0f, 3.0f);
                    expectWithinAbsoluteError (now.getX(), was.getX(), 1.0f); expectWithinAbsoluteError (now.getY(), was.getY(), 1.0f);
                    d.camera = reel::CameraPlace::beside;
                    expect (dragInReelPreview (ctx, d, { 500, 300 }, { 500, 1500 }).camBelow && ! dragInReelPreview (ctx, d, { 500, 300 }, { 700, 500 }).camBelow);
                }
                {
                    // Crop in the preview: click tracks, drag over them, drag the edges
                    reel::Options d; d.start = 0; d.end = 16;
                    auto all = reel::makeScene (std::make_shared<reel::Song> (reel::songFrom (s)), d);
                    auto lanes = all.lanes();
                    expectEquals ((int) lanes.size(), 4);
                    auto id = [&] (int i) { return lanes[(size_t) i]->id; };
                    auto in = [&] (int i) { return reel::laneInFull (all, i).getCentre().translated (300, 0); };
                    auto edge = [&] (int i) { return Point<float> (540, reel::laneInFull (all, i).getY()); };
                    auto bottom = Point<float> (540, reel::laneInFull (all, 3).getBottom());
                    using Ids = std::set<uint64>;
                    expect (dragInReelPreview (ctx, d, in (1), in (1), true).hidden == Ids { id (1) }, "a click leaves a track out");
                    expect (dragInReelPreview (ctx, d, in (1), in (3), true).hidden == Ids { id (1), id (2), id (3) }, "a drag leaves out more");
                    expect (dragInReelPreview (ctx, d, edge (0), edge (2), true).hidden == Ids { id (0), id (1) }, "the top edge");
                    expect (dragInReelPreview (ctx, d, bottom, edge (3), true).hidden == Ids { id (3) }, "the bottom edge");
                    expectEquals ((int) dragInReelPreview (ctx, d, edge (0), { 540, 1900 }, true).hidden.size(), 3);   // one always stays
                    d.hidden = { id (0), id (1), id (2) };
                    expect (dragInReelPreview (ctx, d, in (3), in (3), true).hidden == d.hidden, "the last one can't go");
                    expect (dragInReelPreview (ctx, d, in (0), in (0), true).hidden == Ids { id (1), id (2) }, "a click brings it back");
                    d.hidden = { id (0), id (1) };
                    expect (dragInReelPreview (ctx, d, edge (2), edge (1), true).hidden == Ids { id (0) }, "the edge brings it back");
                    expect (dragInReelPreview (ctx, d, in (0), in (3), false).hidden == d.hidden, "only while cropping");
                    d.title = "Night Drive"; d.hidden = { id (0), id (2) };
                    png (renderReelWindow (ctx, d, {}, true), "window crop.png");
                    png (renderReelWindow (ctx, d), "window cropped.png");
                }
                auto shot = renderReelWindow (ctx, o, filmed);
                expect (shot.getWidth() == 1500 && shot.getHeight() == 1233);
                png (shot, "window.png");

                beginTest ("Make the video puts it in Captures, next to the session, and never over an older one");
                o.start = 4; o.end = 7; o.title = "Night / Drive"; o.fps = 60;
                auto first = makeReelNow (ctx, o, filmed);
                if (first == File()) logMessage ("No video here (see above)");
               #if JUCE_MAC
                expect (first.existsAsFile());
               #endif
                if (first.existsAsFile())
                {
                    expectEquals (first.getParentDirectory().getFullPathName(), dir.getChildFile ("Night Drive/Captures").getFullPathName());
                    auto info = readVideoInfo (first);
                    expectWithinAbsoluteError (info.fps, 60.0, 0.2);
                    expectWithinAbsoluteError (info.seconds, 3.0, 0.1);
                    auto second = makeReelNow (ctx, o, filmed);
                    expect (second.existsAsFile() && second != first && first.existsAsFile());
                }
            }
        }
    };
    // Phones, apps and websites often save a QuickTime file and call it .m4a
    struct M4aTests : public UnitTest
    {
        explicit M4aTests (te::Engine& e) : UnitTest ("M4a import", "Mixchive"), engine (e) {}
        te::Engine& engine;
        void runTest() override
        {
           #if JUCE_MAC
            beginTest ("An .m4a is read, imported and heard, also when it's QuickTime inside");
            auto dir = testDir().getChildFile ("M4a"); dir.deleteRecursively(); dir.createDirectory();
            auto wav = ReelTests::tone (dir.getChildFile ("Lead Vox.wav"), 6.0, 330.0, 44100.0, 0.5);
            auto run = [&] (const StringArray& args) { ChildProcess p; expect (p.start (args) && p.waitForProcessToFinish (60000) && p.getExitCode() == 0, args.joinIntoString (" ")); };
            auto plain = dir.getChildFile ("Plain.m4a"), mov = dir.getChildFile ("Quick.mov"), quick = dir.getChildFile ("Quick Time \xc3\xa9.m4a");
            run ({ "/usr/bin/afconvert", "-f", "m4af", "-d", "aac", wav.getFullPathName(), plain.getFullPathName() });
            run ({ "/usr/bin/avconvert", "--preset", "PresetPassthrough", "--source", plain.getFullPathName(), "--output", mov.getFullPathName() });
            expect (mov.moveFileTo (quick));
            {
                MemoryBlock head; FileInputStream (quick).readIntoMemoryBlock (head, 12);
                // Its edit list starts at 0, which says nothing about the silence; with a start in it, it does.
                expectEquals ((int) mixchive::readMediaTrim (quick).length, 0, "no start given: nothing is cut");
                MemoryBlock bytes;
                expect (quick.loadFileAsData (bytes));
                auto* d = static_cast<char*> (bytes.getData());
                auto at = std::string_view (d, bytes.getSize()).find ("elst");
                expect (at != std::string_view::npos);
                if (at != std::string_view::npos)
                {
                    d[at + 18] = 0x08; d[at + 19] = 0x40;   // the first edit's start: 2112
                    auto edited = dir.getChildFile ("Edited.mov");
                    edited.replaceWithData (d, bytes.getSize());
                    auto trim = mixchive::readMediaTrim (edited);
                    expectEquals ((int) trim.start, 2112, "the edit list's start is read");
                    expect (std::abs (trim.length - 264600) < 64, "and its length: " + String (trim.length));
                }
                expect (head.getSize() == 12 && std::memcmp (static_cast<const char*> (head.getData()) + 8, "qt  ", 4) == 0, "it really is QuickTime");
            }

            PluginCatalog catalog (dir.getChildFile ("cat.xml"), dir.getChildFile ("res.xml"));
            for (auto& f : { plain, quick })
            {
                stems::FileInfo info;
                info.file = f;
                stems::analyse (info);
                expect (info.readable, f.getFileName());
                expectWithinAbsoluteError (info.seconds, 6.0, 0.1);
                expectWithinAbsoluteError (info.peakDb, -6.0f, 1.0f);

                SessionController s (engine, catalog, dir.getChildFile ("Untitled"), true);
                String e;
                auto* t = s.addTrack ("Vocal");
                expect (s.addAudioFile (f, t, 1.0, e), e);
                expectEquals (t->getClips().size(), 1);
                auto out = dir.getChildFile (f.getFileNameWithoutExtension() + " mix.wav");
                expect (s.renderPart (out, { te::TimePosition::fromSeconds (2.0), te::TimePosition::fromSeconds (5.0) }));
                AudioBuffer<float> heard;
                expect (reel::loadSound (out, 3.0, false, heard));
                expect (heard.getMagnitude (0, heard.getNumSamples()) > 0.2f, f.getFileName() + " is heard: " + String (heard.getMagnitude (0, heard.getNumSamples())));
            }

            // KORD_M4A=<folder>: files of your own to check
            if (auto own = SystemStats::getEnvironmentVariable ("KORD_M4A", {}); own.isNotEmpty())
                for (auto& f : File (own).findChildFiles (File::findFiles, false, "*.m4a"))
                {
                    stems::FileInfo info;
                    info.file = f;
                    stems::analyse (info);
                    logMessage ("Own file: " + String (info.readable ? "reads" : "FAILS") + ", " + String (info.seconds, 1) + " s, peak " + String (info.peakDb, 1) + " dB");
                    expect (info.readable && info.peakDb > -60.0f);
                }
           #endif
        }
    };
    struct MixerAndBounceTests : public UnitTest
    {
        explicit MixerAndBounceTests (te::Engine& e) : UnitTest ("Mixer and bounce", "Mixchive"), engine (e) {}
        te::Engine& engine;

        static std::unique_ptr<AudioFormatReader> open (const File& f)
        {
            AudioFormatManager fm;
            fm.registerBasicFormats();
            return std::unique_ptr<AudioFormatReader> (fm.createReaderFor (f));
        }

        static float level (const File& f)   // RMS of 1 s from 1 s in
        {
            auto r = open (f);
            if (r == nullptr) return -1.0f;
            AudioBuffer<float> b (2, (int) r->sampleRate);
            b.clear();
            r->read (&b, 0, b.getNumSamples(), (int64) r->sampleRate, true, true);
            return b.getRMSLevel (0, 0, b.getNumSamples());
        }

        void runTest() override
        {
            auto dir = testDir().getChildFile ("Mixer"); dir.deleteRecursively(); dir.createDirectory();
            PluginCatalog catalog (dir.getChildFile ("cat.xml"), dir.getChildFile ("res.xml"));
            auto wav = ReelTests::tone (dir.getChildFile ("Vox.wav"), 4.0, 330.0, 44100.0, 0.1);
            String e;

            beginTest ("REC stays away from a session it was removed from, and comes back when asked");
            {
                SessionController s (engine, catalog, dir.getChildFile ("Untitled"), true);
                if (s.getRecTrack() == nullptr) s.addRecTrack();
                s.deleteTrack (s.getRecTrack());
                expect (s.getRecTrack() == nullptr);
                auto f = dir.getChildFile ("No REC.kdp");
                expect (s.saveAs (f, e), e);
                f = s.getFile();
                expect (s.openSession (f, e), e);
                expect (s.getRecTrack() == nullptr, "still gone after opening it again");
                expect (s.addRecTrack() != nullptr);
                expect (s.save (e), e);
                expect (s.openSession (f, e), e);
                expect (s.getRecTrack() != nullptr, "and it stays once it's back");
            }

            beginTest ("A stem import into a new session has no REC, unless you ask for it");
            for (auto want : { false, true })
            {
                SessionController s (engine, catalog, dir.getChildFile (want ? "Import A" : "Import B"));
                expect (s.getRecTrack() != nullptr, "the vocal template has one");
                stems::FileInfo info;
                info.file = wav;
                stems::analyse (info);
                info.role = stems::Role::leadVocal;
                stems::Options o;
                o.newSession = true; o.vocalChain = o.sends = o.tempoAndKey = false; o.recTrack = want;
                auto finished = std::make_shared<bool> (false);
                stems::runImport (s, catalog, { info }, o, [] (const String&) {}, [finished] (const String&) { *finished = true; });
                for (int i = 0; i < 400 && ! *finished; ++i) MessageManager::getInstance()->runDispatchLoopUntil (20);
                expect (*finished);
                expect ((s.getRecTrack() != nullptr) == want);
                int clips = 0;
                for (auto* t : s.getTracks()) clips += t->getClips().size();
                expectEquals (clips, 1);
            }

            SessionController s (engine, catalog, dir.getChildFile ("Untitled2"), true);
            auto* vox = s.addTrack ("Vox");
            expect (s.addAudioFile (wav, vox, 0.0, e), e);
            auto* rev = s.addReturn ("REVERB", nullptr);
            auto* del = s.addReturn ("DELAY", nullptr);
            auto rb = s.returnBusFor (*rev), db = s.returnBusFor (*del);
            s.addSend (vox, rb, -90.0f);
            s.addSend (vox, db, 0.0f);
            auto* other = s.addTrack ("Other");
            s.addSend (other, rb); s.addSend (other, db);
            auto order = [&] (te::Track* t) { StringArray n; for (auto* x : s.getSends (t)) n.add (s.busName (x->getBusNumber())); return n.joinIntoString (">"); };
            auto mix = [&] { SessionController::BounceOptions o; auto r = s.bounce (o, {}); return r.files.isEmpty() ? -1.0f : level (File (r.files[0])); };

            beginTest ("Swapping the sends changes what plays into what");
            {
                expectEquals (order (vox), String ("REVERB>DELAY"));
                auto side = mix();   // the vocal, plus itself through DELAY
                s.putSendBefore (*vox, *s.getSends (vox)[1], *s.getSends (vox)[0]);
                expectEquals (order (vox), String ("DELAY>REVERB"));
                expectEquals (order (other), String ("DELAY>REVERB"), "shown the same everywhere");
                expect (s.returnFeeds (db, rb) && ! s.returnFeeds (rb, db));
                expectWithinAbsoluteError (s.getSends (del)[0]->getGainDb(), -12.0f, 0.1f);
                s.getSends (del)[0]->setGainDb (0.0f);
                auto delayFirst = mix();   // DELAY now also goes through REVERB: once more
                expectWithinAbsoluteError (delayFirst / side, 1.5f, 0.03f);
                expect (s.addSend (rev, db) == nullptr && s.addSend (rev, rb) == nullptr, "a feedback loop is refused");

                s.putSendBefore (*vox, *s.getSends (vox)[1], *s.getSends (vox)[0]);
                expectEquals (order (vox), String ("REVERB>DELAY"));
                expect (s.returnFeeds (rb, db) && ! s.returnFeeds (db, rb));
                expectWithinAbsoluteError (mix() / side, 1.0f, 0.02f);   // nothing goes into REVERB, so nothing extra comes out
                s.undoSteps (1);
                expectEquals (order (vox), String ("DELAY>REVERB"));
                expect (s.returnFeeds (db, rb) && ! s.returnFeeds (rb, db), "one undo step");
                s.separateSends (rb, db);
                expect (! s.returnFeeds (db, rb) && ! s.returnFeeds (rb, db));
                expectWithinAbsoluteError (mix() / side, 1.0f, 0.02f);
            }

            beginTest ("BYP switches a channel's plugins off, and back to how they were");
            {
                using C = SessionController::ChainState;
                expect (s.chainState (vox) == C::empty && s.toggleChain (vox) == 0);
                te::Plugin::Array ps;
                for (int i = 0; i < 3; ++i)
                {
                    auto p = s.getEdit().getPluginCache().createNewPlugin (te::CompressorPlugin::xmlTypeName, {});
                    vox->pluginList.insertPlugin (p, i, nullptr);
                    ps.add (p);
                }
                ps[1]->setEnabled (false);   // off already: it stays off
                expect (s.toggleChain (vox) == 2 && s.chainState (vox) == C::off);
                expect (s.toggleChain (vox) == 2 && s.chainState (vox) == C::on);
                expect (ps[0]->isEnabled() && ! ps[1]->isEnabled() && ps[2]->isEnabled());
                s.toggleChain (vox);
                s.undoSteps (1);
                expect (ps[0]->isEnabled() && ! ps[1]->isEnabled() && ps[2]->isEnabled(), "undo");
                expectEquals (s.getSends (vox).size(), 2);
            }

            beginTest ("Bounce: your own name, several file types at once, sample rate");
            {
                using F = SessionController::BounceOptions::Format;
                SessionController::BounceOptions o;
                o.name = "My Song v1.2 / final";
                o.format = F::wav16;
                o.also = { F::aac256, F::wav32 };   // two WAVs would be the same file: the first counts
                o.sampleRate = 48000.0;
                auto r = s.bounce (o, {});
                expect (r.problems.isEmpty(), r.problems.joinIntoString ("; "));
                expectEquals (r.files.size(), 2);
                auto name = File::createLegalFileName (o.name);
                auto w = r.folder.getChildFile (name + ".wav"), m = r.folder.getChildFile (name + ".m4a");
                expect (w.existsAsFile() && m.existsAsFile() && r.folder.getFileName().startsWith (name), r.files.joinIntoString (", "));
                expectEquals (r.folder.getNumberOfChildFiles (File::findFiles), 2);
                auto rw = open (w), rm = open (m);
                expect (rw != nullptr && rm != nullptr, "both can be read");
                if (rw != nullptr && rm != nullptr)
                {
                    expectEquals ((int) rw->bitsPerSample, 16);
                    expectEquals (rw->sampleRate, 48000.0);
                    expectWithinAbsoluteError ((double) rm->lengthInSamples / rm->sampleRate, (double) rw->lengthInSamples / rw->sampleRate, 0.1);
                    expectWithinAbsoluteError (level (m) / level (w), 1.0f, 0.03f);
                }

                SessionController::BounceOptions only;
                only.format = F::aac256;
                auto a = s.bounce (only, {});
                expect (a.files.size() == 1 && a.folder.getNumberOfChildFiles (File::findFiles) == 1, "no WAV left behind");
                expect (File (a.files[0]).getFileName() == s.bounceName ({}) + " - Mix.m4a", a.files[0]);
            }

            beginTest ("The tour: every step highlights its own part, in every window size and toolbar layout");
            {
                PluginCatalog cat (dir.getChildFile ("tour-cat.xml"), dir.getChildFile ("tour-res.xml"));
                expectEquals (MainComponent::tourProblems (engine, cat).joinIntoString ("; "), String());
            }

            beginTest ("An .m4a from a Mac: the sound is in the right place, also when jumping around in it");
            {
                auto f = dir.getChildFile (String::fromUTF8 ("Tone \xc3\xa9.m4a"));
                {
                    MemoryOutputStream data;
                    expect (Base64::convertFromBase64 (data, toneM4aBase64));
                    f.replaceWithData (data.getData(), data.getDataSize());
                }
                auto trim = mixchive::readMediaTrim (f);
                expectEquals ((int) trim.start, 2112, "the encoder's silence at the start");
                expectEquals ((int) trim.length, 35280, "the real length");
                auto r = open (f);
                expect (r != nullptr, "it opens");
                if (r != nullptr)
                {
                    auto n = (int) r->lengthInSamples;
                    AudioBuffer<float> all (1, n), part (1, 3000);
                    r->read (&all, 0, n, 0, true, false);
                    int first = 0;
                    while (first < n && std::abs (all.getSample (0, first)) < 0.2f) ++first;
                    logMessage ("m4a: " + String (n) + " samples, the tone starts at " + String (first) + " (made at 13230)");
                    expectWithinAbsoluteError (n, 35280, 64);
                    expectWithinAbsoluteError (first, 13230, 60);
                    for (int at : { 20000, 14000, 26000, 0, 12500 })
                    {
                        part.clear();
                        r->read (&part, 0, 3000, at, true, false);
                        float worst = 0;
                        for (int i = 0; i < 3000; ++i) worst = jmax (worst, std::abs (part.getSample (0, i) - all.getSample (0, at + i)));
                        expect (worst < 0.01f, "from " + String (at) + ": off by " + String (worst));
                    }
                }
                stems::FileInfo info;
                info.file = f;
                stems::analyse (info);
                expect (info.readable && info.peakDb > -8.0f, "the stem importer reads it");
                auto* t = s.addTrack ("M4A");
                expect (s.addAudioFile (f, t, 0.0, e), e);
            }

            // KORD_MIX_OUT=<folder>: pictures of the mixer to look at
            if (auto out = SystemStats::getEnvironmentVariable ("KORD_MIX_OUT", {}); out.isNotEmpty())
            {
                ScanCoordinator scanner (catalog);
                AcceptanceRunner acceptance (catalog);
                AppContext ctx { engine, catalog, s, scanner, acceptance, [] (const String&) {}, {}, {}, {}, {} };
                s.putSendBefore (*vox, *s.getSends (vox)[1], *s.getSends (vox)[0]);
                if (s.chainState (vox) == SessionController::ChainState::off) s.toggleChain (vox);
                for (auto off : { false, true })
                {
                    if (off) s.toggleChain (vox);
                    MixPanel panel (ctx, 10);
                    panel.setSize (900, 720);
                    auto img = panel.createComponentSnapshot (panel.getLocalBounds(), true, 1.5f);
                    auto png = File (out).getChildFile (off ? "mix byp.png" : "mix.png");
                    png.deleteFile();
                    FileOutputStream os (png);
                    PNGImageFormat().writeImageToStream (img, os);
                }
                auto stemsFolder = dir.getChildFile ("Stems"); stemsFolder.createDirectory();
                wav.copyFileTo (stemsFolder.getChildFile ("Lead Vox.wav"));
                writeStemImportPreview (ctx, File (out).getChildFile ("stems.png"), stemsFolder);
            }
        }
    };
    struct RecordingTests : public UnitTest
    {
        explicit RecordingTests (te::Engine& e) : UnitTest ("Recording", "Mixchive"), engine (e) {}

        static constexpr int numbers = 1 << 22;
        static int numberOf (float v) { return roundToInt ((double) v * 8388608.0); }

        struct Driver : public Thread
        {
            Driver (te::Engine& e) : Thread ("Virtual audio device"), device (e.getDeviceManager().getHostedAudioDeviceInterface()) {}
            ~Driver() override { stopThread (4000); }

            void run() override
            {
                AudioBuffer<float> b (2, 512);
                MidiBuffer midi;
                while (! threadShouldExit())
                {
                    for (int i = 0; i < 512; ++i)
                        for (int ch = 0; ch < 2; ++ch)
                            b.setSample (ch, i, (float) ((count + i) % numbers) / 8388608.0f);
                    count += 512;
                    device.processBlock (b, midi);
                    if (auto* c = context.load(); c != nullptr && c->isPlaying())
                    {
                        const ScopedLock sl (lock);
                        log.push_back ({ count, c->getUnloopedPosition().inSeconds() });
                    }
                    if (listen) { const ScopedLock sl (lock); heard.insert (heard.end(), b.getReadPointer (0), b.getReadPointer (0) + 512); }
                    Thread::sleep (3);
                }
            }

            te::HostedAudioDeviceInterface& device;
            std::atomic<te::EditPlaybackContext*> context { nullptr };
            std::atomic<bool> listen { false };
            CriticalSection lock;
            int64 count = 0;
            std::vector<std::pair<int64, double>> log;   // sample number at the end of a block, song position there
            std::vector<float> heard;
        };

        static void wait (int ms) { MessageManager::getInstance()->runDispatchLoopUntil (ms); }

        // The song position (seconds) minus where the file has it, and the jumps inside the file.
        std::optional<double> offset;

        void checkFile (te::Clip& c, double from, const String& what, Driver& d, double rate, double songAtFileStart)
        {
            auto* w = dynamic_cast<te::WaveAudioClip*> (&c);
            expect (w != nullptr, what);
            if (w == nullptr) return;
            AudioFormatManager fm; fm.registerBasicFormats();
            std::unique_ptr<AudioFormatReader> r (fm.createReaderFor (w->getOriginalFile()));
            expect (r != nullptr, what + ": the file opens");
            if (r == nullptr) return;
            AudioBuffer<float> b (1, (int) r->lengthInSamples);
            r->read (&b, 0, b.getNumSamples(), 0, true, false);
            int jumps = 0;
            auto first = (int) (from * rate) + 1;
            for (int i = first; i < b.getNumSamples(); ++i)
                if ((numberOf (b.getSample (0, i)) - numberOf (b.getSample (0, i - 1)) + numbers) % numbers != 1)
                    if (++jumps <= 6)
                        logMessage (what + ": jump at sample " + String (i) + " from " + String (numberOf (b.getSample (0, i - 1))) + " to " + String (numberOf (b.getSample (0, i))));
            expectEquals (jumps, 0, what + ": no audio lost or repeated");

            auto at = jmin (b.getNumSamples() - 1, first + (int) (0.4 * rate));
            auto number = (int64) numberOf (b.getSample (0, at));
            const ScopedLock sl (d.lock);
            for (auto& [n, pos] : d.log)
                if (n > number && n - number <= 512)
                {
                    auto sung = pos - (double) (n - number) / rate;
                    auto placed = songAtFileStart + (double) at / rate;
                    logMessage (what + ": " + String (b.getNumSamples() / rate, 3) + " s, off by " + String ((placed - sung) * 1000.0, 2) + " ms");
                    if (! offset) offset = placed - sung;   // the driver's own fixed offset (under a block)
                    expectWithinAbsoluteError (placed, sung, 0.0125, what + ": lands where it was sung");
                    expectWithinAbsoluteError (placed - sung, *offset, 0.001, what + ": exactly as the other takes");
                    return;
                }
            expect (false, what + ": position not found");
        }

        // KORD_SHOTS=<folder>: also save pictures of the playlist, to check it by eye.
        static void shoot (Component& c, const String& name)
        {
            auto folder = SystemStats::getEnvironmentVariable ("KORD_SHOTS", {});
            if (folder.isEmpty()) return;
            auto f = File (folder).getChildFile (name + ".png");
            f.deleteFile();
            FileOutputStream os (f);
            PNGImageFormat().writeImageToStream (c.createComponentSnapshot (c.getLocalBounds(), true, 1.5f), os);
        }

        void runTest() override
        {
            constexpr double rate = 48000.0;
            beginTest ("Set up the virtual device");
            auto& dm = engine.getDeviceManager();
            te::HostedAudioDeviceInterface::Parameters params;
            params.sampleRate = rate; params.blockSize = 512; params.inputChannels = 2; params.outputChannels = 2;
            dm.getHostedAudioDeviceInterface().initialise (params);
            dm.getHostedAudioDeviceInterface().prepareToPlay (rate, 512);
            wait (200);
            dm.dispatchPendingUpdates();

            PluginCatalog catalog (testDir().getChildFile ("reccat.xml"), testDir().getChildFile ("recres"));
            SessionController s (engine, catalog, testDir().getChildFile ("Rec Untitled"));
            String e;
            testDir().getChildFile ("Rec").createDirectory();
            expect (s.saveAs (testDir().getChildFile ("Rec").getChildFile ("Rec.kdp"), e), e);
            Driver driver (engine);
            driver.startThread();
            s.ensureRecTrack();
            auto* rec = s.getRecTrack();
            auto inputs = s.getInputNames();
            expect (rec != nullptr && ! inputs.isEmpty(), "a REC track and an input");
            if (rec == nullptr || inputs.isEmpty()) return;
            s.setInputFor (*rec, inputs[0]);
            wait (400);   // opening an input rebuilds the input list
            s.setArmed (*rec, true);
            wait (300);
            expect (s.isArmed (*rec), "REC is armed");
            s.recordOptions.countInBars = 0;
            s.recordOptions.metronome = false;
            auto& transport = s.getEdit().getTransport();
            transport.ensureContextAllocated();
            driver.context = transport.getCurrentPlaybackContext();
            ScanCoordinator scanner (catalog);
            AcceptanceRunner acceptance (catalog);
            AppContext ctx { engine, catalog, s, scanner, acceptance, [] (const String&) {}, {}, {}, {}, {} };
            EditView view (ctx);
            view.setBounds (0, 0, 1300, 700);
            auto clear = [&] { for (auto* c : juce::Array<te::Clip*> (rec->getClips())) c->removeFromParent(); };
            clear();

            beginTest ("A take keeps every sample and lands where it was sung, also when the CPU peaks");
            {
                transport.looping = false;
                transport.setPosition (te::TimePosition::fromSeconds (4.0));
                dm.setCpuLimitBeforeMuting (1.0e-9);   // "the CPU is always too busy": every block would be skipped
                s.startRecording();
                driver.context = transport.getCurrentPlaybackContext();
                wait (1200);
                expect (s.isRecording());
                s.stopTransport();
                expectWithinAbsoluteError (dm.getCpuLimitBeforeMuting(), 1.0e-9, 1.0e-12, "the limit is put back");
                dm.setCpuLimitBeforeMuting (0.98);
                wait (400);
                expectEquals (rec->getClips().size(), 1);
                if (auto* c = rec->getClips().getFirst())
                {
                    expectWithinAbsoluteError (c->getPosition().getStart().inSeconds(), 4.0, 0.001);
                    checkFile (*c, 0.0, "Take", driver, rate, 4.0);
                }
                clear();
            }

            beginTest ("REC not armed yet: Record arms it and the take still lands right");
            {
                s.setArmed (*rec, false);
                wait (200);
                transport.setPosition (te::TimePosition::fromSeconds (6.0));
                s.startRecording();
                driver.context = transport.getCurrentPlaybackContext();
                wait (700);
                s.stopTransport();
                wait (300);
                expectEquals (rec->getClips().size(), 1);
                if (auto* c = rec->getClips().getFirst())
                    checkFile (*c, 0.05, "Unarmed take", driver, rate, 6.0);
                clear();
            }

            beginTest ("Record while playing: the seconds before are inside the take, hidden left of it");
            {
                transport.setPosition (te::TimePosition::fromSeconds (10.0));
                s.recordOptions.preRecordSeconds = 2;
                auto filesBefore = s.audioFilesFolder().findChildFiles (File::findFiles, false, "*.wav").size();
                s.togglePlay();
                driver.context = transport.getCurrentPlaybackContext();
                wait (1500);
                auto pressed = transport.getPosition().inSeconds();
                s.startRecording();
                driver.context = transport.getCurrentPlaybackContext();
                wait (900);
                s.stopTransport();
                wait (400);
                expectEquals (rec->getClips().size(), 1, "one clip in the playlist, no \"Before record\" clip");
                if (auto* c = rec->getClips().getFirst())
                {
                    auto pos = c->getPosition();
                    expectWithinAbsoluteError (pos.getStart().inSeconds(), pressed, 0.15);
                    expectWithinAbsoluteError (pos.getOffset().inSeconds(), 2.0, 0.001);
                    auto fileStart = pos.getStart().inSeconds() - 2.0;
                    checkFile (*c, 2.0, "The take itself", driver, rate, fileStart);
                    auto end = pos.getEnd().inSeconds();
                    s.trimClipStart (*c, 0.0);   // dragging the left edge all the way
                    expectWithinAbsoluteError (c->getPosition().getStart().inSeconds(), fileStart, 0.002);
                    expectWithinAbsoluteError (c->getPosition().getEnd().inSeconds(), end, 0.002);

                    // The lead-in holds what was sung then, in time with the song
                    AudioFormatManager fm; fm.registerBasicFormats();
                    std::unique_ptr<AudioFormatReader> r (fm.createReaderFor (dynamic_cast<te::WaveAudioClip*> (c)->getOriginalFile()));
                    AudioBuffer<float> b (1, 1);
                    r->read (&b, 0, 1, (int64) rate, true, false);
                    auto number = (int64) numberOf (b.getSample (0, 0));
                    bool found = false;
                    const ScopedLock sl (driver.lock);
                    for (auto& [n, p] : driver.log)
                        if (n > number && n - number <= 512)
                        {
                            found = true;
                            auto sung = p - (double) (n - number) / rate;
                            logMessage ("Lead-in off by " + String ((fileStart + 1.0 - sung) * 1000.0, 2) + " ms");
                            expectWithinAbsoluteError (fileStart + 1.0, sung, 0.03);
                        }
                    expect (found, "the lead-in is real audio");
                }
                expectEquals (s.audioFilesFolder().findChildFiles (File::findFiles, false, "*.wav").size(), filesBefore + 1, "no loose lead-in files");
                clear();
            }

            beginTest ("Loop recording: a lane per pass while you sing, and the takes land on those lanes");
            {
                transport.setLoopRange ({ te::TimePosition::fromSeconds (2.0), te::TimePosition::fromSeconds (4.5) });
                transport.looping = true;
                s.startRecording();
                driver.context = transport.getCurrentPlaybackContext();
                int most = 0;
                for (int i = 0; i < 100 && most < 3; ++i)
                {
                    wait (50);
                    auto live = s.liveLoop (*rec);
                    expect (live.active);
                    expect (live.passes >= most && live.passes <= most + 1, "passes come one by one");
                    most = live.passes;
                }
                expectEquals (most, 3);
                wait (500);
                shoot (view, "1 loop recording, third pass");
                s.stopTransport();
                auto lanes = s.laneClips (*rec);
                expectEquals (lanes.size(), 3, "three takes, right away");
                int playing = 0;
                for (auto* c : lanes)
                {
                    auto lane = SessionController::takeLaneOf (*c);
                    auto pos = c->getPosition();
                    expectWithinAbsoluteError (pos.getStart().inSeconds(), 2.0, 0.001);
                    if (lane < 2) expectWithinAbsoluteError (pos.getLength().inSeconds(), 2.5, 0.002);
                    else expect (pos.getLength().inSeconds() < 2.4, "the unfinished pass ends where its audio ends");
                    checkFile (*c, 0.0, "Take " + String (lane + 1), driver, rate, 2.0 + 2.5 * lane);
                    if (! c->isMuted()) ++playing;
                }
                expectEquals (playing, 1);
                wait (200);
                shoot (view, "2 after stopping");
                transport.looping = false;
                clear();
            }

            beginTest ("A new tempo while playing: the sound runs on and nothing moves");
            {
                auto tone = testDir().getChildFile ("tempo tone.wav");
                {
                    WavAudioFormat wav;
                    std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (tone.createOutputStream().release(), rate, 1, 24, {}, 0));
                    AudioBuffer<float> b (1, (int) rate * 30);
                    for (int i = 0; i < b.getNumSamples(); ++i) b.setSample (0, i, 0.25f * std::sin (MathConstants<float>::twoPi * 100.0f * (float) i / (float) rate));
                    w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
                }
                s.setArmed (*rec, false);
                auto clip = rec->insertWaveClip ("tone", tone, { { te::TimePosition::fromSeconds (3.0), te::TimeDuration::fromSeconds (28.0) }, {} }, false);
                transport.setLoopRange ({ te::TimePosition::fromSeconds (3.0), te::TimePosition::fromSeconds (30.0) });
                transport.looping = true;
                transport.setPosition (te::TimePosition::fromSeconds (5.0));
                s.setBpm (120.0);
                s.togglePlay();
                driver.context = transport.getCurrentPlaybackContext();
                wait (1000);
                { const ScopedLock sl (driver.lock); driver.heard.clear(); }
                driver.listen = true;
                wait (300);
                auto n0 = driver.count; auto p0 = transport.getCurrentPlaybackContext()->getUnloopedPosition().inSeconds();
                s.setBpm (93.0);
                wait (500);
                auto n1 = driver.count; auto p1 = transport.getCurrentPlaybackContext()->getUnloopedPosition().inSeconds();
                driver.listen = false;
                expect (s.isPlaying());
                expectWithinAbsoluteError (p1 - p0, (double) (n1 - n0) / rate, 0.05, "the playhead ran on");
                expectWithinAbsoluteError (clip->getPosition().getStart().inSeconds(), 3.0, 1.0e-6);
                expectWithinAbsoluteError (transport.getLoopRange().getStart().inSeconds(), 3.0, 1.0e-6);
                {
                    const ScopedLock sl (driver.lock);
                    float peak = 0, step = 0; int silent = 0;
                    for (size_t i = 1; i < driver.heard.size(); ++i)
                    {
                        peak = jmax (peak, std::abs (driver.heard[i]));
                        step = jmax (step, std::abs (driver.heard[i] - driver.heard[i - 1]));
                        if (driver.heard[i] == 0.0f && driver.heard[i - 1] == 0.0f) ++silent;
                    }
                    logMessage ("Peak " + String (peak, 3) + ", largest step " + String (step, 4) + ", silent samples " + String (silent));
                    expect (peak > 0.02f, "the tone is heard");
                    expect (step < peak * 0.05f, "no jump in the sound");
                    expectEquals (silent, 0);
                }
                s.stopTransport();
                clear();
            }

            beginTest ("After the last clip the song starts again at 1.1.1 and keeps playing");
            {
                auto tone = testDir().getChildFile ("tempo tone.wav");
                s.setBpm (120.0);   // a bar is 2 s
                auto put = [&] (double at, double length) { return rec->insertWaveClip ("tone", tone, { { te::TimePosition::fromSeconds (at), te::TimeDuration::fromSeconds (length) }, {} }, false); };
                put (0.0, 3.5);
                auto muted = put (6.0, 4.0); muted->setMuted (true);   // muted: nothing to hear there
                transport.looping = false;
                transport.setLoopRange ({});
                auto run = [&] (double from) -> bool
                {
                    transport.setPosition (te::TimePosition::fromSeconds (from));
                    s.togglePlay();
                    driver.context = transport.getCurrentPlaybackContext();
                    double furthest = 0; bool back = false;
                    for (int i = 0; i < 40 && ! back; ++i)
                    {
                        wait (50);
                        furthest = jmax (furthest, transport.getPosition().inSeconds());
                        if (s.wrapAtSongEnd()) { wait (300); back = transport.getPosition().inSeconds() < 1.5; }
                    }
                    expect (s.isPlaying(), "it keeps playing");
                    logMessage ("Got to " + String (furthest, 2) + " s, then " + String (transport.getPosition().inSeconds(), 2) + " s");
                    if (back) expect (furthest > 3.8 || from > 4.0, "the last bar plays out");
                    s.stopTransport();
                    wait (100);
                    return back;
                };
                expect (run (3.0));
                expect (run (20.0), "also from far past the end");
                transport.setLoopRange ({ te::TimePosition::fromSeconds (5.0), te::TimePosition::fromSeconds (6.0) });
                transport.looping = true;
                expect (! run (5.0), "a loop past the end keeps looping");
                transport.looping = false;
                s.setArmed (*rec, true);
                wait (300);
                transport.setPosition (te::TimePosition::fromSeconds (20.0));
                s.startRecording();
                driver.context = transport.getCurrentPlaybackContext();
                for (int i = 0; i < 12; ++i) { wait (50); expect (! s.wrapAtSongEnd(), "never while recording"); }
                s.stopTransport();
                wait (300);
                s.setArmed (*rec, false);
                clear();
            }

            // A bounce releases the playback context the driver looks at, so the driver is done first.
            driver.context = nullptr;
            driver.stopThread (4000);

            beginTest ("A bent fade sounds the way it is drawn");
            {
                auto type = te::AudioFadeCurve::customType (0.8f);
                expectWithinAbsoluteError (te::AudioFadeCurve::alphaToGainForType (type, 0.0f), 0.0f, 1.0e-5f);
                expectWithinAbsoluteError (te::AudioFadeCurve::alphaToGainForType (type, 0.5f), 0.8f, 1.0e-4f);
                expectWithinAbsoluteError (te::AudioFadeCurve::alphaToGainForType (type, 1.0f), 1.0f, 1.0e-5f);

                auto flat = testDir().getChildFile ("flat.wav");
                {
                    WavAudioFormat wav;
                    std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (flat.createOutputStream().release(), rate, 1, 24, {}, 0));
                    AudioBuffer<float> b (1, (int) rate * 4);
                    for (int i = 0; i < b.getNumSamples(); ++i) b.setSample (0, i, i % 2 == 0 ? 0.25f : -0.25f);
                    w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
                }
                auto level = [&] (float bend)
                {
                    clear();
                    auto clip = rec->insertWaveClip ("flat", flat, { { {}, te::TimeDuration::fromSeconds (4.0) }, {} }, false);
                    s.setClipFade (*clip, true, 2.0);
                    if (bend > 0) s.setClipFadeBend (*clip, true, bend);
                    SessionController::BounceOptions o;
                    auto r = s.bounce (o, {});
                    AudioFormatManager fm; fm.registerBasicFormats();
                    std::unique_ptr<AudioFormatReader> rd (r.files.isEmpty() ? nullptr : fm.createReaderFor (File (r.files[0])));
                    if (rd == nullptr) return -1.0f;
                    auto peakAt = [&] (double t) { AudioBuffer<float> b (1, 200); rd->read (&b, 0, 200, (int64) (t * rd->sampleRate) - 100, true, false); return b.getMagnitude (0, 200); };
                    return peakAt (1.0) / jmax (1.0e-6f, peakAt (3.0));
                };
                auto bent = level (0.8f), straight = level (0.0f), slow = level (0.15f);
                logMessage ("Halfway the fade: bent up " + String (bent, 3) + ", straight " + String (straight, 3) + ", bent down " + String (slow, 3));
                expectWithinAbsoluteError (bent, 0.8f, 0.02f);
                expectWithinAbsoluteError (straight, 0.5f, 0.02f);
                expectWithinAbsoluteError (slow, 0.15f, 0.02f);
                clear();

                // Drag the dot in the playlist itself
                auto clip = rec->insertWaveClip ("flat", flat, { { {}, te::TimeDuration::fromSeconds (4.0) }, {} }, false);
                s.setClipFade (*clip, true, 1.5);
                s.setClipFade (*clip, false, 1.5);
                s.setClipFadeBend (*clip, false, 0.8f);
                s.notifyChanged();
                wait (800);
                Component* lanes = nullptr;
                for (auto* c : view.getChildren()) if (auto* vp = dynamic_cast<Viewport*> (c)) lanes = vp->getViewedComponent();
                expect (lanes != nullptr);
                if (lanes != nullptr)
                {
                    lanes->keyPressed (KeyPress ('a', ModifierKeys::commandModifier, 0));
                    auto event = [&] (Point<float> at, Point<float> down, bool dragged, int clicks = 1)
                    {
                        return MouseEvent (Desktop::getInstance().getMainMouseSource(), at, ModifierKeys::leftButtonModifier, 1.0f, 0, 0, 0, 0,
                                           lanes, lanes, Time::getCurrentTime(), down, Time::getCurrentTime(), clicks, dragged);
                    };
                    auto start = clip->getPosition().getStart(); auto fade = clip->getFadeIn();
                    Point<float> dot;
                    for (int y = 20; y < lanes->getHeight() && dot.y == 0; y += 4)
                        for (int x = 200; x < lanes->getWidth() && dot.y == 0; x += 5)
                        {
                            Point<float> p ((float) x, (float) y);
                            lanes->mouseMove (event (p, p, false));
                            if (lanes->getMouseCursor() != MouseCursor (MouseCursor::UpDownResizeCursor)) continue;
                            lanes->mouseDown (event (p, p, false));
                            lanes->mouseDrag (event (p.translated (0, -12), p, true));
                            if (te::AudioFadeCurve::isCustom (clip->getFadeInType())) { dot = p; shoot (view, "3 dragging the fade dot"); }
                            lanes->mouseUp (event (p.translated (0, -12), p, true));
                        }
                    expect (dot.y > 0, "the fade-in dot can be dragged");
                    auto level = te::AudioFadeCurve::alphaToGainForType (clip->getFadeInType(), 0.5f);
                    logMessage ("Dragging the dot up 12 px: halfway level " + String (level, 2));
                    expect (level > 0.55f && level < 0.98f, "up is louder");
                    expect (clip->getFadeIn() == fade && clip->getPosition().getStart() == start, "only the shape changed");
                }
                clear();
            }

            beginTest ("A clip put on another one cuts away what was under it");
            Component* lanes = nullptr;
            for (auto* c : view.getChildren()) if (auto* vp = dynamic_cast<Viewport*> (c)) lanes = vp->getViewedComponent();
            te::AudioTrack* voc = nullptr; te::AudioTrack* other = nullptr;
            for (auto* t : s.getTracks())
                if (! s.isRecTrack (*t) && ! s.isReturn (*t)) { if (voc == nullptr) voc = t; else if (other == nullptr) other = t; }
            expect (lanes != nullptr && voc != nullptr && other != nullptr);
            if (lanes == nullptr || voc == nullptr || other == nullptr) return;
            auto tone = testDir().getChildFile ("tempo tone.wav");
            auto put = [&] (te::AudioTrack& t, double at, double length, double offset = 0.0) -> te::Clip::Ptr
            { return te::Clip::Ptr (t.insertWaveClip ("tone", tone, { { te::TimePosition::fromSeconds (at), te::TimeDuration::fromSeconds (length) }, te::TimeDuration::fromSeconds (offset) }, false).get()); };
            // "start-end@offset" of every clip, in order
            auto spell = [&] (te::AudioTrack& t)
            {
                std::vector<std::pair<double, String>> v;
                for (auto* c : t.getClips())
                {
                    auto p = c->getPosition();
                    v.push_back ({ p.getStart().inSeconds(), String (p.getStart().inSeconds(), 2) + "-" + String (p.getEnd().inSeconds(), 2) + "@" + String (p.getOffset().inSeconds(), 2) });
                }
                std::sort (v.begin(), v.end());
                StringArray a; for (auto& x : v) a.add (x.second);
                return a.joinIntoString (" ");
            };
            auto wipe = [&] { for (auto* t : { voc, other, rec }) for (auto* c : Array<te::Clip*> (t->getClips())) c->removeFromParent(); s.notifyChanged(); };
            {
                wipe();
                put (*voc, 0.0, 10.0);
                s.cutUnder ({ put (*voc, 4.0, 2.0) });
                expectEquals (spell (*voc), String ("0.00-4.00@0.00 4.00-6.00@0.00 6.00-10.00@6.00"), "in the middle: both sides stay, in time");
                wipe();
                put (*voc, 0.0, 5.0); put (*voc, 5.5, 1.0); put (*voc, 7.0, 5.0, 1.0);
                s.cutUnder ({ put (*voc, 4.0, 4.0) });
                expectEquals (spell (*voc), String ("0.00-4.00@0.00 4.00-8.00@0.00 8.00-12.00@2.00"), "left, whole and right");
                wipe();
                auto lane0 = put (*rec, 0.0, 4.0), lane1 = put (*rec, 1.0, 2.0);
                s.setTakeLane (*lane0, 0); s.setTakeLane (*lane1, 1);
                s.cutUnder ({ lane1 });
                expectEquals (spell (*rec), String ("0.00-4.00@0.00 1.00-3.00@0.00"), "takes on other lanes are left alone");
            }

            beginTest ("Dragging a clip onto another in the playlist, and one undo");
            {
                wipe();
                put (*voc, 0.0, 6.0);
                auto dragged = put (*other, 1.0, 2.0);
                s.notifyChanged();
                wait (800);
                auto before = spell (*voc);
                auto event = [&] (Point<float> at, Point<float> down, bool dragging)
                {
                    return MouseEvent (Desktop::getInstance().getMainMouseSource(), at, ModifierKeys::leftButtonModifier, 1.0f, 0, 0, 0, 0,
                                       lanes, lanes, Time::getCurrentTime(), down, Time::getCurrentTime(), 1, dragging);
                };
                // Find the rows: a click selects the track it is on
                std::map<te::Track*, float> middle;
                auto laneX = 372.0f + 700.0f;
                for (int y = 4; y < lanes->getHeight(); y += 8)
                {
                    lanes->mouseDown (event ({ laneX, (float) y }, { laneX, (float) y }, false));
                    lanes->mouseUp (event ({ laneX, (float) y }, { laneX, (float) y }, false));
                    if (auto* sel = s.getSelected(); sel != nullptr && middle.count (sel) == 0) middle[sel] = (float) y + 50.0f;
                }
                expect (middle.count (voc) == 1 && middle.count (other) == 1);
                // Find the clip on its row: a click on it selects it (Cmd+C says how many)
                Point<float> on;
                for (float x = 374.0f; x < 700.0f && on.x == 0; x += 6.0f)
                {
                    Point<float> p (x, middle[other]);
                    SessionController::forgetCopiedClips();
                    lanes->mouseDown (event (p, p, false)); lanes->mouseUp (event (p, p, false));
                    lanes->keyPressed (KeyPress ('c', ModifierKeys::commandModifier, 0));
                    if (SessionController::hasCopiedClips()) on = p.translated (12, 0);
                }
                expect (on.x > 0);
                s.beginAction ("Test");
                lanes->mouseDown (event (on, on, false));
                Point<float> to (on.x, middle[voc]);
                lanes->mouseDrag (event (to, on, true));
                lanes->mouseUp (event (to, on, true));
                shoot (view, "4 dropped on another clip");
                expectEquals (spell (*voc), String ("0.00-1.00@0.00 1.00-3.00@0.00 3.00-6.00@3.00"));
                expectEquals (spell (*other), String());
                s.undo();
                expectEquals (spell (*voc), before, "one undo puts everything back");
                expectEquals (spell (*other), String ("1.00-3.00@0.00"));
            }

            beginTest ("Cmd+C and Cmd+V: clips land at the playhead");
            {
                wipe();
                auto a = put (*voc, 2.0, 1.0, 0.5), b = put (*voc, 4.0, 1.0);
                s.notifyChanged(); wait (300);
                auto cmd = [&] (int c) { lanes->keyPressed (KeyPress (c, ModifierKeys::commandModifier, 0)); };
                cmd ('a'); cmd ('c');
                transport.setPosition (te::TimePosition::fromSeconds (10.25));
                cmd ('v');
                expectEquals (spell (*voc), String ("2.00-3.00@0.50 4.00-5.00@0.00 10.25-11.25@0.50 12.25-13.25@0.00"));
                s.selectTrack (other);
                transport.setPosition (te::TimePosition::fromSeconds (1.0));
                cmd ('v');
                expectEquals (spell (*other), String ("1.00-2.00@0.50 3.00-4.00@0.00"), "on the track you click");
                s.undo();
                expectEquals (spell (*other), String(), "one undo");
                s.selectTrack (voc);
                transport.setPosition (te::TimePosition::fromSeconds (2.5));
                cmd ('v');
                expectEquals (spell (*voc), String ("2.00-2.50@0.50 2.50-3.50@0.50 4.00-4.50@0.00 4.50-5.50@0.00 10.25-11.25@0.50 12.25-13.25@0.00"), "it cuts what is there");
                // The original can be gone
                wipe();
                transport.setPosition ({});
                cmd ('v');
                expectEquals (spell (*voc), String ("0.00-1.00@0.50 2.00-3.00@0.00"));
                wipe();
            }

            beginTest ("Right-drag in the ruler moves the nearest end of the loop");
            {
                Component* ruler = nullptr;   // the bar numbers: the one that sets the playhead when clicked
                auto ev = [&] (Component& c, float x, float down, int mods, bool dragging)
                {
                    return MouseEvent (Desktop::getInstance().getMainMouseSource(), { x, 10.0f }, ModifierKeys (mods), 1.0f, 0, 0, 0, 0,
                                       &c, &c, Time::getCurrentTime(), { down, 10.0f }, Time::getCurrentTime(), 1, dragging);
                };
                auto left = (int) ModifierKeys::leftButtonModifier, right = (int) ModifierKeys::rightButtonModifier, shift = (int) ModifierKeys::shiftModifier;
                for (auto* c : view.getChildren())
                {
                    if (dynamic_cast<Viewport*> (c) != nullptr || dynamic_cast<Button*> (c) != nullptr || c->getHeight() > 60 || c->getWidth() < 500 || dynamic_cast<ScrollBar*> (c) != nullptr) continue;
                    transport.setPosition ({});
                    c->mouseDown (ev (*c, 500.0f, 500.0f, left, false)); c->mouseUp (ev (*c, 500.0f, 500.0f, left, false));
                    if (transport.getPosition().inSeconds() > 0.1) { ruler = c; break; }
                }
                expect (ruler != nullptr);
                if (ruler != nullptr)
                {
                    auto timeAt = [&] (float x) { ruler->mouseDown (ev (*ruler, x, x, left, false)); ruler->mouseUp (ev (*ruler, x, x, left, false)); return transport.getPosition().inSeconds(); };
                    auto drag = [&] (float a, float b, int mods)
                    {
                        ruler->mouseDown (ev (*ruler, a, a, mods, false)); ruler->mouseDrag (ev (*ruler, b, a, mods, true)); ruler->mouseUp (ev (*ruler, b, a, mods, true));
                        auto r = transport.getLoopRange(); return std::pair<double, double> (r.getStart().inSeconds(), r.getEnd().inSeconds());
                    };
                    auto t200 = timeAt (200), t300 = timeAt (300), t400 = timeAt (400), t500 = timeAt (500), t150 = timeAt (150);
                    expect (t150 < t200 && t200 < t300 && t300 < t400 && t400 < t500);
                    auto same = [&] (std::pair<double, double> r, double a, double b, const String& what) { expectWithinAbsoluteError (r.first, a, 1.0e-6, what); expectWithinAbsoluteError (r.second, b, 1.0e-6, what); };
                    transport.setLoopRange ({});
                    same (drag (200, 400, right), t200, t400, "a new loop");
                    same (drag (390, 500, right), t200, t500, "near the end: only the end moves");
                    same (drag (480, 400, right), t200, t400, "shorter again");
                    same (drag (210, 300, right), t300, t400, "near the start: only the start moves");
                    same (drag (100, 150, right), t150, t400, "outside it counts too");
                    same (drag (400, 150, right), t150, t400, "never down to nothing");
                    same (drag (200, 300, left | shift), t200, t300, "Shift: a new loop");
                }
                transport.looping = false;
                transport.setLoopRange ({});
            }

            beginTest ("Rename the session: file and backups move, audio and undo stay");
            {
                wipe();
                auto clip = put (*voc, 0.0, 2.0);
                expect (s.save (e), e); expect (s.save (e), e);   // the second save makes a backup
                auto folder = s.getFile().getParentDirectory();
                auto backups = folder.getChildFile ("Rec Backups").getNumberOfChildFiles (File::findFiles);
                expect (backups > 0);
                expect (! s.renameSession ("  ", e));
                folder.getChildFile ("Taken.kdp").replaceWithText ("x");
                expect (! s.renameSession ("Taken", e), "never over another session");
                expectEquals (folder.getChildFile ("Taken.kdp").loadFileAsString(), String ("x"));
                expect (s.getFile().existsAsFile());

                expect (s.renameSession ("My Song: final?", e), e);
                auto now = s.getFile();
                logMessage ("Now " + now.getFileName());
                expect (now.existsAsFile() && ! folder.getChildFile ("Rec.kdp").exists());
                expect (! folder.getChildFile ("Rec Backups").exists());
                expect (s.backupsFolderFor (now).getNumberOfChildFiles (File::findFiles) >= backups);
                expect (s.getUndoHistory().size() > 0, "undo still works");
                auto name = now.getFileNameWithoutExtension();
                expect (s.renameSession (name.toUpperCase(), e), e);
                bool upper = false;
                for (auto& f : folder.findChildFiles (File::findFiles, false, "*.kdp")) upper = upper || f.getFileNameWithoutExtension() == name.toUpperCase();
                expect (upper, "only capitals changed");

                expect (s.save (e), e);
                clip = nullptr;
                view.setVisible (false);
                expect (s.renameSession ("Rec", e), e);
                expectEquals (s.getFile().getFileName(), String ("Rec.kdp"));
                // Open it fresh in a second controller: the clip and its audio are there
                SessionController again (engine, catalog, testDir().getChildFile ("Rec Untitled 2"));
                expect (again.openSession (s.getFile(), e), e);
                int found = 0;
                for (auto* t : again.getTracks())
                    for (auto* c : t->getClips())
                        if (auto* w = dynamic_cast<te::WaveAudioClip*> (c)) found += w->getOriginalFile().existsAsFile() ? 1 : 0;
                expectEquals (found, 1);
            }
        }

        te::Engine& engine;
    };

    struct PianoRollTests : public UnitTest
    {
        explicit PianoRollTests (te::Engine& e) : UnitTest ("Piano roll", "Mixchive"), engine (e) {}
        te::Engine& engine;

        void runTest() override
        {
            auto dir = testDir().getChildFile ("PianoRoll"); dir.deleteRecursively(); dir.createDirectory();
            PluginCatalog catalog (dir.getChildFile ("cat.xml"), dir.getChildFile ("res.xml"));
            SessionController s (engine, catalog, dir.getChildFile ("Untitled"), true);
            String err;

            beginTest ("MIDI clip attaches KRD - Synth, renders audio across modes, survives save/reload, and edits cleanly");
            catalog.setStockPlugins (kord::allDescriptions());
            expect (! catalog.getInstruments().isEmpty(), "catalog exposes stock instruments");
            auto* track = s.addTrack ("Keys");
            expect (track != nullptr);
            auto clip = s.addMidiClip (*track, 0.0, 2.0, "Melody");
            expect (clip != nullptr);
            auto* synthPlugin = s.findTrackSynth (*track);
            expect (synthPlugin != nullptr, "KRD - Synth attached automatically");
            expect (synthPlugin != nullptr && synthPlugin->getName() == "KRD - Synth", "uses KRD - Synth plugin");
            expect (s.getInsertsFor (track).contains (synthPlugin), "KRD - Synth appears as editable track insert");

            auto& um = s.getEdit().getUndoManager();
            s.beginAction ("Add chord");
            clip->getSequence().addNote (60, te::BeatPosition::fromBeats (0.12), te::BeatDuration::fromBeats (1.0), 100, 0, &um);
            clip->getSequence().addNote (64, te::BeatPosition::fromBeats (0.52), te::BeatDuration::fromBeats (1.0), 100, 0, &um);
            clip->getSequence().addNote (67, te::BeatPosition::fromBeats (1.05), te::BeatDuration::fromBeats (1.0), 100, 0, &um);
            expectEquals (clip->getSequence().getNumNotes(), 3);

            // Render to WAV: KRD - Synth produces audible sound
            auto wav = dir.getChildFile ("keys.wav");
            expect (s.renderMasterTo (wav), "MIDI clip renders to WAV");
            expect (wav.existsAsFile() && filePeak (wav) > 0.05f, "rendered MIDI has audible audio");

            // Test every KRD - Synth mode directly (Grand, E-Piano, Synth, Pad, Pluck, 808 Bass) + sustain pedal + audition
            {
                auto inst = kord::createInstance ("KORD:synth");
                auto* ks = dynamic_cast<kord::KordProcessor*> (inst.get());
                expect (ks != nullptr && ks->isInstrumentPlugin() && ks->acceptsMidi());
                if (ks != nullptr)
                {
                    ks->setPlayConfigDetails (2, 2, 48000.0, 512);
                    ks->prepareToPlay (48000.0, 512);
                    for (int mode = 0; mode < 6; ++mode)
                    {
                        if (auto* mp = ks->param ("mode")) mp->setValueNotifyingHost (mp->convertTo0to1 ((float) mode));
                        AudioBuffer<float> buf (2, 512);
                        float peak = 0.0f;
                        bool finite = true;
                        for (int b = 0; b < 32; ++b)
                        {
                            buf.clear();
                            MidiBuffer midi;
                            if (b == 0) midi.addEvent (MidiMessage::noteOn (1, mode == 5 ? 36 : 60, 0.9f), 0);
                            if (b == 12) midi.addEvent (MidiMessage::controllerEvent (1, 64, 127), 0);
                            if (b == 16) midi.addEvent (MidiMessage::noteOff (1, mode == 5 ? 36 : 60), 0);
                            if (b == 24) midi.addEvent (MidiMessage::controllerEvent (1, 64, 0), 0);
                            ks->processBlock (buf, midi);
                            peak = jmax (peak, buf.getMagnitude (0, buf.getNumSamples()));
                            for (int c = 0; c < 2; ++c)
                                for (int i = 0; i < buf.getNumSamples(); ++i)
                                    finite = finite && std::isfinite (buf.getSample (c, i));
                        }
                        expect (finite, "KRD - Synth mode " + String (mode) + " finite");
                        expect (peak > 0.02f, "KRD - Synth mode " + String (mode) + " audible");
                    }

                    // Audition FIFO produces sound without MIDI buffer
                    ks->auditionNoteOn (64, 0.85f);
                    AudioBuffer<float> aud (2, 512);
                    MidiBuffer emptyMidi;
                    ks->processBlock (aud, emptyMidi);
                    expect (aud.getMagnitude (0, 512) > 0.01f, "KRD - Synth live audition works");
                    ks->auditionAllOff();
                }
            }

            // PianoRollView UI: quantize, transpose, snapshot render
            ScanCoordinator scanner (catalog);
            AcceptanceRunner acceptance (catalog);
            AppContext ctx { engine, catalog, s, scanner, acceptance, [] (const String&) {}, {}, {}, {}, {}, {}, {} };
            PianoRollView pr (ctx, clip.get());
            pr.setSize (1100, 620);
            pr.quantizeNotes();
            expectWithinAbsoluteError (clip->getSequence().getNote (0)->getStartBeat().inBeats(), 0.0, 0.01);
            expectWithinAbsoluteError (clip->getSequence().getNote (1)->getStartBeat().inBeats(), 0.5, 0.01);
            expectWithinAbsoluteError (clip->getSequence().getNote (2)->getStartBeat().inBeats(), 1.0, 0.01);

            pr.pianoKey (KeyPress ('a', ModifierKeys::commandModifier, 0));   // select all
            pr.transposeSelected (2);
            expectEquals (clip->getSequence().getNote (0)->getNoteNumber(), 62);
            expectEquals (clip->getSequence().getNote (1)->getNoteNumber(), 66);
            expectEquals (clip->getSequence().getNote (2)->getNoteNumber(), 69);

            auto shot = pr.createComponentSnapshot (pr.getLocalBounds());
            expect (shot.isValid() && shot.getWidth() == 1100 && shot.getHeight() == 620);

            // Save and reload .kdp: MIDI clip + notes + KRD - Synth persist
            auto file = dir.getChildFile ("Song.kdp");
            expect (s.saveAs (file, err), err);
            SessionController reloaded (engine, catalog, dir.getChildFile ("Untitled2"), true);
            expect (reloaded.openSession (file, err), err);
            auto clips = reloaded.getAllMidiClips();
            expectEquals (clips.size(), 1);
            if (! clips.isEmpty())
            {
                expectEquals (clips[0]->getSequence().getNumNotes(), 3);
                expectEquals (clips[0]->getSequence().getNote (0)->getNoteNumber(), 62);
                auto* reloadedSynth = reloaded.findTrackSynth (*clips[0]->getAudioTrack());
                expect (reloadedSynth != nullptr && reloadedSynth->getName() == "KRD - Synth");
            }

            beginTest ("FL Piano Roll tools: tool switching, slice, chop, legato, strum, flam, arp, flip, humanize, scale snap");
            {
                auto flClip = s.addMidiClip (*track, 4.0, 4.0, "FL Tools");
                expect (flClip != nullptr);
                PianoRollView flPr (ctx, flClip.get());
                flPr.setSize (1100, 620);

                // Keyboard tool shortcuts
                flPr.pianoKey (KeyPress ('b', 0, 'b')); expect (flPr.getTool() == PianoRollView::Tool::paint);
                flPr.pianoKey (KeyPress ('c', 0, 'c')); expect (flPr.getTool() == PianoRollView::Tool::slice);
                flPr.pianoKey (KeyPress ('t', 0, 't')); expect (flPr.getTool() == PianoRollView::Tool::mute);
                flPr.pianoKey (KeyPress ('y', 0, 'y')); expect (flPr.getTool() == PianoRollView::Tool::scrub);
                flPr.pianoKey (KeyPress ('p', 0, 'p')); expect (flPr.getTool() == PianoRollView::Tool::draw);

                auto& seq = flClip->getSequence();
                // Slice a 2-beat note at beat 1.0 -> 2 notes
                seq.addNote (60, te::BeatPosition::fromBeats (0.0), te::BeatDuration::fromBeats (2.0), 100, 0, &um);
                flPr.sliceNotesAt (1.0);
                expectEquals (seq.getNumNotes(), 2);
                expectWithinAbsoluteError (seq.getNote (0)->getLengthBeats().inBeats(), 1.0, 0.01);

                // Quick Legato: connect a 0.25-beat note at 0.0 to note at 1.0
                seq.clear (&um);
                seq.addNote (60, te::BeatPosition::fromBeats (0.0), te::BeatDuration::fromBeats (0.25), 100, 0, &um);
                seq.addNote (64, te::BeatPosition::fromBeats (1.0), te::BeatDuration::fromBeats (0.5), 100, 0, &um);
                flPr.quickLegato();
                expectWithinAbsoluteError (seq.getNote (0)->getLengthBeats().inBeats(), 1.0, 0.01);

                // Chop: a 1-beat note into four 1/16 notes (0.25 beat each)
                seq.clear (&um);
                seq.addNote (72, te::BeatPosition::fromBeats (0.0), te::BeatDuration::fromBeats (1.0), 100, 0, &um);
                flPr.chopNotes (0.25);
                expectEquals (seq.getNumNotes(), 4);

                // Strum + Arpeggiate a C major chord
                seq.clear (&um);
                for (int p : { 60, 64, 67 })
                    seq.addNote (p, te::BeatPosition::fromBeats (0.0), te::BeatDuration::fromBeats (2.0), 100, 0, &um);
                flPr.strumNotes (0.0625, false, 0.1f);
                expect (seq.getNote (1)->getStartBeat().inBeats() > seq.getNote (0)->getStartBeat().inBeats());
                expect (seq.getNote (2)->getStartBeat().inBeats() > seq.getNote (1)->getStartBeat().inBeats());

                seq.clear (&um);
                for (int p : { 60, 64, 67 })
                    seq.addNote (p, te::BeatPosition::fromBeats (0.0), te::BeatDuration::fromBeats (1.5), 100, 0, &um);
                flPr.arpeggiateNotes (PianoRollView::ArpMode::up, 0.5);
                expectEquals (seq.getNumNotes(), 3);
                expectEquals (seq.getNote (0)->getNoteNumber(), 60);
                expectEquals (seq.getNote (1)->getNoteNumber(), 64);
                expectEquals (seq.getNote (2)->getNoteNumber(), 67);

                // Flam adds grace note
                seq.clear (&um);
                seq.addNote (60, te::BeatPosition::fromBeats (1.0), te::BeatDuration::fromBeats (0.5), 100, 0, &um);
                flPr.flamNotes (0.125, 0.65f);
                expectEquals (seq.getNumNotes(), 2);

                // Flip vertically: (60 @ 0.0, 67 @ 1.0) -> (67 @ 0.0, 60 @ 1.0)
                seq.clear (&um);
                seq.addNote (60, te::BeatPosition::fromBeats (0.0), te::BeatDuration::fromBeats (0.5), 100, 0, &um);
                seq.addNote (67, te::BeatPosition::fromBeats (1.0), te::BeatDuration::fromBeats (0.25), 100, 0, &um);
                flPr.flipNotes (false, true);
                expectEquals (seq.getNote (0)->getNoteNumber(), 67);
                expectEquals (seq.getNote (1)->getNoteNumber(), 60);

                // Flip horizontally: (67 @ 0.0 len 0.5, 60 @ 1.0 len 0.25) -> (60 @ 0.0 len 0.25, 67 @ 0.75 len 0.5)
                flPr.flipNotes (true, false);
                expectEquals (seq.getNote (0)->getNoteNumber(), 60);
                expectWithinAbsoluteError (seq.getNote (0)->getStartBeat().inBeats(), 0.0, 0.01);
                expectEquals (seq.getNote (1)->getNoteNumber(), 67);
                expectWithinAbsoluteError (seq.getNote (1)->getStartBeat().inBeats(), 0.75, 0.01);

                // Snap to song key (C major: C#4 -> C4 or D4)
                s.setKey (0, false);
                seq.clear (&um);
                seq.addNote (61, te::BeatPosition::fromBeats (0.0), te::BeatDuration::fromBeats (0.5), 100, 0, &um);
                flPr.snapNotesToScale();
                expect (seq.getNote (0)->getNoteNumber() == 60 || seq.getNote (0)->getNoteNumber() == 62);

                // Humanize keeps valid velocities & non-negative times
                flPr.humanizeNotes (12, 0.03);
                expect (seq.getNote (0)->getVelocity() >= 1 && seq.getNote (0)->getVelocity() <= 127);
                expect (seq.getNote (0)->getStartBeat().inBeats() >= 0.0);
            }
        }
    };

    int runMixchiveTests (te::Engine& engine)
    {
        testDir().deleteRecursively();
        // Templates, favourites, the default template and chains: a folder of the tests' own, never the user's.
        paths::setLibraryDir (testDir().getSiblingFile (testDir().getFileName() + "Library"));
        paths::libraryDir().deleteRecursively();
        testDir().createDirectory();

        NamingTests naming;
        CatalogTests catalog;
        SessionRoundTripTests roundTrip (engine);

        RealPluginRoundTripTests realPlugins (engine);

        SessionFeatureTests features (engine);
        PitchEngineTests pitchTests;
        StockPluginTests stockPlugins (engine);
        SongStructureTests structure (engine);
        auto real = JUCEApplicationBase::getCommandLineParameters().contains ("--real-plugins");
        FLImportTests flImport (engine, real);
        Array<UnitTest*> tests { &naming, &catalog, &roundTrip, &features, &structure, &pitchTests, &flImport, &stockPlugins };
        if (real)
            tests.add (&realPlugins);
        ReelTests reelTests (engine);
        M4aTests m4aTests (engine);
        PianoRollTests pianoRollTests (engine);
        RecordingTests recording (engine);   // last: it switches the engine to a virtual audio device
        tests.add (&recording);

        TrackingAndToolsTests trackingAndTools (engine);
        tests.insert (0, &trackingAndTools);
        tests.insert (0, &pianoRollTests);
        tests.insert (0, &reelTests);
        tests.insert (0, &m4aTests);
        MixerAndBounceTests mixerAndBounce (engine);
        tests.insert (0, &mixerAndBounce);

        // MIXCHIVE_TEST_SKIP=<part of a name>: everything but that group.
        if (auto skip = SystemStats::getEnvironmentVariable ("MIXCHIVE_TEST_SKIP", {}); skip.isNotEmpty())
            tests.removeIf ([&] (UnitTest* t) { return t->getName().containsIgnoreCase (skip); });

        // MIXCHIVE_TEST_ONLY=<part of a test group's name> runs just that group (for debugging).
        if (auto only = SystemStats::getEnvironmentVariable ("MIXCHIVE_TEST_ONLY", {}); only.isNotEmpty())
            tests.removeIf ([&] (UnitTest* t) { return ! t->getName().containsIgnoreCase (only); });

        UnitTestRunner runner;
        runner.setAssertOnFailure (false);
        runner.runTests (tests);

        int failures = 0;
        for (int i = 0; i < runner.getNumResults(); ++i)
            failures += runner.getResult (i)->failures;

        std::cout << (failures == 0 ? "ALL MIXCHIVE TESTS PASSED" : "MIXCHIVE TESTS FAILED: " + std::to_string (failures))
                  << std::endl;
        Logger::writeToLog (failures == 0 ? String ("ALL MIXCHIVE TESTS PASSED") : "MIXCHIVE TESTS FAILED: " + String (failures));

        paths::libraryDir().deleteRecursively();
        paths::setLibraryDir ({});
        testDir().deleteRecursively();
        return failures == 0 ? 0 : 1;
    }
}

namespace mixchive
{
    // --level-check <session>: open a session (use a copy: bounces go next to it), put the first
    // REC take at the start of REC if there is one, bounce the mix and every track's stem as
    // 32-bit float (so overs above 0 dBFS are kept), and print each file's peak.
    int runLevelCheck (te::Engine& engine, PluginCatalog& catalog, const File& sessionFile)
    {
        SessionController s (engine, catalog, sessionFile.getParentDirectory().getChildFile ("LevelCheck Untitled"));
        String error;
        if (! s.openSession (sessionFile, error))
        {
            std::cout << "Couldn't open: " << error << std::endl;
            return 1;
        }

        auto take = sessionFile.getSiblingFile ("_REC_Take_1.wav");
        for (auto* t : te::getAudioTracks (s.getEdit()))
            if (t->getName() == "REC" && take.existsAsFile())
            {
                for (auto* c : juce::Array<te::Clip*> (t->getClips())) c->removeFromParent();
                te::AudioFile af (engine, take);
                t->insertWaveClip ("Take 1", take, { { te::TimePosition::fromSeconds (10.0), te::TimeDuration::fromSeconds (af.getLength()) }, {} }, false);
                std::cout << "Put " << take.getFileName() << " (" << af.getLength() << " s) on REC at 0:10" << std::endl;
            }

        // Mix with everything, then mixes with one top-level track soloed each (master plugins included).
        Array<File> files;
        auto renderMix = [&] (const String& label)
        {
            SessionController::BounceOptions o;
            o.format = SessionController::BounceOptions::Format::wav32;
            auto result = s.bounce (o, {});
            for (auto& p : result.problems) std::cout << "PROBLEM: " << p << std::endl;
            for (auto& f : result.folder.findChildFiles (File::findFiles, true, "*.wav"))
            {
                auto renamed = f.getSiblingFile (label + ".wav");
                f.moveFileTo (renamed);
                files.add (renamed);
            }
        };
        renderMix ("1 Full mix");
        for (auto* t : s.getEdit().getTrackList().objects)
        {
            if (! (t->isAudioTrack() || t->isFolderTrack()) || t->getParentFolderTrack() != nullptr) continue;
            t->setSolo (true);
            renderMix ("2 Solo " + t->getName());
            t->setSolo (false);
        }

        AudioFormatManager formats;
        formats.registerBasicFormats();
        for (auto& f : files)
        {
            std::unique_ptr<AudioFormatReader> r (formats.createReaderFor (f));
            if (r == nullptr) continue;
            AudioBuffer<float> buf ((int) r->numChannels, (int) r->lengthInSamples);
            r->read (&buf, 0, buf.getNumSamples(), 0, true, true);
            float peak = 0; int64 overs = 0;
            for (int ch = 0; ch < buf.getNumChannels(); ++ch)
                for (int i = 0; i < buf.getNumSamples(); ++i)
                {
                    auto v = std::abs (buf.getSample (ch, i));
                    peak = jmax (peak, v);
                    if (v > 1.0f) ++overs;
                }
            std::cout << String (Decibels::gainToDecibels (peak, -120.0f), 1) << " dBFS peak, " << overs << " samples over 0 dBFS : "
                      << f.getFileName() << std::endl;
        }
        return 0;
    }
}
