#pragma once

#include "Common.h"
#include "Loudness.h"

namespace mixchive
{
    // A reference song loaded for A/B, resampled to the session's rate and analysed.
    struct ReferenceAudio
    {
        juce::File file;
        juce::AudioBuffer<float> audio;
        double sampleRate = 48000.0;
        loudness::FileReport report;
    };

    // The last thing on the master, after the master fader (Mixchive's engine patch runs it there):
    //  - loudness meter (momentary, short-term, integrated LUFS), true peak and a clip counter
    //  - an optional true-peak safety limiter, so nothing you hear or bounce can clip
    //  - reference A/B: while you listen to the reference, it replaces the mix (never in a bounce)
    // Hidden from the insert list; one per session, created by SessionController.
    class MasterGuardPlugin : public te::Plugin
    {
    public:
        MasterGuardPlugin (te::PluginCreationInfo);
        ~MasterGuardPlugin() override;

        static const char* getPluginName()                  { return "Mixchive Master Guard"; }
        static const char* xmlTypeName;

        juce::String getName() const override               { return "Master Guard"; }
        juce::String getPluginType() override               { return xmlTypeName; }
        juce::String getShortName (int) override            { return "Guard"; }
        juce::String getSelectableDescription() override    { return getPluginName(); }
        bool canBeAddedToClip() override                    { return false; }
        bool canBeAddedToRack() override                    { return false; }
        bool needsConstantBufferSize() override             { return false; }
        int getNumOutputChannelsGivenInputs (int n) override { return juce::jmin (n, 2); }
        double getLatencySeconds() override;

        void initialise (const te::PluginInitialisationInfo&) override;
        void deinitialise() override {}
        void applyToBuffer (const te::PluginRenderContext&) override;

        //== Safety limiter (saved with the session) ===========================
        juce::CachedValue<bool> limiterOn;
        juce::CachedValue<float> ceilingDb;      // -1 dBTP by default (what Spotify and Apple ask for)
        float limiterReductionDb() const         { return limiter.reductionDb(); }
        int oversCaught() const                  { return caught.load (std::memory_order_relaxed); }   // overs the limiter stopped

        //== Meters ============================================================
        const loudness::Meter& meter() const     { return *loudnessMeter; }
        void resetMeters();                      // message thread; applied on the next audio block

        //== Reference A/B =====================================================
        juce::CachedValue<juce::String> referencePath;
        juce::CachedValue<bool> matchReferenceLoudness;
        void setReference (std::shared_ptr<ReferenceAudio>);
        std::shared_ptr<ReferenceAudio> getReference() const;
        void setListeningToReference (bool on)   { listeningToReference.store (on); }
        bool isListeningToReference() const      { return listeningToReference.load(); }
        void setReferenceGainDb (float db)       { referenceGain.store (juce::Decibels::decibelsToGain (db)); }

        //== Listening level (booth remote): what you hear, never what's bounced ==
        void setListenLevelDb (float db)         { listenGain.store (juce::Decibels::decibelsToGain (juce::jlimit (-60.0f, 6.0f, db))); listenDb.store (db); }
        float listenLevelDb() const              { return listenDb.load(); }

        //== Live tap (Psychoacoustic Zoom on the master) ======================
        // While active, what the master puts out during playback is copied into a lock-free queue
        // with its song position. Message thread: readTap() drains it.
        void setTapActive (bool on)              { tapActive.store (on, std::memory_order_relaxed); }
        double getSampleRate() const             { return rate; }
        void readTap (const std::function<void (double songSeconds, const float* l, const float* r, int n)>&);

    private:
        struct TapBlock { double time; int num; };
        std::atomic<bool> tapActive { false };
        std::atomic<float> listenGain { 1.0f }, listenDb { 0.0f };
        static constexpr int tapCapacity = 48000 * 8, tapBlockCapacity = 8192;
        std::vector<float> tapL, tapR, readL, readR;
        std::vector<TapBlock> tapBlocks;
        juce::AbstractFifo tapAudioFifo { tapCapacity }, tapBlockFifo { tapBlockCapacity };
        void writeTap (const float* l, const float* r, int n, double time);
        double rate = 48000.0;
        std::unique_ptr<loudness::Meter> loudnessMeter;
        loudness::Limiter limiter;
        std::atomic<bool> resetPending { false }, listeningToReference { false };
        std::atomic<float> referenceGain { 1.0f };
        std::atomic<int> caught { 0 };
        bool wasOver = false;

        juce::SpinLock referenceLock;
        std::shared_ptr<ReferenceAudio> reference;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MasterGuardPlugin)
    };

    // Loads, resamples and analyses a reference song (call on a background thread).
    std::shared_ptr<ReferenceAudio> loadReference (const juce::File&, double sampleRate, juce::String& error);
}
