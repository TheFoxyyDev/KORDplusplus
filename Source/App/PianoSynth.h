#pragma once

#include "Common.h"
#include <array>
#include <atomic>

namespace mixchive
{
    // Lightweight built-in polyphonic preview synth (warm electric-piano tone) used by tracks
    // with MIDI clips so the Piano Roll makes sound immediately on playback, bounce and live
    // key audition — even without third-party VST3 instruments installed.
    //
    // Audio thread: zero heap allocations, zero locks (uses a lock-free FIFO for live audition).
    class PianoSynthPlugin : public te::Plugin
    {
    public:
        explicit PianoSynthPlugin (te::PluginCreationInfo);
        ~PianoSynthPlugin() override;

        static const char* getPluginName()                  { return "KORD Piano Preview"; }
        static const char* xmlTypeName;

        juce::String getName() const override               { return "KORD Keys"; }
        juce::String getPluginType() override               { return xmlTypeName; }
        juce::String getShortName (int) override            { return "Keys"; }
        juce::String getSelectableDescription() override    { return "KORD Keys"; }
        bool canBeAddedToClip() override                    { return false; }
        bool canBeAddedToRack() override                    { return false; }
        bool needsConstantBufferSize() override             { return false; }

        bool isSynth() override                             { return true; }
        bool takesMidiInput() override                      { return true; }
        bool takesAudioInput() override                     { return true; }
        bool producesAudioWhenNoAudioInput() override       { return true; }
        bool noTail() override                              { return false; }
        double getTailLength() const override               { return 0.6; }

        void initialise (const te::PluginInitialisationInfo&) override;
        void deinitialise() override                        {}
        int getNumOutputChannelsGivenInputs (int) override  { return 2; }
        void applyToBuffer (const te::PluginRenderContext&) override;

        // Safe to call from the UI thread to audition keys in the Piano Roll.
        void auditionNoteOn (int midiNote, float velocity = 0.8f) noexcept;
        void auditionNoteOff (int midiNote) noexcept;
        void auditionAllOff() noexcept;

    private:
        struct Voice
        {
            bool active = false;
            bool releasing = false;
            bool fromAudition = false;
            int note = 0;
            uint64_t age = 0;
            double phase = 0.0;
            double phaseInc = 0.0;
            float velocity = 0.0f;
            float env = 0.0f;
            float tineEnv = 0.0f;
            float panL = 0.707f, panR = 0.707f;
        };

        struct AuditionEvent
        {
            enum class Kind : uint8_t { noteOn, noteOff, allOff } kind = Kind::allOff;
            int note = 0;
            float velocity = 0.0f;
        };

        static constexpr int maxVoices = 16;
        static constexpr int fifoCapacity = 64;

        void startVoice (int note, float velocity, bool fromAudition) noexcept;
        void releaseVoice (int note, bool fromAudition) noexcept;
        void stopAllVoices (bool onlyNonAudition) noexcept;
        void pushAudition (AuditionEvent) noexcept;
        void drainAudition() noexcept;
        void renderSlice (juce::AudioBuffer<float>& dest, int startSample, int numSamples) noexcept;

        std::array<Voice, maxVoices> voices {};
        uint64_t voiceCounter = 0;
        double sampleRate = 48000.0;

        juce::AbstractFifo auditionFifo { fifoCapacity };
        std::array<AuditionEvent, fifoCapacity> auditionBuffer {};

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PianoSynthPlugin)
    };
}
