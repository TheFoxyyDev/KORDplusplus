#include "PianoSynth.h"
#include <cmath>

namespace mixchive
{
    using namespace juce;

    const char* PianoSynthPlugin::xmlTypeName = "kordPianoSynth";

    PianoSynthPlugin::PianoSynthPlugin (te::PluginCreationInfo info) : te::Plugin (info) {}

    PianoSynthPlugin::~PianoSynthPlugin()
    {
        notifyListenersOfDeletion();
    }

    void PianoSynthPlugin::initialise (const te::PluginInitialisationInfo& info)
    {
        sampleRate = info.sampleRate > 0.0 ? info.sampleRate : 48000.0;
        for (auto& v : voices) v = {};
    }

    void PianoSynthPlugin::pushAudition (AuditionEvent ev) noexcept
    {
        auto scope = auditionFifo.write (1);
        if (scope.blockSize1 > 0)
            auditionBuffer[(size_t) scope.startIndex1] = ev;
    }

    void PianoSynthPlugin::auditionNoteOn (int midiNote, float velocity) noexcept
    {
        pushAudition ({ AuditionEvent::Kind::noteOn, jlimit (0, 127, midiNote), jlimit (0.05f, 1.0f, velocity) });
    }

    void PianoSynthPlugin::auditionNoteOff (int midiNote) noexcept
    {
        pushAudition ({ AuditionEvent::Kind::noteOff, jlimit (0, 127, midiNote), 0.0f });
    }

    void PianoSynthPlugin::auditionAllOff() noexcept
    {
        pushAudition ({ AuditionEvent::Kind::allOff, 0, 0.0f });
    }

    void PianoSynthPlugin::drainAudition() noexcept
    {
        auto scope = auditionFifo.read (auditionFifo.getNumReady());
        auto handle = [this] (const AuditionEvent& ev)
        {
            switch (ev.kind)
            {
                case AuditionEvent::Kind::noteOn:  startVoice (ev.note, ev.velocity, true); break;
                case AuditionEvent::Kind::noteOff: releaseVoice (ev.note, true); break;
                case AuditionEvent::Kind::allOff:  stopAllVoices (false); break;
            }
        };
        for (int i = 0; i < scope.blockSize1; ++i) handle (auditionBuffer[(size_t) (scope.startIndex1 + i)]);
        for (int i = 0; i < scope.blockSize2; ++i) handle (auditionBuffer[(size_t) (scope.startIndex2 + i)]);
    }

    void PianoSynthPlugin::startVoice (int note, float velocity, bool fromAudition) noexcept
    {
        // Re-trigger same note cleanly if already sounding, otherwise pick a free or oldest voice.
        Voice* chosen = nullptr;
        for (auto& v : voices)
            if (v.active && v.note == note && v.fromAudition == fromAudition) { chosen = &v; break; }

        if (chosen == nullptr)
        {
            for (auto& v : voices)
                if (! v.active) { chosen = &v; break; }
        }
        if (chosen == nullptr)
        {
            chosen = &voices[0];
            for (auto& v : voices)
                if (v.age < chosen->age) chosen = &v;
        }

        const double freq = 440.0 * std::pow (2.0, ((double) note - 69.0) / 12.0);
        // Subtle piano-style stereo spread: low notes slightly left, high notes slightly right.
        const float pan = jlimit (-0.35f, 0.35f, ((float) note - 60.0f) / 72.0f);
        const float angle = (pan * 0.5f + 0.5f) * MathConstants<float>::halfPi;

        chosen->active = true;
        chosen->releasing = false;
        chosen->fromAudition = fromAudition;
        chosen->note = note;
        chosen->age = ++voiceCounter;
        chosen->phase = 0.0;
        chosen->phaseInc = MathConstants<double>::twoPi * freq / sampleRate;
        chosen->velocity = jlimit (0.05f, 1.0f, velocity);
        chosen->env = 0.0f;
        chosen->tineEnv = 1.0f;
        chosen->panL = std::cos (angle);
        chosen->panR = std::sin (angle);
    }

    void PianoSynthPlugin::releaseVoice (int note, bool fromAudition) noexcept
    {
        for (auto& v : voices)
            if (v.active && ! v.releasing && v.note == note && v.fromAudition == fromAudition)
                v.releasing = true;
    }

