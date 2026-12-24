#include "GainStage.h"

namespace mixchive
{
    using namespace juce;

    const char* GainStagePlugin::xmlTypeName = "mixchiveTrim";
    const Identifier GainStagePlugin::ownerProp ("mixchiveOwner");
    const Identifier GainStagePlugin::roleProp ("mixchiveRole");

    GainStagePlugin::GainStagePlugin (te::PluginCreationInfo info) : te::Plugin (info)
    {
        gainDbValue.referTo (state, "gainDb", getUndoManager(), 0.0f);
        gainDb = addParam ("trim", "Trim", { -24.0f, 24.0f },
                           [] (float v)             { return (v > 0 ? "+" : "") + String (v, 1) + " dB"; },
                           [] (const String& s)     { return s.getFloatValue(); });
        gainDb->attachToCurrentValue (gainDbValue);
    }

    GainStagePlugin::~GainStagePlugin()
    {
        notifyListenersOfDeletion();
        gainDb->detachFromCurrentValue();
    }

    const Identifier GainStagePlugin::learnedGainProp ("mixchiveLearnedGainDb");

    void GainStagePlugin::initialise (const te::PluginInitialisationInfo& info)
    {
        sampleRate = info.sampleRate > 0 ? info.sampleRate : 48000.0;
        lastGain = Decibels::decibelsToGain (gainDb->getCurrentValue()) * (isInputStage() ? 1.0f : compensation.load());
    }

    void GainStagePlugin::measure (const AudioBuffer<float>& buffer, int start, int num, int channels)
    {
        if (! learning.load (std::memory_order_relaxed) || channels <= 0)
            return;
        double sum = 0;
        for (int ch = 0; ch < channels; ++ch)
        {
            auto rms = (double) buffer.getRMSLevel (ch, start, num);
            sum += rms * rms;
        }
        // ~10 s moving average. Silence pulls both stages of an insert down together, so their ratio holds.
        auto k = std::exp (-(double) num / (sampleRate * 10.0));
        power.store (power.load (std::memory_order_relaxed) * k + (sum / channels) * (1.0 - k), std::memory_order_relaxed);
    }

    void GainStagePlugin::applyToBuffer (const te::PluginRenderContext& fc)
    {
        if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0)
            return;

        auto& buffer = *fc.destBuffer;
        auto input = isInputStage();
        auto target = Decibels::decibelsToGain (gainDb->getCurrentValue()) * (input ? 1.0f : compensation.load (std::memory_order_relaxed));
        auto numChannels = jmin (2, buffer.getNumChannels());

        if (! input) measure (buffer, fc.bufferStartSample, fc.bufferNumSamples, numChannels);   // what the plugin put out

        for (int ch = 0; ch < numChannels; ++ch)
            buffer.applyGainRamp (ch, fc.bufferStartSample, fc.bufferNumSamples, lastGain, target);
        lastGain = target;

        if (input) measure (buffer, fc.bufferStartSample, fc.bufferNumSamples, numChannels);     // what goes into the plugin

        // Clip check on the trimmed signal
        if (! clipped.load (std::memory_order_relaxed))
            for (int ch = 0; ch < numChannels; ++ch)
                if (buffer.getMagnitude (ch, fc.bufferStartSample, fc.bufferNumSamples) >= 0.999f)
                {
                    clipped.store (true, std::memory_order_relaxed);
                    break;
                }
    }
}
