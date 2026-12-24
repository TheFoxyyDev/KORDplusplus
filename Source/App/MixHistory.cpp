// Mix Time Machine: read a version's mix from its file, describe what changed, put an earlier mix
// (or part of it) back, branches, and the low end of each version.
#include "SessionController.h"
#include "GainStage.h"
#include "MasterGuard.h"

namespace mixchive
{
    using namespace juce;

    namespace
    {
        bool isUserInsertType (const String& type)
        {
            return type != te::VolumeAndPanPlugin::xmlTypeName && type != te::LevelMeterPlugin::xmlTypeName
                && type != te::AuxSendPlugin::xmlTypeName && type != te::AuxReturnPlugin::xmlTypeName
                && type != GainStagePlugin::xmlTypeName && type != MasterGuardPlugin::xmlTypeName
                && type != te::FreezePointPlugin::xmlTypeName && type != "mixchiveVocalSense" && type.isNotEmpty();
        }

        int64 settingsHash (const ValueTree& plugin)
        {
            auto copy = plugin.createCopy();
            for (auto id : { "id", "windowX", "windowY", "windowLocked", "enabled", "remapOnTempoChange" })
                copy.removeProperty (id, nullptr);
            return copy.toXmlString().hashCode64();
        }

        float faderPosToDb (const var& v, float fallbackDb)
        {
            return v.isVoid() ? fallbackDb : te::volumeFaderPositionToDB ((float) v);
        }

        // One channel's mix from its list of PLUGIN children (track or master).
        void readPlugins (const ValueTree& list, SessionController::MixChannel& ch, bool takeVolume)
        {
            std::map<String, std::pair<float, float>> trims;   // owner id -> in, out
            for (auto p : list)
            {
                if (! p.hasType (te::IDs::PLUGIN)) continue;
                auto type = p[te::IDs::type].toString();
                if (type == GainStagePlugin::xmlTypeName)
                {
                    auto& t = trims[p[GainStagePlugin::ownerProp].toString()];
                    (p[GainStagePlugin::roleProp].toString() == "in" ? t.first : t.second) = (float) p.getProperty ("gainDb", 0.0f);
                }
            }

            bool volumeTaken = ! takeVolume;
            for (auto p : list)
            {
                if (! p.hasType (te::IDs::PLUGIN)) continue;
                auto type = p[te::IDs::type].toString();
                if (type == te::VolumeAndPanPlugin::xmlTypeName && ! volumeTaken)
                {
                    volumeTaken = true;
                    ch.volumeDb = faderPosToDb (p[te::IDs::volume], 0.0f);
                    ch.pan = (float) p.getProperty (te::IDs::pan, 0.0f);
                }
                else if (type == te::AuxSendPlugin::xmlTypeName)
                {
                    ch.sends[(int) p.getProperty (te::IDs::busNum, 0)] = faderPosToDb (p[te::IDs::auxSendSliderPos], 0.0f);
                }
                else if (isUserInsertType (type))
                {
                    SessionController::MixInsert in;
                    in.id = p[te::IDs::id].toString();
                    in.type = type;
                    in.name = p.getProperty (te::IDs::name).toString();
                    if (in.name.isEmpty())   // built-in plugins don't store a name: "reverb" -> "Reverb"
                        in.name = type.substring (0, 1).toUpperCase() + type.substring (1);
                    in.enabled = (bool) p.getProperty (te::IDs::enabled, true) || (int) p.getProperty ("mixchiveTrackingBypass", 0) > 0;
                    in.hash = settingsHash (p);
                    in.state = p;
                    if (auto it = trims.find (in.id); it != trims.end())
                    {
                        in.inTrim = it->second.first;
                        in.outTrim = it->second.second;
                    }
                    ch.inserts.push_back (in);
                }
            }
        }

        void readTracks (const ValueTree& parent, SessionController::MixState& out)
        {
            for (auto t : parent)
            {
                if (t.hasType (te::IDs::TRACK) || t.hasType (te::IDs::FOLDERTRACK))
                {
                    SessionController::MixChannel ch;
                    ch.id = t[te::IDs::id].toString();
                    ch.name = t[te::IDs::name].toString();
                    ch.mute = (bool) t.getProperty (te::IDs::mute, false);
                    ch.solo = (bool) t.getProperty (te::IDs::solo, false);
                    readPlugins (t, ch, true);
                    out.push_back (ch);
                }
                if (t.hasType (te::IDs::FOLDERTRACK))
                    readTracks (t, out);
            }
        }

