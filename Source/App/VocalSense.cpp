#include "VocalSense.h"

namespace mixchive
{
    using namespace juce;

    const char* VocalSensePlugin::xmlTypeName = "mixchiveVocalSense";

    VocalSensePlugin::VocalSensePlugin (te::PluginCreationInfo info) : te::Plugin (info)
    {
        design (sampleRate);
    }

    VocalSensePlugin::~VocalSensePlugin()
    {
        notifyListenersOfDeletion();
    }

    void VocalSensePlugin::design (double rate)
    {
        sampleRate = rate > 0 ? rate : 48000.0;
        // 4th-order high-pass at 300 Hz and low-pass at 4.5 kHz: two 2nd-order Butterworth stages each (RBJ cookbook)
        auto make = [this] (double f, bool highPass)
        {
            auto w = MathConstants<double>::twoPi * f / sampleRate;
            auto cosw = std::cos (w), alpha = std::sin (w) / (2.0 * 0.7071);
            auto a0 = 1.0 + alpha;
            Biquad q;
            if (highPass) { q.b0 = (float) ((1 + cosw) / 2 / a0); q.b1 = (float) (-(1 + cosw) / a0); q.b2 = q.b0; }
            else          { q.b0 = (float) ((1 - cosw) / 2 / a0); q.b1 = (float) ((1 - cosw) / a0);  q.b2 = q.b0; }
            q.a1 = (float) (-2 * cosw / a0);
            q.a2 = (float) ((1 - alpha) / a0);
            return q;
        };
        for (auto& h : high) h = make (300.0, true);
        for (auto& l : low)  l = make (4500.0, false);
        smoothing = (float) std::exp (-1.0 / (0.4 * sampleRate));
    }

    void VocalSensePlugin::initialise (const te::PluginInitialisationInfo& info)
    {
        if (info.sampleRate > 0 && std::abs (info.sampleRate - sampleRate) > 0.5)
            design (info.sampleRate);
    }

    void VocalSensePlugin::applyToBuffer (const te::PluginRenderContext& fc)
    {
        if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0 || fc.isRendering)
            return;
        auto& buffer = *fc.destBuffer;
        auto chans = jmin (2, buffer.getNumChannels());
        if (chans == 0) return;
        auto n = fc.bufferNumSamples;

