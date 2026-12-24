#pragma once

#include "Common.h"

// Small offline audio helpers shared by the take and vocal tools (message thread or worker).
namespace mixchive::audiohelp
{
    inline double startOf (te::Clip& c) { return c.getPosition().getStart().inSeconds(); }
    inline double endOf (te::Clip& c)   { return c.getPosition().getEnd().inSeconds(); }

        // Mono (or stereo) audio a clip plays between two edit times, with its clip gain.
        inline bool readClip (te::Clip& clip, double from, double to, juce::AudioBuffer<float>& out, double& sampleRate)
        {
            auto* wave = dynamic_cast<te::WaveAudioClip*> (&clip);
            if (wave == nullptr) return false;
            from = juce::jmax (from, startOf (clip));
            to = juce::jmin (to, endOf (clip));
            if (to - from < 0.01) return false;

            juce::AudioFormatManager fm;
            fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (wave->getOriginalFile()));
            if (reader == nullptr) return false;

            sampleRate = reader->sampleRate;
            auto fileStart = clip.getPosition().getOffset().inSeconds() + (from - startOf (clip));
            auto n = (int) ((to - from) * sampleRate);
            out.setSize ((int) juce::jmax (1u, reader->numChannels), n);
            out.clear();
            reader->read (&out, 0, n, (juce::int64) (fileStart * sampleRate), true, true);
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (&clip))
                out.applyGain (juce::Decibels::decibelsToGain (ac->getGainDB()));
            return true;
        }

        inline juce::AudioBuffer<float> toMono (const juce::AudioBuffer<float>& b)
        {
            juce::AudioBuffer<float> m (1, b.getNumSamples());
            m.clear();
            for (int ch = 0; ch < b.getNumChannels(); ++ch)
                m.addFrom (0, 0, b, ch, 0, b.getNumSamples(), 1.0f / (float) b.getNumChannels());
            return m;
        }

        // RMS per 20 ms frame
        inline std::vector<float> frameRms (const juce::AudioBuffer<float>& mono, double sr, double frame = 0.02)
        {
            auto hop = juce::jmax (1, (int) (frame * sr));
            std::vector<float> r;
            for (int i = 0; i + hop <= mono.getNumSamples(); i += hop)
                r.push_back (mono.getRMSLevel (0, i, hop));
            return r;
        }

        inline float percentile (std::vector<float> v, float p)
        {
            if (v.empty()) return 0.0f;
            auto k = (size_t) juce::jlimit (0, (int) v.size() - 1, (int) (p * (float) (v.size() - 1)));
            std::nth_element (v.begin(), v.begin() + (long) k, v.end());
            return v[k];
        }
}
