#include <cstdlib>
#include <cstdio>
#include "MainComponent.h"
#include "LyricsPanel.h"
#include "Rhymes.h"
#include "QrCode.h"
#include "FitWindow.h"
#include "Splash.h"
#include "KordLogo.h"
#include "../Kord/KordPlugin.h"
#include "../Kord/KordRegistry.h"
#include <iostream>
#include "PluginWindow.h"
#include "GainStage.h"
#include "MasterGuard.h"
#include "VocalSense.h"
#include "PianoSynth.h"
#include "FakeAudioDevice.h"
#include "AudioPrefs.h"
#include "HangWatch.h"
#include "MediaWindows.h"

namespace mixchive { int runMixchiveTests (te::Engine&); int runLevelCheck (te::Engine&, PluginCatalog&, const juce::File&); }

using namespace juce;

static File& testLogFile() { static File f; return f; }

class MixchiveApplication final : public JUCEApplication
{
public:
    const String getApplicationName() override       { return "KORD"; }
    const String getApplicationVersion() override    { return KORD_VERSION; }
    bool moreThanOneInstanceAllowed() override       { auto c = getCommandLineParameters(); return c.contains ("--run-tests") || c.contains ("--level-check") || c.contains ("--import-preview") || c.contains ("--lyrics-preview") || c.contains ("--window-preview") || c.contains ("--qr-preview") || c.contains ("--splash-preview") || c.contains ("--plugin-preview") || c.contains ("--autotune-file") || c.contains ("--style-preview") || c.contains ("--remove-template-return"); }

    void initialise (const String& commandLine) override
    {
        LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);

        // --fake-device: a silent stand-in interface shaped like AirPods in headset mode (1 in,
        // 1 out, 16 kHz), with its own settings file, so diagnostics never reach real hardware.
        fakeDevice = commandLine.contains ("--fake-device");
        commandLineRun = commandLine.contains ("--run-tests") || commandLine.contains ("--level-check") || commandLine.contains ("--import-preview") || commandLine.contains ("--lyrics-preview") || commandLine.contains ("--window-preview") || commandLine.contains ("--qr-preview") || commandLine.contains ("--splash-preview") || commandLine.contains ("--plugin-preview") || commandLine.contains ("--autotune-file") || commandLine.contains ("--style-preview") || commandLine.contains ("--remove-template-return");

        // A normal launch: the boot screen first, then everything loads behind it in steps.
        if (! commandLineRun && ! fakeDevice)
        {
            if (auto files = sessionsIn (commandLine); ! files.isEmpty()) pendingOpen = files.getLast();
            bootWithSplash();
            return;
        }

        loadSettingsAndCatalog();
        createEngine();
        registerBuiltIns();

        if (commandLine.contains ("--run-tests"))
        {
            // --test-log <file>: also write the results to a file (on Windows, a windowed app has no console).
            auto logPath = commandLine.contains ("--test-log") ? commandLine.fromFirstOccurrenceOf ("--test-log", false, false).trim().unquoted() : String();
            MessageManager::callAsync ([this, logPath]
            {
                std::unique_ptr<FileLogger> fileLog;
                if (logPath.isNotEmpty())
                {
                    File (logPath).deleteFile();
                    fileLog = std::make_unique<FileLogger> (File (logPath), "KORD tests", 0);
                    Logger::setCurrentLogger (fileLog.get());
                    testLogFile() = File (logPath);
                    // If a test crashes, write where (the stack) into the log before the process dies.
                    SystemStats::setApplicationCrashHandler ([] (void*)
                    {
                        testLogFile().appendText ("\n!!! CRASH in the tests. Stack:\n" + SystemStats::getStackBacktrace() + "\n");
                    });
                }
                setApplicationReturnValue (mixchive::runMixchiveTests (*engine));
                Logger::setCurrentLogger (nullptr);
                quit();
            });
            return;
        }

        // Diagnostics: --level-check <session.mixchive>. Renders the session's mix and each
        // track (with plugins) next to it and prints the peak levels. Never saves the session.
        if (commandLine.contains ("--level-check"))
        {
            auto path = commandLine.fromFirstOccurrenceOf ("--level-check", false, false).trim().unquoted();
            MessageManager::callAsync ([this, path]
            {
                setApplicationReturnValue (mixchive::runLevelCheck (*engine, catalog, File (path)));
                quit();
            });
            return;
        }

