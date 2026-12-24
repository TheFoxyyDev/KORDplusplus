#pragma once

#include "SessionController.h"

namespace mixchive
{
    // A hidden measuring point: passes the audio through untouched and keeps a running level of it
    // in the voice's range (300 Hz - 4.5 kHz, where a vocal is heard against a beat). KORD puts one
    // after the fader of the lead vocal bus and one on the master (before the master fader), and
    // compares the two: the vocal against everything else.
    class VocalSensePlugin : public te::Plugin
    {
    public:
        VocalSensePlugin (te::PluginCreationInfo);
        ~VocalSensePlugin() override;

        static const char* getPluginName()                  { return "KORD Vocal Sense"; }
        static const char* xmlTypeName;

        juce::String getName() const override               { return "Vocal Sense"; }
        juce::String getPluginType() override               { return xmlTypeName; }
        juce::String getShortName (int) override            { return "Sense"; }
        juce::String getSelectableDescription() override    { return getPluginName(); }
        bool canBeAddedToClip() override                    { return false; }
        bool canBeAddedToRack() override                    { return false; }
        bool needsConstantBufferSize() override             { return false; }
        int getNumOutputChannelsGivenInputs (int n) override { return n; }

        void initialise (const te::PluginInitialisationInfo&) override;
        void deinitialise() override {}
        void applyToBuffer (const te::PluginRenderContext&) override;

        float meanSquare() const        { return level.load (std::memory_order_relaxed); }   // in the voice band, ~0.4 s
        juce::String role() const       { return state["role"].toString(); }                // "lead" or "mix"

    private:
        struct Biquad
        {
            float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
            float process (float x) { auto y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
        };
        void design (double rate);
        std::array<Biquad, 4> high, low;   // two stages per channel (4th order), so a loud 808 doesn't leak in
        double sampleRate = 48000.0;
        float smoothing = 0.999f, running = 0.0f;
        std::atomic<float> level { 0.0f };
    };
}