        String dbText (float db)   { return (db > 0.05f ? "+" : "") + String (db, 1) + " dB"; }
        String panText (float p)
        {
            auto v = roundToInt (p * 100.0f);
            return v == 0 ? String ("C") : String (std::abs (v)) + (v < 0 ? "L" : "R");
        }
    }

    //==========================================================================
    SessionController::MixState SessionController::readMix (const ValueTree& editState)
    {
        MixState out;
        MixChannel master;
        master.id = "master";
        master.name = "Master";
        readPlugins (editState.getChildWithName (te::IDs::MASTERVOLUME), master, true);
        readPlugins (editState.getChildWithName (te::IDs::MASTERPLUGINS), master, false);
        out.push_back (master);
        readTracks (editState, out);
        return out;
    }

    SessionController::MixState SessionController::readMix (const File& f)
    {
        if (auto xml = XmlDocument::parse (f))
            return readMix (ValueTree::fromXml (*xml));
        return {};
    }

    SessionController::MixState SessionController::currentMix()
    {
        edit->flushState();
        for (auto p : te::getAllPlugins (*edit, true))
            p->flushPluginStateToValueTree();
        return readMix (edit->state);
    }

    void SessionController::flushForWrite()
    {
        edit->flushState();
    }

    //==========================================================================
    StringArray SessionController::describeChanges (const MixState& from, const MixState& to, const StringArray& filter)
    {
        StringArray lines;
        auto find = [] (const MixState& m, const String& id) -> const MixChannel*
        {
            for (auto& c : m) if (c.id == id) return &c;
            return nullptr;
        };
        auto wanted = [&] (const String& id) { return filter.isEmpty() || filter.contains (id); };

        for (auto& b : to)
        {
            if (! wanted (b.id)) continue;
            auto* a = find (from, b.id);
            if (a == nullptr) { lines.add (b.name + ": track added"); continue; }

            StringArray what;
            if (std::abs (a->volumeDb - b.volumeDb) > 0.05f) what.add ("volume " + dbText (a->volumeDb) + " -> " + dbText (b.volumeDb));
            if (std::abs (a->pan - b.pan) > 0.005f)          what.add ("pan " + panText (a->pan) + " -> " + panText (b.pan));
            if (a->mute != b.mute)                           what.add (b.mute ? "muted" : "unmuted");
            if (a->solo != b.solo)                           what.add (b.solo ? "soloed" : "unsoloed");
            if (a->name != b.name)                           what.add ("renamed from " + a->name);

            for (auto& ib : b.inserts)
            {
                auto it = std::find_if (a->inserts.begin(), a->inserts.end(), [&] (const MixInsert& x) { return x.id == ib.id; });
                if (it == a->inserts.end()) { what.add ("added " + ib.name); continue; }
                if (it->hash != ib.hash)              what.add (ib.name + " settings changed");
                if (it->enabled != ib.enabled)        what.add (ib.name + (ib.enabled ? " switched on" : " bypassed"));
                if (std::abs (it->inTrim - ib.inTrim) > 0.05f || std::abs (it->outTrim - ib.outTrim) > 0.05f)
                    what.add (ib.name + " trim changed");
            }
            for (auto& ia : a->inserts)
                if (std::none_of (b.inserts.begin(), b.inserts.end(), [&] (const MixInsert& x) { return x.id == ia.id; }))
                    what.add ("removed " + ia.name);

            // Same plugins, different order
            StringArray orderA, orderB;
            for (auto& i : a->inserts) if (std::any_of (b.inserts.begin(), b.inserts.end(), [&] (auto& x) { return x.id == i.id; })) orderA.add (i.id);
            for (auto& i : b.inserts) if (std::any_of (a->inserts.begin(), a->inserts.end(), [&] (auto& x) { return x.id == i.id; })) orderB.add (i.id);
            if (orderA != orderB) what.add ("plugin order changed");

            for (auto& [bus, db] : b.sends)
            {
                auto it = a->sends.find (bus);
                if (it == a->sends.end())                    what.add ("send to " + busName (bus) + " added (" + dbText (db) + ")");
                else if (std::abs (it->second - db) > 0.05f) what.add ("send to " + busName (bus) + " " + dbText (it->second) + " -> " + dbText (db));
            }
            for (auto& [bus, db] : a->sends)
                if (b.sends.find (bus) == b.sends.end()) what.add ("send to " + busName (bus) + " removed");

            if (! what.isEmpty())
                lines.add (b.name + ": " + what.joinIntoString ("; "));
        }

        for (auto& a : from)
            if (wanted (a.id) && find (to, a.id) == nullptr)
                lines.add (a.name + ": track removed");

        return lines;
    }