        // Diagnostics: --import-preview <out.png> <stems folder>. Draws the Import stems window to
        // PNG files (empty and filled), without showing anything or opening the audio device.
        if (commandLine.contains ("--import-preview"))
        {
            auto args = StringArray::fromTokens (commandLine.fromFirstOccurrenceOf ("--import-preview", false, false), true);
            args.removeEmptyStrings();
            MessageManager::callAsync ([this, args]
            {
                auto dir = File::createTempFile ("kord-preview");
                dir.createDirectory();
                {
                    mixchive::SessionController session (*engine, catalog, dir, true);
                    mixchive::ScanCoordinator scanner (catalog);
                    mixchive::AcceptanceRunner acceptance (catalog);
                    mixchive::AppContext ctx { *engine, catalog, session, scanner, acceptance, [] (const String&) {}, {}, {}, {}, {} };
                    mixchive::writeStemImportPreview (ctx, File (args[0].unquoted()), File (args[1].unquoted()));
                }
                dir.deleteRecursively();
                setApplicationReturnValue (0);
                quit();
            });
            return;
        }

        // Diagnostics: --splash-preview <out.png>: the boot screen part-way through loading.
        if (commandLine.contains ("--splash-preview"))
        {
            auto out = File (commandLine.fromFirstOccurrenceOf ("--splash-preview", false, false).trim().unquoted());
            mixchive::SplashScreenWindow s (splashLogo(), "Version " + getApplicationVersion(), 3000, false);
            s.setStatus ("Opening your audio interface...", 0.4f);
            s.freezeAt (1900.0, 0.42f);
            auto img = s.createComponentSnapshot (s.getLocalBounds(), true, 2.0f);
            out.deleteFile();
            FileOutputStream os (out);
            PNGImageFormat().writeImageToStream (img, os);
            os.flush();
            setApplicationReturnValue (0);
            quit();
            return;
        }

        // Diagnostics: --autotune-file <in.wav> <out.wav> <key 0-11> <scale 0-5> <speed ms>: run a vocal
        // through KRD - Autotune offline and report how close it lands to the scale, and how clean it is.
        if (commandLine.contains ("--autotune-file"))
        {
            auto args = StringArray::fromTokens (commandLine.fromFirstOccurrenceOf ("--autotune-file", false, false), true);
            args.removeEmptyStrings();
            for (auto& a : args) a = a.unquoted();
            MessageManager::callAsync ([this, args]
            {
                std::cout << kord::autotuneFileReport (File (args[0]), File (args[1]), args[2].getIntValue(), args[3].getIntValue(),
                                                      args[4].getFloatValue()) << std::endl;
                std::fflush (nullptr);
                std::_Exit (0);
            });
            return;
        }

        // Diagnostics: --plugin-preview <out.png> <plugin id> [factory preset number]: a KORD stock
        // plugin's window after a few seconds of music-like noise has gone through it.
        if (commandLine.contains ("--plugin-preview"))
        {
            auto args = StringArray::fromTokens (commandLine.fromFirstOccurrenceOf ("--plugin-preview", false, false), true);
            args.removeEmptyStrings();
            auto out = File (args[0].unquoted());
            auto instance = kord::createInstance (args[1]);
            auto* proc = dynamic_cast<kord::KordProcessor*> (instance.get());
            if (proc == nullptr) { setApplicationReturnValue (1); quit(); return; }
            proc->setPlayConfigDetails (2, 2, 48000.0, 512);
            proc->prepareToPlay (48000.0, 512);
            if (args.size() > 2)
            {
                auto presets = proc->factoryPresets();
                auto i = args[2].getIntValue();
                if (isPositiveAndBelow (i, presets.size())) presets[i].second (*proc);
            }
            std::unique_ptr<AudioProcessorEditor> editor (proc->createEditorIfNeeded());
            AudioBuffer<float> buffer (2, 512);
            MidiBuffer midi;
            Random rnd (7);
            float pinkL = 0, pinkM = 0, phase = 0, phase2 = 0;
            for (int frame = 0; frame < 45; ++frame)
            {
                for (int block = 0; block < 3; ++block)
                {
                    for (int i = 0; i < 512; ++i)
                    {
                        // Pinkish noise with a bass note and a vocal-range tone, roughly like a mix.
                        auto w = rnd.nextFloat() * 2.0f - 1.0f;
                        pinkL = 0.995f * pinkL + 0.05f * w;
                        pinkM = 0.6f * pinkM + 0.4f * w;
                        phase += MathConstants<float>::twoPi * 55.0f / 48000.0f;
                        phase2 += MathConstants<float>::twoPi * 440.0f / 48000.0f;
                        auto v = 0.25f * pinkL + 0.04f * pinkM + 0.2f * std::sin (phase) + 0.05f * std::sin (phase2) * (0.5f + 0.5f * std::sin (phase * 0.01f));
                        buffer.setSample (0, i, v);
                        buffer.setSample (1, i, v * 0.9f + 0.01f * w);
                    }
                    proc->processBlock (buffer, midi);
                }
                MessageManager::getInstance()->runDispatchLoopUntil (34);
            }
            auto img = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
            out.deleteFile();
            FileOutputStream os (out);
            PNGImageFormat().writeImageToStream (img, os);
            os.flush();
            editor.reset();
            instance.reset();
            setApplicationReturnValue (0);
            quit();
            return;
        }

