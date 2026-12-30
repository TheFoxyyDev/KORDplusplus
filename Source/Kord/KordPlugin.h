#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <atomic>
#include <functional>

// KORD's own stock plugins ("KRD - Ekualizer", "KRD - Kompressor", ...).
//
// They are ordinary juce::AudioProcessors served by a small in-app plugin format ("KORD"),
// so the engine treats them exactly like a VST3: the browser, chains, presets, automation,
// "last tweaked", Tracking Mode and Windows all work without anything special.
namespace kord
{
    //==========================================================================
    // A lock-free mono tap for the analyzers: the audio thread writes, the UI reads the newest
    // samples. A torn read only shows up as a slightly wrong frame in a 30 fps picture.
    class AnalyzerTap
    {
    public:
        static constexpr int size = 8192;
        void push (const float* l, const float* r, int n) noexcept
        {
            auto w = write.load (std::memory_order_relaxed);
            for (int i = 0; i < n; ++i)
            {
                data[(size_t) (w & (size - 1))] = r != nullptr ? 0.5f * (l[i] + r[i]) : l[i];
                ++w;
            }
            write.store (w, std::memory_order_release);
        }
        // Copies the newest n samples (n <= size), oldest first.
        void read (float* dest, int n) const noexcept
        {
            auto w = write.load (std::memory_order_acquire);
            for (int i = 0; i < n; ++i)
                dest[i] = data[(size_t) ((w - n + i) & (size - 1))];
        }
        uint64_t written() const noexcept   { return write.load (std::memory_order_acquire); }

    private:
        std::array<float, size> data {};
        std::atomic<uint64_t> write { 0 };
    };

    // Peak and RMS of the last blocks, for meters. Written by audio, read by UI.
    struct LevelPair
    {
        std::atomic<float> peakL { 0 }, peakR { 0 }, rmsL { 0 }, rmsR { 0 }, graphPeak { 0 }, viewPeak { 0 };
        float takeGraphPeak() noexcept   { return graphPeak.exchange (0.0f, std::memory_order_relaxed); }
        float takeViewPeak() noexcept    { return viewPeak.exchange (0.0f, std::memory_order_relaxed); }   // for a plugin's own display
        void set (const juce::AudioBuffer<float>& b, int n) noexcept
        {
            auto ch = b.getNumChannels();
            if (ch == 0 || n == 0) return;
            auto l = b.getReadPointer (0), r = b.getReadPointer (ch > 1 ? 1 : 0);
            float pl = 0, pr = 0; double sl = 0, sr = 0;
            for (int i = 0; i < n; ++i)
            {
                pl = juce::jmax (pl, std::abs (l[i])); pr = juce::jmax (pr, std::abs (r[i]));
                sl += (double) l[i] * l[i];           sr += (double) r[i] * r[i];
            }
            // Peaks hold the max until the UI takes them; RMS is per block.
            peakL.store (juce::jmax (peakL.load (std::memory_order_relaxed), pl), std::memory_order_relaxed);
            peakR.store (juce::jmax (peakR.load (std::memory_order_relaxed), pr), std::memory_order_relaxed);
            graphPeak.store (juce::jmax (graphPeak.load (std::memory_order_relaxed), juce::jmax (pl, pr)), std::memory_order_relaxed);
            viewPeak.store (juce::jmax (viewPeak.load (std::memory_order_relaxed), juce::jmax (pl, pr)), std::memory_order_relaxed);
            rmsL.store ((float) std::sqrt (sl / n), std::memory_order_relaxed);
            rmsR.store ((float) std::sqrt (sr / n), std::memory_order_relaxed);
        }
        std::pair<float, float> takePeaks() noexcept
        {
            return { peakL.exchange (0.0f, std::memory_order_relaxed), peakR.exchange (0.0f, std::memory_order_relaxed) };
        }
    };

    //==========================================================================
    // The base every KORD plugin derives from. It owns the parameters (with input/output trim and
    // mix added for you when asked), saves and restores state, measures levels before and after,
    // and feeds the analyzers. Subclasses fill in addParameters(), prepare() and process().
    class KordProcessor : public juce::AudioPluginInstance
    {
    public:
        struct Options
        {
            bool inputTrim = true, outputTrim = true, mix = false;
            float mixDefault = 100.0f;   // reverbs and delays start lower
            bool sidechain = false;      // a second (sidechain) stereo input, for compressors
            bool isInstrument = false;   // MIDI-driven virtual instrument (synth, sampler, etc.)
        };

        using Layout = juce::AudioProcessorValueTreeState::ParameterLayout;

        KordProcessor (juce::String pluginName, Options);
        ~KordProcessor() override = default;

        // Called by the format right after construction, so subclasses can add their parameters.
        void build();

        juce::AudioProcessorValueTreeState& params()   { return *apvts; }
        float value (const char* id) const             { return apvts->getRawParameterValue (id)->load (std::memory_order_relaxed); }
        juce::RangedAudioParameter* param (const char* id) const { return apvts->getParameter (id); }

        AnalyzerTap preTap, postTap;
        AnalyzerTap preTapL, preTapR, postTapL, postTapR;   // per channel, for stereo displays
        LevelPair inLevel, outLevel;
        std::atomic<float> gainReductionDb { 0.0f };   // compressors, limiters, de-essers: for the GR meter
        std::atomic<float> grGraphMax { 0.0f };        // the most GR since the graph last looked
        void reportGainReduction (float db) noexcept
        {
            gainReductionDb.store (db, std::memory_order_relaxed);
            grGraphMax.store (juce::jmax (grGraphMax.load (std::memory_order_relaxed), db), std::memory_order_relaxed);
        }

