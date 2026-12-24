#pragma once

#include "Common.h"

namespace mixchive
{
    // A tiny built-in plugin Mixchive places before and after every insert:
    // input/output trim (-24..+24 dB) plus a clip indicator. Hidden from the
    // insert list; it belongs to the insert whose item ID it carries.
    //
    // Audio thread: one gain ramp and a peak scan per block. No allocation, no locks.
    class GainStagePlugin : public te::Plugin
    {
    public:
        GainStagePlugin (te::PluginCreationInfo);
        ~GainStagePlugin() override;

        static const char* getPluginName()                  { return "Mixchive Trim"; }
        static const char* xmlTypeName;
        static const juce::Identifier ownerProp, roleProp;   // role: "in" or "out"

        juce::String getName() const override               { return "Trim"; }
        juce::String getPluginType() override               { return xmlTypeName; }
        juce::String getShortName (int) override            { return "Trim"; }
        juce::String getSelectableDescription() override    { return "Mixchive Trim"; }
        bool canBeAddedToClip() override                    { return false; }
        bool canBeAddedToRack() override                    { return false; }
        bool needsConstantBufferSize() override             { return false; }

        void initialise (const te::PluginInitialisationInfo&) override;
        void deinitialise() override                        {}
        int getNumOutputChannelsGivenInputs (int n) override { return juce::jmin (n, 2); }
        void applyToBuffer (const te::PluginRenderContext&) override;

        uint64_t getOwner() const     { return (uint64_t) (juce::int64) state[ownerProp]; }
        bool isInputStage() const     { return state[roleProp].toString() == "in"; }

        float getGainDb() const       { return gainDb->getCurrentValue(); }
        void setGainDb (float db)     { gainDb->setParameter (juce::jlimit (-24.0f, 24.0f, db), juce::sendNotification); }

        // Clip indicator: set by the audio thread when a sample reaches 0 dBFS, cleared by the UI.
        bool hasClipped() const       { return clipped.load (std::memory_order_relaxed); }
        void resetClip()              { clipped.store (false, std::memory_order_relaxed); }

        juce::CachedValue<float> gainDbValue;
        te::AutomatableParameter::Ptr gainDb;

        // Level learning: the long-term average power on the plugin's side of this stage (after
        // the input trim, before the output trim). An insert's out/in ratio is how much that insert
        // changes the level, so Tracking Mode can make up for it when it bypasses the insert.
        double getAveragePower() const           { return power.load (std::memory_order_relaxed); }
        void setLearning (bool on)               { learning.store (on, std::memory_order_relaxed); }
        void setCompensationDb (float db)        { compensation.store (juce::Decibels::decibelsToGain (db), std::memory_order_relaxed); }
        float getCompensationDb() const          { return juce::Decibels::gainToDecibels (compensation.load (std::memory_order_relaxed)); }
        void resetLearning()                     { power.store (0.0, std::memory_order_relaxed); }
        static const juce::Identifier learnedGainProp;   // on the output stage: last measured insert gain (dB)

    private:
        float lastGain = 1.0f;
        double sampleRate = 48000.0;
        std::atomic<double> power { 0.0 };
        std::atomic<bool> learning { true };
        std::atomic<float> compensation { 1.0f };
        void measure (const juce::AudioBuffer<float>&, int start, int num, int channels);
        std::atomic<bool> clipped { false };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GainStagePlugin)
    };
}