        // Diagnostics: --qr-preview <out.png> <text>: the booth remote's QR code, 8 pixels per module.
        if (commandLine.contains ("--qr-preview"))
        {
            auto args = StringArray::fromTokens (commandLine.fromFirstOccurrenceOf ("--qr-preview", false, false), true);
            args.removeEmptyStrings();
            auto qr = args.contains ("--portable") ? mixchive::qr::toImage (mixchive::qr::encode (args[1].unquoted()))
                                                   : mixchive::makeQrCode (args[1].unquoted());
            Image big (Image::RGB, qr.getWidth() * 8 + 64, qr.getHeight() * 8 + 64, true);
            {
                Graphics g (big);
                g.fillAll (Colours::white);
                g.setImageResamplingQuality (Graphics::lowResamplingQuality);
                g.drawImage (qr, Rectangle<float> (32.0f, 32.0f, qr.getWidth() * 8.0f, qr.getHeight() * 8.0f));
            }
            File out (args[0].unquoted());
            out.deleteFile();
            FileOutputStream os (out);
            PNGImageFormat().writeImageToStream (big, os);
            os.flush();
            setApplicationReturnValue (qr.isValid() ? 0 : 1);
            quit();
            return;
        }

        // --remove-template-return <name>: take a return (track, sends, bus name) out of every template file.
        if (commandLine.contains ("--remove-template-return"))
        {
            auto name = commandLine.fromFirstOccurrenceOf ("--remove-template-return", false, false).trim().unquoted();
            MessageManager::callAsync ([this, name]
            {
                int files = 0;
                for (auto& f : mixchive::SessionController::listTemplates())
                {
                    String error;
                    auto n = mixchive::SessionController::removeReturnFromTemplateFile (f, name, error);
                    std::cout << f.getFullPathName() << ": " << (error.isNotEmpty() ? error : String (n) + " removed") << std::endl;
                    files += n > 0 ? 1 : 0;
                }
                std::cout << name << " removed from " << files << " template(s)" << std::endl;
                setApplicationReturnValue (0);
                quit();
            });
            return;
        }