        // The plugin's look: a short tag line under the name, and its accent colour.
        virtual juce::String tagline() const              { return {}; }
        virtual float reading (const juce::String&) const { return 0.0f; }   // meters: a named value (tests, displays)
        virtual juce::Colour accent() const               { return juce::Colour (0xff59b8ff); }
        virtual juce::Array<std::pair<juce::String, std::function<void (KordProcessor&)>>> factoryPresets() { return {}; }

        // juce::AudioProcessor
        const juce::String getName() const override        { return name; }
        void prepareToPlay (double sampleRate, int blockSize) override;
        void releaseResources() override                    {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        bool isBusesLayoutSupported (const BusesLayout&) const override;
        double getTailLengthSeconds() const override        { return tailSeconds(); }
        bool acceptsMidi() const override                   { return options.isInstrument; }
        bool producesMidi() const override                  { return false; }
        bool isInstrumentPlugin() const noexcept            { return options.isInstrument; }

        // Lock-free live audition hooks for KORD instruments (safe to call from UI / Piano Roll).
        virtual void auditionNoteOn (int /*midiNote*/, float /*velocity*/ = 0.8f) noexcept {}
        virtual void auditionNoteOff (int /*midiNote*/) noexcept {}
        virtual void auditionAllOff() noexcept {}
        int getNumPrograms() override                       { return 1; }
        int getCurrentProgram() override                    { return 0; }
        void setCurrentProgram (int) override               {}
        const juce::String getProgramName (int) override    { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        void getStateInformation (juce::MemoryBlock&) override;
        void setStateInformation (const void*, int) override;
        bool hasEditor() const override                     { return true; }

        double getSampleRateSafe() const                    { return sr; }
        void fillInPluginDescription (juce::PluginDescription&) const override;
        juce::String pluginId;   // set by the registry: "ekualizer"

    protected:
        virtual void addParameters (Layout&) = 0;
        // The sidechain input during process(), when the plugin has one and it's fed (else nullptr).
        const float* sidechainL = nullptr;
        const float* sidechainR = nullptr;
        bool sidechainHasSignal = false;
        virtual void prepare (double sampleRate, int maxBlock, int channels) = 0;
        virtual void process (juce::AudioBuffer<float>&, int numSamples) = 0;   // in place, after the input trim
        virtual void processInstrument (juce::AudioBuffer<float>&, juce::MidiBuffer&) {}
        virtual double tailSeconds() const                  { return 0.0; }

        double sr = 48000.0;
        int maxBlock = 512;

    private:
        juce::String name;
        Options options;
        std::unique_ptr<juce::AudioProcessorValueTreeState> apvts;
        void processMain (juce::AudioBuffer<float>&, juce::MidiBuffer* midi = nullptr);
        juce::AudioBuffer<float> dry;
        juce::AudioBuffer<float> dryLine;   // the dry signal, delayed by the plugin's latency for Mix
        int dryWrite = 0;
        juce::SmoothedValue<float> inGain, outGain, mixAmt;
    };

    //==========================================================================
    // The list of stock plugins. Each one registers itself with a factory.
    struct PluginInfo
    {
        juce::String id;          // stable, never shown: "ekualizer"
        juce::String name;        // "KRD - Ekualizer"
        juce::String category;    // "EQ", "Dynamics", ...
        std::function<std::unique_ptr<KordProcessor>()> create;
        bool isInstrument = false;
    };

    const std::vector<PluginInfo>& allPlugins();
    juce::PluginDescription describe (const PluginInfo&);
    juce::Array<juce::PluginDescription> allDescriptions();

    // The in-app "KORD" plugin format. Add it to the engine's AudioPluginFormatManager.
    class KordFormat final : public juce::AudioPluginFormat
    {
    public:
        static constexpr const char* formatName = "KORD";
        juce::String getName() const override                         { return formatName; }
        void findAllTypesForFile (juce::OwnedArray<juce::PluginDescription>&, const juce::String& id) override;
        bool fileMightContainThisPluginType (const juce::String& id) override;
        juce::String getNameOfPluginFromIdentifier (const juce::String& id) override;
        bool pluginNeedsRescanning (const juce::PluginDescription&) override    { return false; }
        bool doesPluginStillExist (const juce::PluginDescription& d) override  { return fileMightContainThisPluginType (d.fileOrIdentifier); }
        bool canScanForPlugins() const override                       { return false; }
        bool isTrivialToScan() const override                         { return true; }
        juce::StringArray searchPathsForPlugins (const juce::FileSearchPath&, bool, bool) override;
        juce::FileSearchPath getDefaultLocationsToSearch() override   { return {}; }

    private:
        void createPluginInstance (const juce::PluginDescription&, double rate, int block, PluginCreationCallback) override;
        bool requiresUnblockedMessageThreadDuringCreation (const juce::PluginDescription&) const override { return false; }
    };

    // Wraps a KordProcessor as an AudioPluginInstance (what the format hands to the host).
    std::unique_ptr<juce::AudioPluginInstance> createInstance (const juce::String& id);
}