    //==========================================================================
    bool SessionController::applyMix (const File& version, const StringArray& channelIds, String& error)
    {
        auto target = readMix (version);
        if (target.empty())
        {
            error = "Couldn't read " + version.getFileName() + ".";
            return false;
        }

        beginAction ("Time Machine: " + version.getFileNameWithoutExtension());
        int changed = 0, missing = 0;

        for (auto& ch : target)
        {
            if (! channelIds.isEmpty() && ! channelIds.contains (ch.id))
                continue;

            te::Track* track = nullptr;
            if (ch.id != "master")
            {
                for (auto* t : te::getAllTracks (*edit))
                    if (t->itemID.toString() == ch.id) track = t;
                if (track == nullptr)
                    continue;   // the track isn't in this session any more
            }

            if (auto* v = volumeFor (track))
            {
                v->setVolumeDb (ch.volumeDb);
                v->setPan (ch.pan);
            }
            if (track != nullptr)
            {
                track->setMute (ch.mute);
                track->setSolo (ch.solo);
            }

            // Inserts: same plugins in the same order -> just their settings; otherwise rebuild the chain.
            auto live = getInsertsFor (track);
            bool sameChain = (int) ch.inserts.size() == live.size();
            for (int i = 0; sameChain && i < live.size(); ++i)
                sameChain = live[i]->itemID.toString() == ch.inserts[(size_t) i].id;

            if (sameChain)
            {
                for (int i = 0; i < live.size(); ++i)
                {
                    auto& want = ch.inserts[(size_t) i];
                    auto p = live[i];
                    p->flushPluginStateToValueTree();
                    if (settingsHash (p->state) != want.hash)
                        p->restorePluginStateFromValueTree (want.state);
                    p->setEnabled (want.enabled);
                    setTrimDb (*p, true, want.inTrim);
                    setTrimDb (*p, false, want.outTrim);
                }
            }
            else
            {
                for (auto p : live)
                    deleteInsert (*p);
                for (auto& want : ch.inserts)
                {
                    auto state = want.state.createCopy();
                    // Keep the plugin's identity when it's free, so switching back and forth matches it again.
                    if (te::findPluginForID (*edit, te::EditItemID::fromVar (state[te::IDs::id])) != nullptr)
                        te::EditItemID::remapIDs (state, nullptr, *edit);
                    if (auto p = edit->getPluginCache().createNewPlugin (state))
                    {
                        pluginListFor (track).insertPlugin (p, insertPositionFor (track, -1), nullptr);
                        ensureStages (track);
                        setTrimDb (*p, true, want.inTrim);
                        setTrimDb (*p, false, want.outTrim);
                        if (auto* ext = dynamic_cast<te::ExternalPlugin*> (p.get()))
                            if (ext->getAudioPluginInstance() == nullptr) ++missing;
                    }
                }
            }

            // Sends: levels, plus sends added or removed since
            if (track != nullptr)
            {
                for (auto* s : getSends (track))
                {
                    auto it = ch.sends.find (s->getBusNumber());
                    if (it == ch.sends.end()) s->deleteFromParent();
                    else                      s->setGainDb (it->second);
                }
                for (auto& [bus, db] : ch.sends)
                {
                    bool present = false;
                    for (auto* s : getSends (track)) present |= s->getBusNumber() == bus;
                    if (! present) addSend (track, bus, db);
                }
            }
            ++changed;
        }

        sendChangeMessage();
        if (missing > 0)
            error = String (missing) + " plugin(s) from that version didn't load (not installed, blocked or not activated).";
        return changed > 0;
    }