        // Diagnostics: --style-preview <out.png>: buttons, faders and knobs on a panel, to check the look.
        if (commandLine.contains ("--style-preview"))
        {
            auto out = File (commandLine.fromFirstOccurrenceOf ("--style-preview", false, false).trim().unquoted());
            MessageManager::callAsync ([this, out]
            {
                struct Sheet : Component
                {
                    OwnedArray<Component> items;
                    Sheet()
                    {
                        auto addButton = [this] (const String& t, bool on, bool enabled, int x, int y, int w)
                        {
                            auto* b = new TextButton (t); items.add (b);
                            b->setClickingTogglesState (true); b->setToggleState (on, dontSendNotification);
                            b->setEnabled (enabled); b->setBounds (x, y, w, 30); addAndMakeVisible (b);
                        };
                        addButton ("+ Track", false, true, 20, 20, 96);  addButton ("+ Bus", false, true, 126, 20, 86);
                        addButton ("Pointer", true, true, 222, 20, 90);  addButton ("Cut", false, true, 322, 20, 70);
                        addButton ("Perception", false, true, 402, 20, 120); addButton ("Automate", false, true, 532, 20, 110);
                        addButton ("Disabled", false, false, 652, 20, 100);
                        const char* names[] = { "M", "S", "R" };
                        for (int i = 0; i < 3; ++i) addButton (names[i], i == 0, true, 20 + i * 40, 66, 34);
                        auto& pal = mixchive::theme::trackPalette();
                        int colours[] = { 0, 3, 1, 2, 7, 4, 5, 9 };
                        const char* labels[] = { "REC", "BEAT", "LEAD", "DOUBLE", "ADLIB", "HARM", "FX", "RETURN" };
                        for (int i = 0; i < 8; ++i)
                        {
                            auto* k = new Slider (Slider::RotaryHorizontalVerticalDrag, Slider::NoTextBox); items.add (k);
                            k->setRange (-1, 1); k->setValue (i % 2 == 0 ? 0.0 : (i - 4) * 0.2);
                            k->setBounds (20 + i * 92 + 26, 112, 40, 40); addAndMakeVisible (k);
                            auto* f = new Slider (Slider::LinearVertical, Slider::NoTextBox); items.add (f);
                            f->setRange (0, 1); f->setValue (0.45 + 0.06 * i);
                            f->setColour (Slider::trackColourId, pal[colours[i]]);
                            f->setBounds (20 + i * 92 + 16, 160, 60, 300); addAndMakeVisible (f);
                            auto* l = new Label ({}, labels[i]); items.add (l);
                            l->setJustificationType (Justification::centred);
                            l->setColour (Label::backgroundColourId, pal[colours[i]]);
                            l->setColour (Label::textColourId, Colours::white);
                            l->setFont (mixchive::theme::ui (12.0f, true));
                            l->setBounds (20 + i * 92 + 4, 470, 84, 22); addAndMakeVisible (l);
                        }
                        auto* h = new Slider (Slider::LinearHorizontal, Slider::NoTextBox); items.add (h);
                        h->setRange (0, 1); h->setValue (0.6); h->setBounds (160, 66, 220, 30); addAndMakeVisible (h);
                        setSize (780, 510);
                    }
                    void paint (Graphics& g) override   { g.fillAll (mixchive::theme::panel); }
                };
                Sheet sheet;
                auto img = sheet.createComponentSnapshot (sheet.getLocalBounds(), true, 2.0f);
                out.deleteFile();
                FileOutputStream os (out);
                PNGImageFormat().writeImageToStream (img, os);
                setApplicationReturnValue (0);
                quit();
            });
            return;
        }

        // Diagnostics: --window-preview <out.png> <width> [section,section]: the toolbar and playlist bar.
        if (commandLine.contains ("--window-preview"))
        {
            auto args = StringArray::fromTokens (commandLine.fromFirstOccurrenceOf ("--window-preview", false, false), true);
            args.removeEmptyStrings();
            MessageManager::callAsync ([this, args]
            {
                mixchive::MainComponent::writeWindowPreview (*engine, catalog, File (args[0].unquoted()),
                                                             StringArray::fromTokens (args[2], ",", {}), args[1].getIntValue());
                setApplicationReturnValue (0);
                quit();
            });
            return;
        }