    void PianoSynthPlugin::stopAllVoices (bool onlyNonAudition) noexcept
    {
        for (auto& v : voices)
            if (v.active && (! onlyNonAudition || ! v.fromAudition))
                v.releasing = true;
    }

    void PianoSynthPlugin::renderSlice (AudioBuffer<float>& dest, int startSample, int numSamples) noexcept
    {
        if (numSamples <= 0) return;

        bool anyActive = false;
        for (auto& v : voices)
            if (v.active) { anyActive = true; break; }
        if (! anyActive) return;

        const int numCh = dest.getNumChannels();
        if (numCh <= 0) return;

        auto* outL = dest.getWritePointer (0) + startSample;
        auto* outR = numCh > 1 ? dest.getWritePointer (1) + startSample : nullptr;

        const float attackStep = 1.0f / (float) jmax (1.0, sampleRate * 0.004);
        const float decayCoeff = (float) std::exp (-1.0 / (sampleRate * 1.4));
        const float tineDecay  = (float) std::exp (-1.0 / (sampleRate * 0.14));
        const float relCoeff   = (float) std::exp (-1.0 / (sampleRate * 0.16));

        for (int i = 0; i < numSamples; ++i)
        {
            float sumL = 0.0f, sumR = 0.0f;
            for (auto& v : voices)
            {
                if (! v.active) continue;

                if (! v.releasing)
                {
                    if (v.env < 1.0f) v.env = jmin (1.0f, v.env + attackStep);
                    v.tineEnv *= tineDecay;
                    // Gentle natural sustain decay like an electric piano
                    v.velocity *= (0.9999f + 0.0001f * decayCoeff);
                }
                else
                {
                    v.env *= relCoeff;
                    v.tineEnv *= relCoeff;
                    if (v.env < 1.0e-4f) { v.active = false; continue; }
                }

                // Warm electric-piano tone: fundamental + subtle 2nd & 3rd overtone + soft tine ping
                const double p = v.phase;
                const float h1 = (float) std::sin (p);
                const float h2 = (float) std::sin (2.0 * p) * (0.18f + 0.22f * v.tineEnv) * v.velocity;
                const float h3 = (float) std::sin (3.0 * p) * (0.06f + 0.14f * v.tineEnv) * v.velocity;
                const float s = (h1 + h2 + h3) * v.env * v.velocity * 0.24f;

                sumL += s * v.panL;
                sumR += s * v.panR;

                v.phase += v.phaseInc;
                if (v.phase >= MathConstants<double>::twoPi)
                    v.phase -= MathConstants<double>::twoPi;
            }

            // Gentle soft saturation to prevent polyphonic clipping
            outL[i] += std::tanh (sumL);
            if (outR != nullptr) outR[i] += std::tanh (sumR);
        }
    }

    void PianoSynthPlugin::applyToBuffer (const te::PluginRenderContext& fc)
    {
        if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0)
            return;

        drainAudition();

        if (fc.bufferForMidiMessages == nullptr)
        {
            renderSlice (*fc.destBuffer, fc.bufferStartSample, fc.bufferNumSamples);
            return;
        }

        if (fc.bufferForMidiMessages->isAllNotesOff)
            stopAllVoices (true);

        int cursor = 0;
        const int total = fc.bufferNumSamples;

        for (auto& m : *fc.bufferForMidiMessages)
        {
            const int at = jlimit (cursor, total, roundToInt (m.getTimeStamp() * sampleRate));
            if (at > cursor)
            {
                renderSlice (*fc.destBuffer, fc.bufferStartSample + cursor, at - cursor);
                cursor = at;
            }

            if (m.isNoteOn())
                startVoice (m.getNoteNumber(), m.getFloatVelocity(), false);
            else if (m.isNoteOff())
                releaseVoice (m.getNoteNumber(), false);
            else if (m.isAllNotesOff() || m.isAllSoundOff())
                stopAllVoices (true);
        }

        if (cursor < total)
            renderSlice (*fc.destBuffer, fc.bufferStartSample + cursor, total - cursor);
    }
}