    //==========================================================================
    bool SessionController::makeBranch (const String& name, String& error)
    {
        auto clean = File::createLegalFileName (name.trim()).replaceCharacters ("()", "[]");
        if (clean.isEmpty())
        {
            error = "Give the branch a name.";
            return false;
        }
        if (! takeSnapshot ("(branch " + clean + ")"))
        {
            error = "Couldn't write the branch into " + backupsFolderFor (projectFile).getFullPathName() + ".";
            return false;
        }
        return true;
    }

    //==========================================================================
    std::optional<SessionController::LowEnd> SessionController::lowEndOfVersion (const File& version, te::TimeRange range, String& error)
    {
        auto other = te::loadEditFromFile (engine, version, te::Edit::EditRole::forRendering);
        if (other == nullptr)
        {
            error = "Couldn't open " + version.getFileName() + ".";
            return std::nullopt;
        }
        clearTrackingMarks (*other);

        auto tmp = File::createTempFile (".wav");
        te::Renderer::Parameters r (*other);
        r.destFile = tmp;
        r.audioFormat = engine.getAudioFileFormatManager().getWavFormat();
        r.bitDepth = 32;
        r.blockSizeForAudio = 512;
        r.sampleRateForAudio = 48000.0;
        r.time = range;
        r.usePlugins = true;
        r.useMasterPlugins = true;
        BigInteger all;
        all.setRange (0, te::getAllTracks (*other).size(), true);
        r.tracksToDo = all;
        {
            const te::Edit::ScopedRenderStatus rendering (*other, true);
            te::Renderer::renderToFile ("Time Machine", r);
        }
        other.reset();

        AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> reader (fm.createReaderFor (tmp));
        if (reader == nullptr || reader->lengthInSamples <= 0)
        {
            tmp.deleteFile();
            error = "Rendering " + version.getFileName() + " gave no audio.";
            return std::nullopt;
        }

        const int order = 13, size = 1 << order;   // 8192 points: ~6 Hz bins at 48 kHz
        dsp::FFT fft (order);
        AudioBuffer<float> buf ((int) reader->numChannels, (int) reader->lengthInSamples);
        reader->read (&buf, 0, buf.getNumSamples(), 0, true, true);
        reader.reset();
        tmp.deleteFile();

        std::vector<float> fftData ((size_t) size * 2);
        double sub = 0, bass = 0, lowMid = 0, total = 0;
        int blocks = 0;
        const float binHz = 48000.0f / (float) size;
        for (int start = 0; start + size <= buf.getNumSamples(); start += size / 2, ++blocks)
        {
            std::fill (fftData.begin(), fftData.end(), 0.0f);
            for (int i = 0; i < size; ++i)
            {
                float v = 0;
                for (int c = 0; c < buf.getNumChannels(); ++c) v += buf.getSample (c, start + i);
                auto w = 0.5f - 0.5f * std::cos (MathConstants<float>::twoPi * (float) i / (float) size);
                fftData[(size_t) i] = v / (float) buf.getNumChannels() * w;
            }
            fft.performFrequencyOnlyForwardTransform (fftData.data(), true);
            for (int b = 1; b < size / 2; ++b)
            {
                auto p = (double) fftData[(size_t) b] * fftData[(size_t) b];
                auto hz = (float) b * binHz;
                total += p;
                if (hz >= 20 && hz < 60)        sub += p;
                else if (hz >= 60 && hz < 150)  bass += p;
                else if (hz >= 150 && hz < 400) lowMid += p;
            }
        }
        if (blocks == 0)
        {
            error = "The range is too short to measure.";
            return std::nullopt;
        }

        // Same Parseval scaling as the loudness meter: mean square of the band, in dBFS.
        auto toDb = [&] (double e) { auto ms = 2.0 * e / ((double) size * size * 0.375 * blocks);
                                     return ms > 1e-12 ? (float) (10.0 * std::log10 (ms)) : -100.0f; };
        return LowEnd { toDb (sub), toDb (bass), toDb (lowMid), toDb (total) };
    }
}