        // Diagnostics: --lyrics-preview <out.png> <dictionary> <word>... Prints the rhymes for each word
        // and draws the lyrics panel (Write mode, with rhymes) to a PNG.
        if (commandLine.contains ("--lyrics-preview"))
        {
            auto args = StringArray::fromTokens (commandLine.fromFirstOccurrenceOf ("--lyrics-preview", false, false), true);
            args.removeEmptyStrings();
            MessageManager::callAsync ([this, args]
            {
                mixchive::rhyme::setDictionaryOverride (File (args[1].unquoted()));
                for (int i = 0; i < 200 && mixchive::rhyme::shared() == nullptr && ! mixchive::rhyme::sharedIsMissing(); ++i)
                    Thread::sleep (50);
                if (auto d = mixchive::rhyme::shared())
                {
                    std::cout << "dictionary: " << d->size() << " words" << std::endl;
                    for (int i = 2; i < args.size(); ++i)
                    {
                        auto r = d->rhymesFor (args[i], 30);
                        std::cout << args[i] << " (" << r.syllables << " syl" << (r.known ? "" : ", guessed") << ")\n  perfect: "
                                  << r.perfect.joinIntoString (", ") << "\n  near: " << r.near.joinIntoString (", ") << std::endl;
                    }
                }
                else std::cout << "no dictionary" << std::endl;

                auto dir = File::createTempFile ("kord-preview");
                dir.createDirectory();
                {
                    mixchive::SessionController session (*engine, catalog, dir, true);
                    mixchive::ScanCoordinator scanner (catalog);
                    mixchive::AcceptanceRunner acceptance (catalog);
                    mixchive::AppContext ctx { *engine, catalog, session, scanner, acceptance, [] (const String&) {}, {}, {}, {}, {} };
                    String lyrics = "I been chasing money since the summer\nEvery night I'm working like a runner\n"
                                    "They don't see the vision, never wonder\nNow my name is ringing out like thunder\n\n"
                                    "Pull up in the night time\nEverything is lit up, it's the right time\n";
                    session.setLyrics (lyrics);
                    mixchive::LyricsPanel panel (ctx);
                    panel.setSingMode (false);
                    panel.setBounds (0, 0, mixchive::LyricsPanel::width, 820);
                    panel.previewCaret (lyrics.indexOf ("summer") + 6);
                    auto img = panel.createComponentSnapshot (panel.getLocalBounds(), true, 2.0f);
                    File out (args[0].unquoted());
                    out.deleteFile();
                    FileOutputStream os (out);
                    PNGImageFormat().writeImageToStream (img, os);
                }
                dir.deleteRecursively();
                setApplicationReturnValue (0);
                quit();
            });
            return;
        }

