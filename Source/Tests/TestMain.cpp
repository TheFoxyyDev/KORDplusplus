#include <cstdio>
#include <cstdlib>
#include <iostream>
#include "App/EngineSetup.h"
#include "App/Theme.h"

namespace mixchive
{
    struct TestRunOptions
    {
        bool includeRealPlugins = false;
        bool listOnly = false;
        juce::String onlyFilter;
        juce::String skipFilter;
    };

    int runMixchiveTests (te::Engine&, const TestRunOptions&);
}

namespace
{
    juce::File& crashLogFile()
    {
        static juce::File f;
        return f;
    }

    class ConsoleAndFileLogger final : public juce::Logger
    {
    public:
        explicit ConsoleAndFileLogger (const juce::File& logFile)
        {
            if (logFile != juce::File())
            {
                logFile.deleteFile();
                fileLogger = std::make_unique<juce::FileLogger> (logFile, "KORD tests", 0);
            }
        }

        void logMessage (const juce::String& message) override
        {
            std::cout << message << std::endl;
            if (fileLogger != nullptr)
                fileLogger->logMessage (message);
        }

    private:
        std::unique_ptr<juce::FileLogger> fileLogger;
    };

    class IsolatedPropertyStorage final : public te::PropertyStorage
    {
    public:
        explicit IsolatedPropertyStorage (juce::File rootDir)
            : te::PropertyStorage ("Mixchive"), root (std::move (rootDir))
        {
            root.createDirectory();
        }

        juce::File getAppCacheFolder() override
        {
            auto d = root.getChildFile ("Cache");
            d.createDirectory();
            return d;
        }

        juce::File getAppPrefsFolder() override { return root; }

    private:
        juce::File root;
    };

    void handleCrash (void*)
    {
        auto msg = "\n!!! CRASH in the tests. Stack:\n" + juce::SystemStats::getStackBacktrace() + "\n";
        std::cerr << msg << std::flush;
        if (crashLogFile() != juce::File())
            crashLogFile().appendText (msg);
    }
}

int main (int argc, char* argv[])
{
    mixchive::TestRunOptions options;
    juce::String logPath;

    for (int i = 1; i < argc; ++i)
    {
        juce::String arg = juce::String::fromUTF8 (argv[i]);
        if (arg == "--real-plugins")
            options.includeRealPlugins = true;
        else if (arg == "--list")
            options.listOnly = true;
        else if (arg == "--only" && i + 1 < argc)
            options.onlyFilter = juce::String::fromUTF8 (argv[++i]);
        else if (arg == "--skip" && i + 1 < argc)
            options.skipFilter = juce::String::fromUTF8 (argv[++i]);
        else if (arg == "--test-log" && i + 1 < argc)
            logPath = juce::String::fromUTF8 (argv[++i]);
        else if (arg == "--run-tests")
            continue;
        else if (arg == "--help" || arg == "-h")
        {
            std::cout << "Usage: MixchiveTests [--only <suite>] [--skip <suite>] [--real-plugins] [--test-log <file>] [--list]\n";
            return 0;
        }
        else
        {
            std::cerr << "Unknown option: " << arg << std::endl;
            return 2;
        }
    }

    juce::ScopedJuceInitialiser_GUI juceInit;

    juce::File logFile = logPath.isNotEmpty() ? juce::File::getCurrentWorkingDirectory().getChildFile (logPath) : juce::File();
    ConsoleAndFileLogger logger (logFile);
    juce::Logger::setCurrentLogger (&logger);
    crashLogFile() = logFile;
    juce::SystemStats::setApplicationCrashHandler (handleCrash);

    auto engineTempRoot = juce::File::getSpecialLocation (juce::File::tempDirectory)
        .getChildFile ("MixchiveTestEngine_" + juce::Uuid().toDashedString());

    int exitCode = 1;
    {
        mixchive::theme::LookAndFeel lookAndFeel;
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);

        mixchive::PluginCatalog catalog;
        if (options.includeRealPlugins)
            catalog.load();
        mixchive::audioprefs::apply();

        auto engine = mixchive::createEngine (catalog, false, false,
                                              std::make_unique<IsolatedPropertyStorage> (engineTempRoot));
        mixchive::registerBuiltIns (*engine, catalog);

        exitCode = mixchive::runMixchiveTests (*engine, options);

        engine.reset();
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

    engineTempRoot.deleteRecursively();

    juce::Logger::setCurrentLogger (nullptr);
    std::cout << std::flush;
    std::cerr << std::flush;

    if (options.includeRealPlugins)
    {
        // External plugins like Waves WaveShell can leave background threads that abort on exit().
        std::fflush (nullptr);
        std::_Exit (exitCode);
    }

    return exitCode;
}