        const float* src[2] { buffer.getReadPointer (0, fc.bufferStartSample),
                              buffer.getReadPointer (chans - 1, fc.bufferStartSample) };
        auto r = running;
        for (int i = 0; i < n; ++i)
        {
            float e = 0;
            for (int c = 0; c < chans; ++c)
            {
                auto y = low[(size_t) c * 2 + 1].process (low[(size_t) c * 2].process (
                             high[(size_t) c * 2 + 1].process (high[(size_t) c * 2].process (src[c][i]))));
                e += y * y;
            }
            r = smoothing * r + (1.0f - smoothing) * e;   // channels add, like loudness
        }
        if (! std::isfinite (r)) { r = 0; for (auto& b : high) b.z1 = b.z2 = 0; for (auto& b : low) b.z1 = b.z2 = 0; }
        running = r;
        level.store (fc.isPlaying ? r : r * 0.5f, std::memory_order_relaxed);
    }

    //==========================================================================
    // Where the lead vocal is: a bus with LEAD in its name; else tracks called Main Vocal / Lead, each measured
    // at the outermost bus that holds only lead vocals (a "MAIN BUS" with Main Vocal 1 and 2), so that bus's
    // fader and plugins count too.
    static bool isLeadName (const String& name)
    {
        auto n = name.toLowerCase();
        return n.contains ("lead") || n.contains ("main vocal") || n.contains ("main vox") || n.contains ("lead vox");
    }

    Array<te::Track*> SessionController::leadVocalSources()
    {
        Array<te::Track*> result;
        if (edit == nullptr) return result;
        for (auto* bus : getBuses())
            if (isLeadName (bus->getName()) && bus->isSubmixFolder())
                result.add (bus);
        if (! result.isEmpty()) return result;
        for (auto* t : getTracks())
        {
            if (dynamic_cast<te::AudioTrack*> (t) == nullptr || ! isLeadName (t->getName())) continue;
            te::Track* at = t;
            for (auto* p = t->getParentFolderTrack(); p != nullptr && p->isSubmixFolder(); p = p->getParentFolderTrack())
            {
                auto kids = p->getAllAudioSubTracks (true);
                auto onlyLead = ! kids.isEmpty() && std::all_of (kids.begin(), kids.end(), [] (te::AudioTrack* k) { return isLeadName (k->getName()); });
                if (! onlyLead) break;
                at = p;
            }
            result.addIfNotAlreadyThere (at);
        }
        return result;
    }

    void SessionController::ensureVocalSense()
    {
        if (edit == nullptr) return;
        auto sources = leadVocalSources();

        // Inserted straight into the session's state, outside undo: it's a meter, not an edit.
        auto addTo = [this] (te::PluginList& list, const String& role, int index)
        {
            // A ready-made state with "enabled" already set: otherwise Tracktion's plugin constructor
            // sets it through the session's undo history, leaving an invisible step for Cmd+Z.
            juce::ValueTree v (te::IDs::PLUGIN);
            v.setProperty (te::IDs::type, VocalSensePlugin::xmlTypeName, nullptr);
            v.setProperty (te::IDs::enabled, true, nullptr);
            auto p = edit->getPluginCache().createNewPlugin (v);
            if (p == nullptr) return;
            p->state.setProperty ("role", role, nullptr);
            list.state.addChild (p->state, index, nullptr);
        };
        auto senseIn = [] (te::PluginList& list) -> VocalSensePlugin*
        {
            for (auto p : list.getPlugins())
                if (auto* s = dynamic_cast<VocalSensePlugin*> (p)) return s;
            return nullptr;
        };

        // Lead sources: right before the track's level meter (after its fader).
        for (auto* t : getMixerTracks())
        {
            auto& list = pluginListFor (t);
            auto* has = senseIn (list);
            auto wanted = sources.contains (t);
            if (has != nullptr && ! wanted)
                list.state.removeChild (has->state, nullptr);
            else if (has == nullptr && wanted)
            {
                auto meters = list.getPluginsOfType<te::LevelMeterPlugin>();
                auto at = meters.isEmpty() ? -1 : list.state.indexOf (meters.getFirst()->state);
                addTo (list, "lead", at);
            }
        }

        // The mix: on the master, after its inserts and before the master fader.
        auto& master = edit->getMasterPluginList();
        if (senseIn (master) == nullptr)
        {
            int at = -1;
            for (auto p : master.getPlugins())
                if (p->state.getProperty ("mixchivePostFader", false) || dynamic_cast<te::LevelMeterPlugin*> (p) != nullptr)
                { at = master.state.indexOf (p->state); break; }
            addTo (master, "mix", at);
        }
    }

    SessionController::VocalReading SessionController::readVocalSense()
    {
        VocalReading r;
        if (edit == nullptr) return r;
        double vocal = 0, mix = 0;
        bool haveMix = false;
        for (auto* t : leadVocalSources())
        {
            // Buses further down the line (one that also holds other tracks): their faders and mutes
            // change how loud the vocal ends up in the mix, so they count.
            double gain = t->isMuted (true) ? 0.0 : 1.0;
            for (auto* p = t->getParentFolderTrack(); p != nullptr; p = p->getParentFolderTrack())
                if (p->isSubmixFolder())
                    if (auto* v = volumeFor (p))
                        gain *= std::pow (Decibels::decibelsToGain ((double) v->getVolumeDb()), 2.0);
            for (auto p : pluginListFor (t).getPlugins())
                if (auto* s = dynamic_cast<VocalSensePlugin*> (p))
                { vocal += s->meanSquare() * gain; r.hasLead = true; }
            if (r.source.isEmpty()) r.source = t->getName();
        }
        for (auto p : edit->getMasterPluginList().getPlugins())
            if (auto* s = dynamic_cast<VocalSensePlugin*> (p))
            { mix = s->meanSquare(); haveMix = true; }
        if (! haveMix || ! r.hasLead) return r;

        auto rest = jmax (mix - vocal, mix * 0.02);   // the beat and everything else (energies add when unrelated)
        r.vocalDb = (float) Decibels::gainToDecibels (std::sqrt (vocal), -120.0);
        r.restDb  = (float) Decibels::gainToDecibels (std::sqrt (rest), -120.0);
        r.ratioDb = r.vocalDb - r.restDb;
        r.vocalPresent = r.vocalDb > -50.0f && vocal > mix * 0.01;
        r.valid = true;
        return r;
    }
}