        window = std::make_unique<MainWindow> (*engine, catalog);
        hangWatch = std::make_unique<mixchive::HangWatch>();
    }

    void loadSettingsAndCatalog()
    {
        catalog.load();
        if (! commandLineRun && ! fakeDevice)
        {
            PropertiesFile settings (mixchive::settingsOptions());   // thread count is read when playback starts
            mixchive::audioprefs::load (settings);
        }
        mixchive::audioprefs::apply();
    }

    void createEngine()
    {
        // KORD adds the audio device types itself (never Tracktion's automatic setup): the Mac's
        // CoreAudio list goes through a filter that hides Bluetooth microphones. With AirPods connected,
        // macOS makes their mic the default input; opening it next to the output switched the AirPods
        // into 16 kHz headset mode while running and crashed KORD at launch.
        mixchive::installMediaFormats();   // Windows: .m4a
        engine = std::make_unique<te::Engine> (fakeDevice ? "Mixchive Diagnostics" : "Mixchive",
                                               std::make_unique<mixchive::MixchiveUIBehaviour>(),
                                               std::make_unique<mixchive::MixchiveEngineBehaviour> (catalog, false, false));
        if (std::unique_ptr<juce::AudioFormat> media { mixchive::createMediaFormat() })
            engine->getAudioFileFormatManager().addFormat ([] { return mixchive::createMediaFormat(); }, false, false);
        auto& devices = engine->getDeviceManager();
        if (fakeDevice)
        {
            devices.deviceManager.addAudioDeviceType (std::make_unique<mixchive::FakeAudioDeviceType> (1, 1, 16000.0, 512));
            devices.initialise();
        }
        else if (! commandLineRun)
        {
            for (auto& type : mixchive::audioprefs::createDeviceTypes())
                devices.deviceManager.addAudioDeviceType (std::move (type));
            devices.initialise();
        }
    }

    void registerBuiltIns()
    {
        engine->getPluginManager().createBuiltInType<mixchive::GainStagePlugin>();
        engine->getPluginManager().createBuiltInType<mixchive::MasterGuardPlugin>();
        engine->getPluginManager().createBuiltInType<mixchive::VocalSensePlugin>();
        engine->getPluginManager().createBuiltInType<mixchive::PianoSynthPlugin>();

        // KORD's own stock plugins, served by an in-app plugin format.
        auto& formats = engine->getPluginManager().pluginFormatManager;
        bool hasKord = false;
        for (auto* f : formats.getFormats()) hasKord = hasKord || f->getName() == kord::KordFormat::formatName;
        if (! hasKord) formats.addFormat (new kord::KordFormat());
        catalog.setStockPlugins (kord::allDescriptions());

        catalog.updateKnownPluginList (engine->getPluginManager().knownPluginList);
    }

    static Image splashLogo()   { return mixchive::kordWordmark(); }

    // Each step runs on the message thread with a short pause between, so the boot screen keeps
    // drawing. KORD shows after at least 3 seconds, or as soon as loading is done if it takes longer.
    void bootWithSplash()
    {
        splash = std::make_unique<mixchive::SplashScreenWindow> (splashLogo(), "Version " + getApplicationVersion());

        struct Step { const char* text; float progress; std::function<void()> work; };
        auto steps = std::make_shared<std::vector<Step>>();
        steps->push_back ({ "Loading your plugin list...", 0.15f, [this] { loadSettingsAndCatalog(); } });
        steps->push_back ({ "Opening your audio interface...", 0.40f, [this] { createEngine(); } });
        steps->push_back ({ "Loading KORD's effects...", 0.65f, [this] { registerBuiltIns(); } });
        steps->push_back ({ "Opening the session...", 0.85f, [this] { window = std::make_unique<MainWindow> (*engine, catalog, false); hangWatch = std::make_unique<mixchive::HangWatch>();
                                                                           if (pendingOpen != File()) { window->content->openDocument (pendingOpen); pendingOpen = File(); } } });

        auto next = std::make_shared<std::function<void (size_t)>>();
        *next = [this, steps, next] (size_t i)
        {
            if (i >= steps->size())
            {
                splash->finish ([this]
                {
                    window->setVisible (true);
                    window->toFront (true);
                    MessageManager::callAsync ([this] { splash.reset(); });
                });
                return;
            }
            splash->setStatus ((*steps)[i].text, (*steps)[i].progress);
            Timer::callAfterDelay (40, [this, steps, next, i]
            {
                (*steps)[i].work();
                (*next) (i + 1);
            });
        };
        Timer::callAfterDelay (60, [next] { (*next) (0); });
    }

    void shutdown() override
    {
        hangWatch.reset();
        splash.reset();
        window.reset();
        engine.reset();
        LookAndFeel::setDefaultLookAndFeel (nullptr);

        // Everything is saved and closed by now. End the process here instead of running the
        // system's exit teardown: the Waves WaveShell leaves a background reporting thread
        // running, and when exit() destroys Waves' globals under it, that thread aborts
        // ("mutex lock failed") and macOS reports a crash after every few quits.
        std::fflush (nullptr);
        std::_Exit (getApplicationReturnValue());
    }

    void systemRequestedQuit() override
    {
        if (window == nullptr || ! window->isVisible()) { quit(); return; }
        window->content->confirmQuit ([this] { quit(); });   // asks first when there are unsaved changes
    }

    // Sessions handed to KORD from outside: Finder double-click or "open -a KORD song.kdp" (old .mixchive files too).
    static Array<File> sessionsIn (const String& commandLine)
    {
        Array<File> files;
        for (auto t : StringArray::fromTokens (commandLine, true))
            if (File f (t.unquoted()); File::isAbsolutePath (t.unquoted()) && mixchive::SessionController::isProjectFile (f) && f.existsAsFile())
                files.add (f);
        return files;
    }

    void anotherInstanceStarted (const String& commandLine) override
    {
        auto files = sessionsIn (commandLine);
        if (files.isEmpty()) return;
        if (window != nullptr && window->content != nullptr) window->content->openDocument (files.getLast());
        else pendingOpen = files.getLast();
    }

private:
    struct MainWindow final : public mixchive::FittedWindow
    {
        MainWindow (te::Engine& e, mixchive::PluginCatalog& c, bool show = true)
            : FittedWindow ("KORD", mixchive::theme::bg, DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            content = new mixchive::MainComponent (e, c);
            setContentOwned (content, true);
            setResizable (true, false);
            fitToScreen ({ 1500, 920 }, { 1500, 720 }, { 980, 640 });   // 1500 wide: the whole toolbar shows
            setVisible (show);
        }

        void closeButtonPressed() override { JUCEApplication::getInstance()->systemRequestedQuit(); }

        mixchive::MainComponent* content = nullptr;
    };

    mixchive::theme::LookAndFeel lookAndFeel;
    mixchive::PluginCatalog catalog;
    std::unique_ptr<te::Engine> engine;
    std::unique_ptr<MainWindow> window;
    std::unique_ptr<mixchive::SplashScreenWindow> splash;
    std::unique_ptr<mixchive::HangWatch> hangWatch;
    File pendingOpen;   // a session to open once the window exists
    bool fakeDevice = false, commandLineRun = false;
};

START_JUCE_APPLICATION (MixchiveApplication)
