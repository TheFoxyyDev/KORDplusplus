// SessionController: undo, clip editing, sends/returns, trim, chain presets,
// template, recording and Tracking Mode.

#include "SessionController.h"
#include "MediaWindows.h"
#include "AudioPrefs.h"
#include "Theme.h"
#include "Shared/PluginNaming.h"
#include "GainStage.h"
#include "../Kord/PresetLibrary.h"
#include "BeatSetup.h"
#include <tracktion_engine/timestretch/tracktion_TempoDetect.h>

namespace mixchive
{
    using namespace juce;

    //==========================================================================
    void SessionController::beginAction (const String& name)   { edit->getUndoManager().beginNewTransaction (name); }

    StringArray SessionController::getUndoHistory() const  { return edit->getUndoManager().getUndoDescriptions(); }
    StringArray SessionController::getRedoHistory() const  { return edit->getUndoManager().getRedoDescriptions(); }

    static const Identifier trackingBypassProp ("mixchiveTrackingBypass");   // 1: slow, 2: its chain rests

    void SessionController::undoSteps (int n)
    {
        for (int i = 0; i < n && canUndo(); ++i)
            edit->undo();
        healTracking();
        sendChangeMessage();
    }

    void SessionController::redoSteps (int n)
    {
        for (int i = 0; i < n && canRedo(); ++i)
            edit->redo();
        healTracking();
        sendChangeMessage();
    }
    bool SessionController::canUndo() const      { return edit->getUndoManager().canUndo(); }
    bool SessionController::canRedo() const      { return edit->getUndoManager().canRedo(); }

    bool SessionController::undo()
    {
        if (! canUndo()) return false;
        edit->undo();
        healTracking();
        sendChangeMessage();
        return true;
    }

    bool SessionController::redo()
    {
        if (! canRedo()) return false;
        edit->redo();
        healTracking();
        sendChangeMessage();
        return true;
    }

    //==========================================================================
    double SessionController::minClipStart (te::Clip& clip)
    {
        auto pos = clip.getPosition();
        if (dynamic_cast<te::AudioClipBase*> (&clip) != nullptr && ! clip.isLooping())
            return jmax (0.0, pos.getStart().inSeconds() - pos.getOffset().inSeconds());
        return 0.0;
    }

    double SessionController::maxClipEnd (te::Clip& clip)
    {
        auto pos = clip.getPosition();
        if (auto* audio = dynamic_cast<te::AudioClipBase*> (&clip))
            if (! clip.isLooping())
                return pos.getStart().inSeconds() - pos.getOffset().inSeconds() + audio->getSourceLength().inSeconds();
        return pos.getEnd().inSeconds() + 3600.0;
    }

    static void clampFades (te::Clip& clip)
    {
        if (auto* a = dynamic_cast<te::AudioClipBase*> (&clip))
        {
            auto len = clip.getPosition().getLength();
            if (a->getFadeIn() > len)  a->setFadeIn (len);
            if (a->getFadeIn() + a->getFadeOut() > len)
                a->setFadeOut (len - a->getFadeIn());
        }
    }

    void SessionController::trimClipStart (te::Clip& clip, double newStart)
    {
        auto pos = clip.getPosition();
        auto end = pos.getEnd().inSeconds();
        newStart = jlimit (minClipStart (clip), end - 0.01, newStart);

        auto delta = newStart - pos.getStart().inSeconds();
        pos.time = te::TimeRange (te::TimePosition::fromSeconds (newStart), pos.getEnd());
        pos.offset = te::TimeDuration::fromSeconds (jmax (0.0, pos.getOffset().inSeconds() + delta));
        clip.setPosition (pos);
        clampFades (clip);
    }

    void SessionController::trimClipEnd (te::Clip& clip, double newEnd)
    {
        auto pos = clip.getPosition();
        auto start = pos.getStart().inSeconds();
        newEnd = jlimit (start + 0.01, maxClipEnd (clip), newEnd);
        pos.time = te::TimeRange (pos.getStart(), te::TimePosition::fromSeconds (newEnd));
        clip.setPosition (pos);   // setEnd() refuses to lengthen; a full position update works both ways
        clampFades (clip);
    }

    void SessionController::setClipFadeBend (te::Clip& clip, bool fadeIn, float midGain)
    {
        if (auto* a = dynamic_cast<te::AudioClipBase*> (&clip))
        {
            auto type = std::abs (midGain - 0.5f) < 0.01f ? te::AudioFadeCurve::linear : te::AudioFadeCurve::customType (midGain);
            if (fadeIn) a->setFadeInType (type);
            else        a->setFadeOutType (type);
        }
    }

    void SessionController::setClipFade (te::Clip& clip, bool fadeIn, double seconds)
    {
        if (auto* a = dynamic_cast<te::AudioClipBase*> (&clip))
        {
            auto len = clip.getPosition().getLength().inSeconds();
            auto other = (fadeIn ? a->getFadeOut() : a->getFadeIn()).inSeconds();
            auto v = te::TimeDuration::fromSeconds (jlimit (0.0, jmax (0.0, len - other), seconds));
            auto current = fadeIn ? a->getFadeIn() : a->getFadeOut();

            // A brand-new fade starts linear; change the shape from the clip's right-click menu
            // or by dragging the fade handle up/down.
            if (current.inSeconds() <= 0.0 && v.inSeconds() > 0.0)
            {
                if (fadeIn) a->setFadeInType (te::AudioFadeCurve::linear);
                else        a->setFadeOutType (te::AudioFadeCurve::linear);
            }

            if (fadeIn) a->setFadeIn (v);
            else        a->setFadeOut (v);
        }
    }

    void SessionController::setClipGain (te::Clip& clip, float dB)
    {
        if (auto* a = dynamic_cast<te::AudioClipBase*> (&clip))
            a->setGainDB (jlimit (-60.0f, 12.0f, dB));
    }

    //==========================================================================
    void SessionController::cutUnder (const Array<te::Clip::Ptr>& placed)
    {
        constexpr double tiny = 0.001;
        auto sec = [] (double s) { return te::TimePosition::fromSeconds (s); };
        // A clean edge: an old fade there would dip before the new clip (touching clips get their own 5 ms fade).
        auto noFade = [] (te::Clip& c, bool in)
        {
            if (auto* a = dynamic_cast<te::AudioClipBase*> (&c)) { if (in) a->setFadeIn ({}); else a->setFadeOut ({}); }
        };

        for (auto& p : placed)
        {
            auto* track = p != nullptr ? dynamic_cast<te::ClipTrack*> (p->getClipTrack()) : nullptr;
            if (track == nullptr) continue;
            auto from = p->getPosition().getStart().inSeconds(), to = p->getPosition().getEnd().inSeconds();

            auto hasLanes = isRecTrack (*track);   // only REC shows take lanes; elsewhere a leftover lane number means nothing
            Array<te::Clip::Ptr> others;
            for (auto* c : track->getClips())
                if (! placed.contains (te::Clip::Ptr (c)) && (! hasLanes || takeLaneOf (*c) == takeLaneOf (*p)))
                    others.add (c);

            for (auto& c : others)
            {
                auto start = c->getPosition().getStart().inSeconds(), end = c->getPosition().getEnd().inSeconds();
                if (end <= from + tiny || start >= to - tiny) continue;
                auto before = start < from - tiny, after = end > to + tiny;

                if (! before && ! after) { c->removeFromParent(); continue; }
                if (before && after)
                {
                    if (te::Clip::Ptr right = track->splitClip (*c, sec (to))) noFade (*right, true);
                    c->setEnd (sec (from), true);
                    noFade (*c, false);
                }
                else if (before) { c->setEnd (sec (from), true); noFade (*c, false); }
                else             { c->setStart (sec (to), true, false); noFade (*c, true); }
            }
        }
    }

    namespace
    {
        struct CopiedClip { ValueTree state; te::EditItemID track; double start = 0; };
        std::vector<CopiedClip>& copiedClips()       { static std::vector<CopiedClip> c; return c; }
        te::EditItemID& copiedFromTrack()            { static te::EditItemID id; return id; }
    }

    bool SessionController::hasCopiedClips()         { return ! copiedClips().empty(); }
    void SessionController::forgetCopiedClips()      { copiedClips().clear(); }

    int SessionController::copyClips (const Array<te::Clip::Ptr>& clips)
    {
        auto& copied = copiedClips();
        copied.clear();
        auto tracks = getTracks();
        int top = std::numeric_limits<int>::max();
        for (auto& c : clips)
        {
            auto* at = dynamic_cast<te::AudioTrack*> (c->getClipTrack());
            if (at == nullptr) continue;
            auto state = c->state.createCopy();
            if (auto* w = dynamic_cast<te::WaveAudioClip*> (c.get()); w != nullptr && w->getOriginalFile().existsAsFile())
                state.setProperty (te::IDs::source, w->getOriginalFile().getFullPathName(), nullptr);   // also pastes into another session
            copied.push_back ({ state, at->itemID, c->getPosition().getStart().inSeconds() });
            top = jmin (top, tracks.indexOf (at));
        }
        // From here, clicking another track means: paste there.
        if (isPositiveAndBelow (top, tracks.size()))
        {
            copiedFromTrack() = tracks[top]->itemID;
            selectTrack (tracks[top]);
        }
        return (int) copied.size();
    }

    Array<te::Clip::Ptr> SessionController::pasteClips (double at, String& error)
    {
        Array<te::Clip::Ptr> made;
        auto& copied = copiedClips();
        if (copied.empty()) { error = "Nothing copied yet: select a clip and press Cmd+C."; return made; }

        Array<te::AudioTrack*> tracks;
        for (auto* t : getTracks())
            if (! isReturn (*t)) tracks.add (t);
        auto indexOf = [&] (te::EditItemID id) { for (int i = 0; i < tracks.size(); ++i) if (tracks[i]->itemID == id) return i; return -1; };

        auto* selected = dynamic_cast<te::AudioTrack*> (getSelected());
        auto selectedIndex = selected != nullptr ? tracks.indexOf (selected) : -1;
        auto topIndex = indexOf (copiedFromTrack());
        auto shift = selectedIndex >= 0 && topIndex >= 0 ? selectedIndex - topIndex : 0;

        // Everything needs a place before anything changes.
        std::vector<te::AudioTrack*> targets;
        auto first = std::numeric_limits<double>::max();
        for (auto& c : copied)
        {
            auto own = indexOf (c.track);
            auto* target = own >= 0 ? tracks[own + shift] : (selectedIndex >= 0 ? selected : nullptr);
            if (target == nullptr)  { error = "No room there: click a track higher up (or lower down) and paste again."; return made; }
            if (isFrozen (*target)) { error = target->getName() + " is frozen. Unfreeze it to paste there."; return made; }
            targets.push_back (target);
            first = jmin (first, c.start);
        }

        beginAction (copied.size() > 1 ? "Paste " + String ((int) copied.size()) + " clips" : String ("Paste clip"));
        for (size_t i = 0; i < copied.size(); ++i)
        {
            auto state = copied[i].state.createCopy();
            te::EditItemID::remapIDs (state, nullptr, *edit);
            targets[i]->state.appendChild (state, &edit->getUndoManager());
            te::Clip::Ptr clip (targets[i]->findClipForID (te::EditItemID::fromID (state)));
            if (clip == nullptr) continue;
            clip->setStart (te::TimePosition::fromSeconds (jmax (0.0, at + copied[i].start - first)), false, true);
            if (takeLaneOf (*clip) >= 0 && targets[i]->itemID != copied[i].track)   // a take put on a vocal track plays
            {
                setTakeLane (*clip, -1);
                clip->setMuted (false);
            }
            made.add (clip);
        }
        cutUnder (made);
        notifyChanged();
        return made;
    }

    te::Clip::Ptr SessionController::splitClip (te::Clip& clip, double at)
    {
        if (! clip.getPosition().time.contains (te::TimePosition::fromSeconds (at)))
            return {};

        beginAction();
        auto made = te::splitClips (te::SelectableList ({ &clip }), te::TimePosition::fromSeconds (at));
        notifyChanged();

        for (auto* c : made.getItemsOfType<te::Clip>())
            return c;
        return {};
    }

    te::Clip::Ptr SessionController::duplicateClip (te::Clip& clip, double at)
    {
        beginAction();
        auto copy = te::duplicateClip (clip);
        if (copy != nullptr)
            copy->setStart (te::TimePosition::fromSeconds (at < 0 ? clip.getPosition().getEnd().inSeconds() : at), false, true);
        notifyChanged();
        return copy;
    }

    //==========================================================================
    static te::AuxReturnPlugin* returnPluginOf (te::Track& t)
    {
        for (auto p : t.pluginList)
            if (auto* r = dynamic_cast<te::AuxReturnPlugin*> (p))
                return r;
        return nullptr;
    }

    bool SessionController::isReturn (te::Track& t)       { return t.isAudioTrack() && returnPluginOf (t) != nullptr; }

    int SessionController::returnBusFor (te::Track& t)
    {
        if (auto* r = returnPluginOf (t))
            return r->busNumber.get();
        return -1;
    }

    Array<te::AudioTrack*> SessionController::getReturns()
    {
        Array<te::AudioTrack*> result;
        for (auto* t : getTracks())
            if (isReturn (*t))
                result.add (t);
        return result;
    }

    String SessionController::busName (int bus)
    {
        for (auto* r : getReturns())
            if (returnBusFor (*r) == bus)
                return r->getName();

        auto n = edit->getAuxBusName (bus);
        return n.isNotEmpty() ? n : "Bus " + String (bus + 1);
    }

    te::AudioTrack* SessionController::addReturn (const String& name, const PluginDescription* effect)
    {
        int bus = 0;
        for (auto* r : getReturns())
            bus = jmax (bus, returnBusFor (*r) + 1);
        if (bus > 31)
            return nullptr;

        auto* track = addTrack (name, nullptr);
        if (track == nullptr)
            return nullptr;

        track->setColour (theme::trackPalette()[theme::colours::teal]);
        edit->setAuxBusName (bus, name);

        if (auto ret = edit->getPluginCache().createNewPlugin (te::AuxReturnPlugin::xmlTypeName, {}))
        {
            if (auto* r = dynamic_cast<te::AuxReturnPlugin*> (ret.get()))
                r->busNumber = bus;
            track->pluginList.insertPlugin (ret, 0, nullptr);
        }

        if (effect != nullptr)
        {
            String error;
            if (auto p = addPluginTo (*effect, track, -1, error))
                if (auto* ext = dynamic_cast<te::ExternalPlugin*> (p.get()))
                    if (auto* inst = ext->getAudioPluginInstance())
                        for (auto* param : inst->getParameters())
                        {
                            // A return should be 100% wet.
                            auto n = param->getName (32).toLowerCase();
                            if (n == "mix" || n.contains ("dry/wet") || n.contains ("dry wet") || n == "wet" || n.contains ("wet/dry"))
                            {
                                param->setValueNotifyingHost (1.0f);
                                break;
                            }
                        }
        }

        sendChangeMessage();
        return track;
    }

    Array<te::AuxSendPlugin*> SessionController::getSends (te::Track* t)
    {
        Array<te::AuxSendPlugin*> sends;
        if (t != nullptr)
            for (auto p : t->pluginList)
                if (auto* s = dynamic_cast<te::AuxSendPlugin*> (p))
                    sends.add (s);
        return sends;
    }

    static te::AudioTrack* returnOfBus (SessionController& s, int bus)
    {
        for (auto* r : s.getReturns())
            if (s.returnBusFor (*r) == bus) return r;
        return nullptr;
    }

    bool SessionController::returnFeeds (int from, int to)
    {
        for (auto* s : getSends (returnOfBus (*this, from)))
            if (s->getBusNumber() == to) return true;
        return false;
    }

    // Whether sound put on `from` ends up on `to`, straight or through other returns.
    bool SessionController::returnReaches (int from, int to)
    {
        Array<int> todo { from }, seen;
        while (! todo.isEmpty())
        {
            auto bus = todo.removeAndReturn (0);
            if (! seen.addIfNotAlreadyThere (bus)) continue;
            for (auto* s : getSends (returnOfBus (*this, bus)))
            {
                if (s->getBusNumber() == to) return true;
                todo.add (s->getBusNumber());
            }
        }
        return false;
    }

    void SessionController::cutPaths (int from, int to)
    {
        Array<int> todo { from }, seen;
        while (! todo.isEmpty())
        {
            auto bus = todo.removeAndReturn (0);
            if (! seen.addIfNotAlreadyThere (bus)) continue;
            for (auto* s : getSends (returnOfBus (*this, bus)))
            {
                auto next = s->getBusNumber();
                if (next == to || returnReaches (next, to)) s->deleteFromParent();
                else                                        todo.add (next);
            }
        }
    }

    static void moveSendBefore (te::Track& t, te::Plugin& moving, te::Plugin& target, UndoManager& um)
    {
        auto& list = t.pluginList.state;
        auto from = list.indexOf (moving.state), to = list.indexOf (target.state);
        if (from >= 0 && to >= 0 && from > to)
            list.moveChild (from, to, &um);
    }

    void SessionController::putSendBefore (te::Track& t, te::AuxSendPlugin& first, te::AuxSendPlugin& second)
    {
        auto a = first.getBusNumber(), b = second.getBusNumber();
        if (a == b) return;
        beginAction (busName (a) + " into " + busName (b));

        cutPaths (b, a);   // the other way round would be a feedback loop
        if (! returnFeeds (a, b))
            if (auto* ret = returnOfBus (*this, a))
            {
                // The first effect gets as much of the second as the track itself does.
                auto dB = second.getGainDb();
                addSend (ret, b, dB > -40.0f ? jmin (0.0f, dB) : -12.0f, false);
            }

        // Returns are shared, so every channel that has both shows them in this order.
        auto show = [&] (te::Track& x)
        {
            te::Plugin *pa = nullptr, *pb = nullptr;
            for (auto* s : getSends (&x))
            {
                if (s->getBusNumber() == a && pa == nullptr) pa = s;
                if (s->getBusNumber() == b && pb == nullptr) pb = s;
            }
            if (pa != nullptr && pb != nullptr) moveSendBefore (x, *pa, *pb, edit->getUndoManager());
        };
        show (t);
        for (auto* x : getMixerTracks()) show (*x);
        sendChangeMessage();
    }

    void SessionController::separateSends (int a, int b)
    {
        beginAction (busName (a) + " and " + busName (b) + " side by side");
        cutPaths (a, b);
        cutPaths (b, a);
        sendChangeMessage();
    }

    te::AuxSendPlugin* SessionController::addSend (te::Track* t, int bus, float dB, bool newUndoStep)
    {
        if (t == nullptr)
            return nullptr;
        if (isReturn (*t) && (bus == returnBusFor (*t) || returnReaches (bus, returnBusFor (*t))))
            return nullptr;   // it would feed itself

        if (newUndoStep) beginAction();
        auto p = edit->getPluginCache().createNewPlugin (te::AuxSendPlugin::xmlTypeName, {});
        auto* send = dynamic_cast<te::AuxSendPlugin*> (p.get());
        if (send == nullptr)
            return nullptr;

        send->busNumber = bus;
        send->setGainDb (dB);

        // Post-fader: straight after the channel's volume.
        auto all = t->pluginList.getPlugins();
        int position = all.size();
        for (int i = 0; i < all.size(); ++i)
            if (dynamic_cast<te::VolumeAndPanPlugin*> (all[i].get()) != nullptr)
                position = i + 1;
        for (auto* s : getSends (t))
            position = jmax (position, all.indexOf (s) + 1);
        for (auto* s : getSends (t))   // an effect that plays into another one is listed before it
            if (returnFeeds (bus, s->getBusNumber()))
                position = jmin (position, all.indexOf (s));

        t->pluginList.insertPlugin (p, position, nullptr);
        sendChangeMessage();
        return send;
    }

    //==========================================================================
    GainStagePlugin* SessionController::stageFor (te::Plugin& insert, bool input)
    {
        if (auto* list = insert.getOwnerList())
            for (auto p : *list)
                if (auto* stage = dynamic_cast<GainStagePlugin*> (p))
                    if (stage->getOwner() == insert.itemID.getRawID() && stage->isInputStage() == input)
                        return stage;
        return nullptr;
    }

    float SessionController::getTrimDb (te::Plugin& insert, bool input)
    {
        if (auto* s = stageFor (insert, input))
            return s->getGainDb();
        return 0.0f;
    }

    void SessionController::setTrimDb (te::Plugin& insert, bool input, float dB)
    {
        if (auto* s = stageFor (insert, input))
            s->setGainDb (dB);
    }

    bool SessionController::isClipping (te::Plugin& insert)
    {
        for (auto input : { true, false })
            if (auto* s = stageFor (insert, input))
                if (s->hasClipped())
                    return true;
        return false;
    }

    void SessionController::resetClip (te::Plugin& insert)
    {
        for (auto input : { true, false })
            if (auto* s = stageFor (insert, input))
                s->resetClip();
    }

    void SessionController::ensureStages (te::Track* t)
    {
        auto& list = pluginListFor (t);

        for (auto insert : getInsertsFor (t))
        {
            for (auto input : { true, false })
            {
                if (stageFor (*insert, input) != nullptr)
                    continue;

                auto p = edit->getPluginCache().createNewPlugin (GainStagePlugin::xmlTypeName, {});
                if (p == nullptr)
                    continue;

                p->state.setProperty (GainStagePlugin::ownerProp, (int64) insert->itemID.getRawID(), nullptr);
                p->state.setProperty (GainStagePlugin::roleProp, input ? "in" : "out", nullptr);

                auto index = list.getPlugins().indexOf (insert);
                list.insertPlugin (p, input ? index : index + 1, nullptr);
            }

            // Sessions from before the gain stages used the plugin's own (cut-only) output level.
            if (auto* ext = dynamic_cast<te::ExternalPlugin*> (insert))
                if (ext->wetGain->getCurrentValue() < 0.999f)
                {
                    setTrimDb (*insert, false, Decibels::gainToDecibels (ext->wetGain->getCurrentValue(), -24.0f));
                    ext->wetGain->setParameter (1.0f, sendNotification);
                }
        }

        // Drop stages whose insert is gone (e.g. after an undo).
        for (auto p : list.getPlugins())
            if (auto* stage = dynamic_cast<GainStagePlugin*> (p))
            {
                bool ownerExists = false;
                for (auto q : list.getPlugins())
                    ownerExists |= q->itemID.getRawID() == stage->getOwner();
                if (! ownerExists)
                    stage->deleteFromParent();
            }
    }

    void SessionController::ensureAllStages()
    {
        ensureStages (nullptr);
        for (auto* t : getMixerTracks())
            ensureStages (t);
    }

    //==========================================================================
    File SessionController::chainsFolder()
    {
        auto d = paths::libraryDir().getChildFile ("Chains");
        d.createDirectory();
        return d;
    }

    bool SessionController::saveChainPreset (te::Track* t, const String& name, String& error)
    {
        XmlElement chain ("MIXCHIVE_CHAIN");
        chain.setAttribute ("name", name);
        chain.setAttribute ("version", 1);

        for (auto p : getInsertsFor (t))
        {
            p->flushPluginStateToValueTree();
            if (auto xml = p->state.createXml())
            {
                auto* e = chain.createNewChildElement ("INSERT");
                e->setAttribute ("inTrim", getTrimDb (*p, true));
                e->setAttribute ("outTrim", getTrimDb (*p, false));
                e->addChildElement (xml.release());
            }
        }

        for (auto* s : getSends (t))
        {
            auto* e = chain.createNewChildElement ("SEND");
            e->setAttribute ("return", busName (s->getBusNumber()));
            e->setAttribute ("dB", s->getGainDb());
        }

        if (chain.getNumChildElements() == 0)
        {
            error = "This channel has no plugins or sends to save.";
            return false;
        }

        auto file = chainsFolder().getChildFile (File::createLegalFileName (name) + ".mixchain");
        if (! chain.writeTo (file))
        {
            error = "Couldn't write " + file.getFullPathName();
            return false;
        }
        return true;
    }

    int SessionController::applyVocalChain (te::Track* t, int chainIndex, String& message)
    {
        auto& chains = kord::presets::vocalChains();
        if (t == nullptr || ! isPositiveAndBelow (chainIndex, (int) chains.size())) return 0;
        auto& chain = chains[(size_t) chainIndex];

        auto describeId = [] (const String& id) -> std::optional<PluginDescription>
        {
            for (auto& info : kord::allPlugins())
                if (info.id == id) return kord::describe (info);
            return std::nullopt;
        };
        auto kordOf = [] (te::Plugin* p) -> kord::KordProcessor*
        {
            if (auto* ext = dynamic_cast<te::ExternalPlugin*> (p))
                return dynamic_cast<kord::KordProcessor*> (ext->getAudioPluginInstance());
            return nullptr;
        };

        // The send returns first (their own undo steps), so the chain itself is one step.
        auto returnFor = [&] (const String& name, const String& pluginId, const String& preset) -> int
        {
            for (auto* r : getReturns())
                if (r->getName().equalsIgnoreCase (name)) return returnBusFor (*r);
            auto desc = describeId (pluginId);
            if (! desc) return -1;
            auto* r = addReturn (name, &*desc);
            if (r == nullptr) return -1;
            for (auto* p : getInsertsFor (r))
                if (auto* k = kordOf (p)) kord::presets::applyByName (*k, preset);
            return returnBusFor (*r);
        };
        int reverbBus = chain.reverbSendDb > -99.0f ? returnFor ("KRD REVERB", "reverb", "Send: 100% wet (put it on a bus)") : -1;
        int delayBus  = chain.delaySendDb  > -99.0f ? returnFor ("KRD DELAY", "delay", "Send: 1/4, 100% wet (put it on a bus)") : -1;

        beginAction ("Vocal chain: " + chain.name);
        for (auto p : getInsertsFor (t))
            deleteInsert (*p);

        int added = 0;
        StringArray problems;
        for (auto& step : chain.steps)
        {
            auto desc = describeId (step.pluginId);
            if (! desc) { problems.add ("no " + step.pluginId); continue; }
            auto plugin = edit->getPluginCache().createNewPlugin (te::ExternalPlugin::xmlTypeName, *desc);
            if (plugin == nullptr) { problems.add (desc->name); continue; }
            pluginListFor (t).insertPlugin (plugin, insertPositionFor (t, -1), nullptr);
            ensureStages (t);
            if (auto* k = kordOf (plugin.get()))
            {
                if (! kord::presets::applyByName (*k, step.preset)) problems.add (step.preset);
                if (step.pluginId == "autotune" && getKeyRoot() >= 0)
                {
                    if (auto* key = k->param ("key"))   key->setValueNotifyingHost (key->convertTo0to1 ((float) getKeyRoot()));
                    if (auto* sc = k->param ("scale"))  sc->setValueNotifyingHost (sc->convertTo0to1 (isMinorKey() ? 2.0f : 1.0f));
                }
            }
            ++added;
        }

        // Replace this track's sends to the KRD returns, then add the chain's.
        for (auto* send : getSends (t))
            if (send->getBusNumber() == reverbBus || send->getBusNumber() == delayBus)
                send->deleteFromParent();
        if (reverbBus >= 0) addSend (t, reverbBus, chain.reverbSendDb);
        if (delayBus >= 0)  addSend (t, delayBus, chain.delaySendDb);

        if (auto* vol = dynamic_cast<te::AudioTrack*> (t) != nullptr ? dynamic_cast<te::AudioTrack*> (t)->getVolumePlugin()
                                                                     : (dynamic_cast<te::FolderTrack*> (t) != nullptr ? dynamic_cast<te::FolderTrack*> (t)->getVolumePlugin() : nullptr))
            vol->setVolumeDb (chain.faderDb);

        sendChangeMessage();
        message = chain.name + " on " + t->getName() + ": " + String (added) + " KRD plugins";
        if (getKeyRoot() >= 0 && std::any_of (chain.steps.begin(), chain.steps.end(), [] (auto& s) { return s.pluginId == "autotune"; }))
            message << ", Autotune in " << getKeyName();
        else if (std::any_of (chain.steps.begin(), chain.steps.end(), [] (auto& s) { return s.pluginId == "autotune"; }))
            message << " (set the song's key so Autotune knows it)";
        if (reverbBus >= 0 || delayBus >= 0) message << ", sends to KRD REVERB / DELAY";
        message << ". Cmd+Z undoes it.";
        if (! problems.isEmpty()) message << " Not found: " << problems.joinIntoString (", ");
        return added;
    }

    bool SessionController::loadChainPreset (te::Track* t, const File& file, String& error)
    {
        auto chain = XmlDocument::parse (file);
        if (chain == nullptr || ! chain->hasTagName ("MIXCHIVE_CHAIN"))
        {
            error = file.getFileName() + " isn't a KORD chain preset.";
            return false;
        }

        beginAction ("Load chain " + file.getFileNameWithoutExtension());
        int loaded = 0, missing = 0;

        for (auto* e : chain->getChildWithTagNameIterator ("INSERT"))
        {
            if (auto* xml = e->getFirstChildElement())
            {
                auto state = ValueTree::fromXml (*xml);
                te::EditItemID::remapIDs (state, nullptr, *edit);
                if (auto p = edit->getPluginCache().createNewPlugin (state))
                {
                    pluginListFor (t).insertPlugin (p, insertPositionFor (t, -1), nullptr);
                    ensureStages (t);
                    setTrimDb (*p, true, (float) e->getDoubleAttribute ("inTrim", 0.0));
                    setTrimDb (*p, false, (float) e->getDoubleAttribute ("outTrim", 0.0));
                    ++loaded;
                    if (auto* ext = dynamic_cast<te::ExternalPlugin*> (p.get()))
                        if (ext->getAudioPluginInstance() == nullptr)
                            ++missing;
                }
            }
        }

        for (auto* e : chain->getChildWithTagNameIterator ("SEND"))
        {
            auto name = e->getStringAttribute ("return");
            for (auto* r : getReturns())
                if (r->getName().equalsIgnoreCase (name))
                    addSend (t, returnBusFor (*r), (float) e->getDoubleAttribute ("dB", -12.0));
        }

        sendChangeMessage();
        if (missing > 0)
            error = String (missing) + " plugin(s) in this chain didn't load (not installed, blocked or not activated).";
        return loaded > 0 || chain->getChildByName ("SEND") != nullptr;
    }

    File SessionController::templatesFolder()
    {
        auto d = paths::libraryDir().getChildFile ("Templates");
        d.createDirectory();
        return d;
    }

    String SessionController::templateKindName (int kind)
    {
        return kind == mixingTemplate ? "Mixing" : kind == masteringTemplate ? "Mastering" : "Recording";
    }

    File SessionController::templatesFolder (int kind)
    {
        auto d = templatesFolder().getChildFile (templateKindName (kind));
        d.createDirectory();
        return d;
    }

    Array<File> SessionController::listTemplates (int kind)
    {
        auto files = templatesFolder (kind).findChildFiles (File::findFiles, false, projectWildcard());
        if (kind == recordingTemplate)   // older templates, saved before there were kinds
            files.addArray (templatesFolder().findChildFiles (File::findFiles, false, projectWildcard()));
        files.sort();
        return files;
    }

    Array<File> SessionController::listTemplates()
    {
        Array<File> all;
        for (int k = 0; k < 3; ++k)
            all.addArray (listTemplates (k));
        return all;
    }

    int SessionController::templateKindOf (const File& f)
    {
        for (int k = 1; k < 3; ++k)
            if (f.getParentDirectory() == templatesFolder (k)) return k;
        return recordingTemplate;
    }

    String SessionController::builtInName (int kind)
    {
        return kind == mixingTemplate ? "Mixing session" : kind == masteringTemplate ? "Mastering session" : "Vocal recording session";
    }

    String SessionController::builtInDescription (int kind)
    {
        if (kind == mixingTemplate)
            return "Instrumental, Main Vocals, Doubles and Adlibs on their own buses. Each vocal bus has a KRD vocal chain "
                   "(EQ, compression, de-essing, Autotune in the song's key) with sends to KRD REVERB and KRD DELAY, "
                   "and KRD Glue on the master. KRD plugins only.";
        if (kind == masteringTemplate)
            return "A Mix track for the song and a muted Reference track to compare against. The master has a KRD mastering "
                   "chain: Ekualizer (clean low end), 3-band Multiband, Saturator (analog warmth), Imager (mono lows), "
                   "Limiter (-1 dB true peak for streaming) and a Loudness meter.";
        return "Instrumental, REC, Main Vocal 1-2, Double 1-2 and Adlib 1-2, each group on its own bus, plus KRD REVERB and KRD DELAY returns.";
    }

    void SessionController::newBuiltInSession (int kind)
    {
        pendingBuiltIn = jlimit (0, 2, kind);
        newSession (File());
    }

    void SessionController::setDefaultBuiltIn (int kind)
    {
        templatesFolder().getChildFile ("default.txt").replaceWithText (kind > 0 ? "builtin:" + String (kind) : String());
    }

    int SessionController::defaultBuiltIn()
    {
        auto text = templatesFolder().getChildFile ("default.txt").loadFileAsString().trim();
        return text.startsWith ("builtin:") ? jlimit (0, 2, text.fromFirstOccurrenceOf (":", false, false).getIntValue()) : 0;
    }

    // One KRD plugin with a preset, inserted into a track's (or the master's) chain.
    static te::Plugin* addKrd (te::Edit& edit, te::PluginList& list, int position, const String& id, const String& preset)
    {
        for (auto& info : kord::allPlugins())
            if (info.id == id)
            {
                auto plugin = edit.getPluginCache().createNewPlugin (te::ExternalPlugin::xmlTypeName, kord::describe (info));
                if (plugin == nullptr) return nullptr;
                list.insertPlugin (plugin, position, nullptr);
                if (preset.isNotEmpty())
                    if (auto* ext = dynamic_cast<te::ExternalPlugin*> (plugin.get()))
                        if (auto* k = dynamic_cast<kord::KordProcessor*> (ext->getAudioPluginInstance()))
                            kord::presets::applyByName (*k, preset);
                return plugin.get();
            }
        return nullptr;
    }

    void SessionController::addKrdReturns()
    {
        auto has = [this] (const String& name)
        {
            for (auto* r : getReturns()) if (r->getName().equalsIgnoreCase (name)) return true;
            return false;
        };
        const std::tuple<const char*, const char*, const char*> returns[] = {
            { "KRD REVERB", "reverb", "Send: 100% wet (put it on a bus)" },
            { "KRD DELAY",  "delay",  "Send: 1/4, 100% wet (put it on a bus)" },
        };
        for (auto& [name, id, preset] : returns)
        {
            if (has (name)) continue;
            for (auto& info : kord::allPlugins())
                if (info.id == id)
                {
                    auto desc = kord::describe (info);
                    if (auto* r = addReturn (name, &desc))
                        for (auto* p : getInsertsFor (r))
                            if (auto* ext = dynamic_cast<te::ExternalPlugin*> (p))
                                if (auto* k = dynamic_cast<kord::KordProcessor*> (ext->getAudioPluginInstance()))
                                    kord::presets::applyByName (*k, preset);
                }
        }
    }

    static File favouritesFile()   { return SessionController::templatesFolder().getChildFile ("favourites.txt"); }
    static String favouriteKey (const File& f, int kind)
    {
        return f == File() ? "builtin:" + String (kind) : f.getRelativePathFrom (SessionController::templatesFolder());
    }

    bool SessionController::isFavouriteTemplate (const File& f, int kind)
    {
        StringArray lines;
        lines.addLines (favouritesFile().loadFileAsString());
        return lines.contains (favouriteKey (f, kind));
    }

    void SessionController::setFavouriteTemplate (const File& f, int kind, bool on)
    {
        StringArray lines;
        lines.addLines (favouritesFile().loadFileAsString());
        lines.removeEmptyStrings();
        lines.removeString (favouriteKey (f, kind));
        if (on) lines.add (favouriteKey (f, kind));
        favouritesFile().replaceWithText (lines.joinIntoString ("\n"));
    }

    int SessionController::removeReturnFromTemplateFile (const File& file, const String& returnName, String& error)
    {
        auto xml = XmlDocument::parse (file);
        if (xml == nullptr) { error = "Couldn't read " + file.getFileName(); return 0; }

        // Which aux bus the return listens to: from the bus names, or from a track of that name.
        int bus = -1;
        if (auto* names = xml->getChildByName ("AUXBUSNAMES"))
            for (auto* n : names->getChildWithTagNameIterator ("NAME"))
                if (n->getStringAttribute ("name").equalsIgnoreCase (returnName))
                    bus = n->getIntAttribute ("bus", -1);

        int removed = 0;
        std::function<void (XmlElement&)> walk = [&] (XmlElement& parent)
        {
            for (int i = parent.getNumChildElements(); --i >= 0;)
            {
                auto* c = parent.getChildElement (i);
                if (c->hasTagName ("TRACK") || c->hasTagName ("FOLDERTRACK"))
                {
                    XmlElement* returnPlugin = nullptr;
                    for (auto* p : c->getChildWithTagNameIterator ("PLUGIN"))
                        if (p->getStringAttribute ("type") == "auxreturn") returnPlugin = p;
                    auto busOfTrack = returnPlugin != nullptr ? returnPlugin->getIntAttribute ("busNum", -1) : -1;
                    if (returnPlugin != nullptr && (busOfTrack == bus || (bus < 0 && c->getStringAttribute ("name").equalsIgnoreCase (returnName))))
                    {
                        if (bus < 0) bus = busOfTrack;
                        parent.removeChildElement (c, true);
                        ++removed;
                        continue;
                    }
                }
                walk (*c);
            }
        };
        walk (*xml);
        if (removed == 0) return 0;

        // Sends to that bus, anywhere, and the bus name
        std::function<void (XmlElement&)> dropSends = [&] (XmlElement& parent)
        {
            for (int i = parent.getNumChildElements(); --i >= 0;)
            {
                auto* c = parent.getChildElement (i);
                if (c->hasTagName ("PLUGIN") && c->getStringAttribute ("type") == "auxsend" && c->getIntAttribute ("busNum", -2) == bus)
                    parent.removeChildElement (c, true);
                else
                    dropSends (*c);
            }
        };
        dropSends (*xml);
        if (auto* names = xml->getChildByName ("AUXBUSNAMES"))
            for (int i = names->getNumChildElements(); --i >= 0;)
                if (names->getChildElement (i)->getIntAttribute ("bus", -2) == bus)
                    names->removeChildElement (names->getChildElement (i), true);

        if (! xml->writeTo (file)) { error = "Couldn't write " + file.getFullPathName(); return 0; }
        return removed;
    }

    void SessionController::buildMixingTemplate()
    {
        Array<te::AudioTrack*> defaults;
        for (auto* t : getTracks())
            if (! isRecTrack (*t))
                defaults.add (t);

        struct BusSpec { const char* name; int colour; std::vector<const char*> tracks; const char* chain; };
        const BusSpec layout[] = {
            { "INSTRUMENTAL", theme::colours::green,  { "Instrumental" }, nullptr },
            { "LEAD VOCALS",  theme::colours::orange, { "Main Vocal 1", "Main Vocal 2" }, "Lead vocal: melodic" },
            { "DOUBLES",      theme::colours::amber,  { "Double 1", "Double 2" }, "Doubles" },
            { "ADLIBS",       theme::colours::purple, { "Adlib 1", "Adlib 2" }, "Adlibs" },
        };

        auto& chains = kord::presets::vocalChains();
        for (auto& spec : layout)
        {
            auto colour = theme::trackPalette()[spec.colour];
            auto* bus = addBus (spec.name, colour);
            for (auto* name : spec.tracks)
                if (auto* t = addTrack (name, bus))
                    t->setColour (colour);
            if (bus == nullptr) continue;

            if (spec.chain == nullptr)
            {
                addKrd (*edit, pluginListFor (bus), insertPositionFor (bus, -1), "ekualizer", "Mix bus: beat, dip mids when loud");
                ensureStages (bus);
                continue;
            }
            // The chain goes on the bus, so two vocal tracks share one chain.
            for (int i = 0; i < (int) chains.size(); ++i)
                if (chains[(size_t) i].name.startsWith (spec.chain))
                {
                    String message;
                    applyVocalChain (bus, i, message);
                    break;
                }
        }

        placeRecTrack();
        addKrd (*edit, pluginListFor (nullptr), insertPositionFor (nullptr, -1), "glue", "Mix bus: gentle glue (2:1)");
        ensureStages (nullptr);

        for (auto* t : defaults)
            edit->deleteTrack (t);
    }

    void SessionController::buildMasteringTemplate()
    {
        Array<te::AudioTrack*> defaults;
        for (auto* t : getTracks())
            if (! isRecTrack (*t))
                defaults.add (t);

        if (auto* mix = addTrack ("Mix"))
            mix->setColour (theme::trackPalette()[theme::colours::green]);
        if (auto* ref = addTrack ("Reference"))
        {
            ref->setColour (theme::trackPalette()[theme::colours::slate]);
            ref->setMute (true);
        }

        const std::pair<const char*, const char*> chain[] = {
            { "ekualizer", "Master: clean low end (48 dB)" },
            { "multiband", "Master: gentle 3-band glue" },
            { "saturator", "Master: analog warmth" },
            { "imager",    "Master: mono below 120 Hz" },
            { "limiter",   "Master: streaming (-1 dB true peak)" },
            { "loudness",  "" },
        };
        for (auto& [id, preset] : chain)
        {
            addKrd (*edit, pluginListFor (nullptr), insertPositionFor (nullptr, -1), id, preset);
            ensureStages (nullptr);
        }

        for (auto* t : defaults)
            edit->deleteTrack (t);
    }

    void SessionController::editTemplate (const File& templateFile)
    {
        newSession (templateFile);
        editingTemplate = templateFile;
        sendChangeMessage();
    }

    void SessionController::customizeBuiltIn (int kind, const File& newTemplateFile)
    {
        newBuiltInSession (kind);
        editingTemplate = newTemplateFile;
        sendChangeMessage();
    }

    bool SessionController::saveEditedTemplate (String& error)
    {
        if (editingTemplate == File())
        {
            error = "No template is being edited.";
            return false;
        }
        editingTemplate.getParentDirectory().createDirectory();
        if (! writeTemplateTo (editingTemplate, error))
            return false;
        edit->resetChangedStatus();
        sendChangeMessage();
        return true;
    }

    File SessionController::defaultTemplate()
    {
        auto marker = templatesFolder().getChildFile ("default.txt");
        if (marker.existsAsFile())
        {
            auto name = marker.loadFileAsString().trim();
            if (name.startsWith ("builtin:")) return {};
            auto f = templatesFolder().getChildFile (name);
            return name.isNotEmpty() && f.existsAsFile() ? f : File();
        }

        // Before named templates there was one "My Template": it stays the default.
        auto legacy = templatesFolder().getChildFile ("My Template.mixchive");
        return legacy.existsAsFile() ? legacy : File();
    }

    void SessionController::setDefaultTemplate (const File& f)
    {
        templatesFolder().getChildFile ("default.txt").replaceWithText (f.existsAsFile() ? f.getRelativePathFrom (templatesFolder()) : String());
    }

    // Song-specific things a template shouldn't carry over: audio, takes, pitch edits, automation.
    static void stripForTemplate (XmlElement& e)
    {
        for (int i = e.getNumChildElements(); --i >= 0;)
        {
            auto* c = e.getChildElement (i);
            auto tag = c->getTagName();
            if (tag.endsWith ("CLIP") || tag == "AUTOMATIONCURVE")
                e.removeChildElement (c, true);
            else
                stripForTemplate (*c);
        }
    }

    bool SessionController::saveAsTemplate (const String& name, bool makeDefault, String& error, int kind)
    {
        auto cleanName = File::createLegalFileName (name.trim());
        if (cleanName.isEmpty())
        {
            error = "Give the template a name.";
            return false;
        }

        auto file = templatesFolder (kind).getChildFile (cleanName + ".kdp");
        if (! writeTemplateTo (file, error))
            return false;
        if (makeDefault)
            setDefaultTemplate (file);
        return true;
    }

    bool SessionController::writeTemplateTo (const File& file, String& error)
    {
        edit->flushState();
        auto xml = edit->state.createXml();
        if (xml == nullptr)
        {
            error = "Couldn't read the session.";
            return false;
        }

        stripForTemplate (*xml);
        xml->removeAttribute ("mixchiveKeyRoot");
        xml->removeAttribute ("mixchiveKeyMinor");

        if (! xml->writeTo (file))
        {
            error = "Couldn't write " + file.getFullPathName();
            return false;
        }
        return true;
    }

    //==========================================================================
    void SessionController::prepareInputs()
    {
        // No input is opened at startup (no microphone access until you choose one).
        // One mono input per channel, since a vocal mic is mono. Monitoring is automatic:
        // you hear yourself on a track as soon as it's armed.
        auto& dm = engine.getDeviceManager();
        for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
            if (auto* wip = dm.getWaveInDevice (i))
            {
                applyRecordingFileMask (*wip);
                wip->setStereoPair (false);
                wip->setMonitorMode (te::InputDevice::MonitorMode::automatic);
                wip->setEnabled (false);
            }
    }

    void SessionController::applyRecordingFileMask (te::WaveInputDevice& wip)
    {
        // Takes go to "<session folder>/Audio Files/<track>_Take_<n>.wav". Set again before every
        // recording: Tracktion rebuilds its input list (with its own default names, which put takes
        // loose next to the session file) whenever the audio device starts or changes.
        auto mask = String ("%projectdir%") + File::getSeparatorChar() + "Audio Files" + File::getSeparatorChar() + "%track%_Take_%take%";
        if (wip.getFilenameMask() != mask)
            wip.setFilenameMask (mask);
    }

    StringArray SessionController::getInputNames()
    {
        StringArray names;
        auto& dm = engine.getDeviceManager();
        for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
            if (auto* wip = dm.getWaveInDevice (i))
                names.addIfNotAlreadyThere (wip->getName());
        return names;
    }

    te::WaveInputDevice* SessionController::waveInputNamed (const String& name)
    {
        auto& dm = engine.getDeviceManager();
        for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
            if (auto* wip = dm.getWaveInDevice (i))
                if (wip->getName() == name)
                    return wip;
        return nullptr;
    }

    te::InputDeviceInstance* SessionController::instanceNamed (const String& name)
    {
        for (auto* inst : edit->getAllInputDevices())
            if (inst->getInputDevice().getDeviceType() == te::InputDevice::waveDevice
                 && inst->getInputDevice().getName() == name)
                return inst;
        return nullptr;
    }

    te::InputDeviceInstance* SessionController::instanceFor (te::AudioTrack& t)
    {
        for (auto* inst : edit->getAllInputDevices())
            if (inst->getTargets().contains (t.itemID))
                return inst;
        return nullptr;
    }

    static const Identifier inputProp ("mixchiveInput");

    String SessionController::getInputFor (te::AudioTrack& t)
    {
        if (auto* inst = instanceFor (t))
            return inst->getInputDevice().getName();
        return t.state[inputProp].toString();   // chosen before, not opened yet
    }

    void SessionController::setInputFor (te::AudioTrack& t, const String& name)
    {
        auto wasArmed = isArmed (t);
        if (auto* old = instanceFor (t))
            (void) old->removeTarget (t.itemID, &edit->getUndoManager());

        t.state.setProperty (inputProp, name, nullptr);

        if (name.isNotEmpty())
        {
            // Open this input now (this is when macOS may ask for microphone access).
            if (auto* wip = waveInputNamed (name))
            {
                applyRecordingFileMask (*wip);
                if (! wip->isEnabled())
                {
                    wip->setEnabled (true);
                    edit->getTransport().ensureContextAllocated (true);
                }
            }

            if (auto* inst = instanceNamed (name))
            {
                (void) inst->setTarget (t.itemID, false, &edit->getUndoManager(), 0);
                inst->setRecordingEnabled (t.itemID, wasArmed);
            }
        }

        edit->restartPlayback();
        sendChangeMessage();
    }

    bool SessionController::isArmed (te::AudioTrack& t)
    {
        if (auto* inst = instanceFor (t))
            return inst->isRecordingEnabled (t.itemID);
        return false;
    }

    void SessionController::setArmed (te::AudioTrack& t, bool armed)
    {
        auto* inst = instanceFor (t);
        if (inst == nullptr && armed)
        {
            auto chosen = t.state[inputProp].toString();
            if (chosen.isEmpty())
                return;   // no input chosen yet: the UI asks for one
            setInputFor (t, chosen);
            inst = instanceFor (t);
        }

        if (inst != nullptr)
        {
            auto wasHeard = inst->isLivePlayEnabled (t);
            inst->setRecordingEnabled (t.itemID, armed);
            // Armed while tracking: the chain you're about to sing through (and its buses) wakes up.
            if (armed && trackingMode)
                for (te::Track* w = &t; w != nullptr; w = w->getParentTrack())
                    for (auto p : getInsertsFor (w))
                        if ((int) p->state[trackingBypassProp] == 2 && (keepsOnInTracking (*p)
                             || latencySamples (*p) < jmax (1, roundToInt (audioprefs::get().trackingBypassMs * sampleRate() / 1000.0))))
                        {
                            insertToggledByUser (*p);
                            p->state.setProperty (te::IDs::enabled, true, nullptr);
                        }
            // Auto monitoring: arming starts (disarming stops) hearing the input, which needs the
            // playback graph rebuilt. Not mid-recording, where a rebuild would cut the take.
            if (inst->isLivePlayEnabled (t) != wasHeard && ! edit->getTransport().isRecording())
                edit->restartPlayback();
        }

        sendChangeMessage();
    }

    SessionController::Monitor SessionController::getMonitor (te::AudioTrack& t)
    {
        if (auto* inst = instanceFor (t))
        {
            auto mode = inst->getInputDevice().getMonitorMode();
            return mode == te::InputDevice::MonitorMode::on ? Monitor::on
                 : mode == te::InputDevice::MonitorMode::off ? Monitor::off : Monitor::automatic;
        }
        return Monitor::automatic;
    }

    bool SessionController::isMonitoring (te::AudioTrack& t)
    {
        auto* inst = instanceFor (t);
        return inst != nullptr && inst->isLivePlayEnabled (t);
    }

    void SessionController::setMonitor (te::AudioTrack& t, Monitor m)
    {
        auto* inst = instanceFor (t);
        if (inst == nullptr && t.state[inputProp].toString().isNotEmpty())
        {
            setInputFor (t, t.state[inputProp].toString());
            inst = instanceFor (t);
        }

        if (inst != nullptr)
            inst->getInputDevice().setMonitorMode (m == Monitor::on ? te::InputDevice::MonitorMode::on
                                                 : m == Monitor::off ? te::InputDevice::MonitorMode::off
                                                                     : te::InputDevice::MonitorMode::automatic);

        edit->restartPlayback();
        sendChangeMessage();
    }

    void SessionController::setMonitoring (te::AudioTrack& t, bool on)
    {
        setMonitor (t, on ? Monitor::on : Monitor::off);
    }

    bool SessionController::isRecording() const   { return edit->getTransport().isRecording(); }

    File SessionController::audioFilesFolder() const
    {
        return projectFile.getParentDirectory().getChildFile ("Audio Files");
    }

    void SessionController::applyClickSettings()
    {
        edit->clickTrackEnabled = recordOptions.metronome;
        edit->clickTrackRecordingOnly = recordOptions.clickOnlyWhenRecording;
        edit->setCountInMode (te::Edit::CountIn::none);   // set just before recording (see startRecording)
    }

    void SessionController::startRecording()
    {
        auto& transport = edit->getTransport();
        if (transport.isRecording())
            return;

        // Nothing armed? Arm the selected track, like most DAWs do on a record shortcut.
        bool anyArmed = false;
        for (auto* t : getTracks())
            anyArmed |= isArmed (*t);
        auto justArmed = ! anyArmed;
        if (! anyArmed)
        {
            if (auto* rec = getRecTrack())   setArmed (*rec, true);
            else if (auto* t = getTrack())   setArmed (*t, true);
        }

        anyArmed = false;
        for (auto* t : getTracks())
            anyArmed |= isArmed (*t);
        if (! anyArmed)
        {
            if (onMessage) onMessage ("Choose an input first: click \"In\" on the REC track (or any track) and pick your interface input.");
            return;
        }
        if (justArmed)
        {
            // Arming rebuilds the playback engine. A take that starts while it settles lands about 20 ms
            // off, so begin a moment later.
            Timer::callAfterDelay (150, [this, alive = alive, armedEdit = edit.get()]
            {
                if (alive->load() && edit.get() == armedEdit) startRecording();
            });
            return;
        }

        applyClickSettings();
        edit->setCountInMode (recordOptions.countInBars == 2 ? te::Edit::CountIn::twoBar
                              : recordOptions.countInBars == 1 ? te::Edit::CountIn::oneBar
                                                               : te::Edit::CountIn::none);
        beginAction ("Record");
        audioFilesFolder().createDirectory();
        auto& dm = engine.getDeviceManager();
        for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
            if (auto* wip = dm.getWaveInDevice (i))
                applyRecordingFileMask (*wip);
        playStartPosition = transport.getPosition();

        auto bar = 4.0 * 60.0 / jmax (20.0, getBpm());
        auto preRollSeconds = recordOptions.preRollBars * bar;

        // Pressed record while the song was playing: the few seconds before are kept inside the take,
        // hidden to the left of its start (drag the left edge to bring them back). Only when the take
        // starts right where you pressed record; a loop or punch take starts somewhere else.
        take = {};
        if (transport.isPlaying())
        {
            auto startsHere = ! recordOptions.punch && ! transport.looping.get() && preRollSeconds <= 0.0;
            if (startsHere && recordOptions.preRecordSeconds > 0)
                grabLeadIns (transport.getPosition().inSeconds());
            transport.stop (false, false);
            playStartPosition = transport.getPosition();
        }

        for (auto* t : getTracks())
            for (auto* c : t->getClips())
                take.clipsBefore.add (c->itemID);

        if (transport.looping.get() && ! recordOptions.punch)
        {
            // Loop recording: each pass becomes a take on the clip (shown as take lanes on REC).
            edit->recordingPunchInOut = false;
            transport.setPosition (transport.getLoopRange().getStart());
            playStartPosition = transport.getLoopRange().getStart();
        }
        else if (recordOptions.punch)
        {
            // Punch: record only inside the loop range (shift-drag the ruler to set it).
            edit->recordingPunchInOut = true;
            auto in = transport.getLoopRange().getStart().inSeconds();
            transport.setPosition (te::TimePosition::fromSeconds (jmax (0.0, in - preRollSeconds)));
        }
        else if (preRollSeconds > 0.0)
        {
            // Pre-roll without punch: play from earlier, start recording at the playhead.
            auto here = transport.getPosition();
            preRoll = { true, transport.getLoopRange(), transport.looping.get(), edit->recordingPunchInOut.get() };
            transport.setLoopRange ({ here, here + te::TimeDuration::fromSeconds (3600.0) });
            transport.looping = false;
            edit->recordingPunchInOut = true;
            transport.setPosition (te::TimePosition::fromSeconds (jmax (0.0, here.inSeconds() - preRollSeconds)));
        }
        else
        {
            edit->recordingPunchInOut = false;
        }

        take.active = true;
        take.start = playStartPosition.inSeconds();
        take.loop = transport.looping.get() && ! recordOptions.punch;
        if (auto* rec = getRecTrack(); rec != nullptr && take.loop)
            take.loopBase = firstFreeLane (*rec, transport.getLoopRange());

        // When the CPU peaks, Tracktion skips whole blocks: the song halts and what you sing in that
        // moment is thrown away, so the rest of the take lands early. Never while recording.
        take.cpuLimit = dm.getCpuLimitBeforeMuting();
        dm.setCpuLimitBeforeMuting (1.0);
        take.xruns = dm.deviceManager.getXRunCount();

        // Arming a track asks for a rebuild of the playback engine a moment later. Do it now: during
        // the first instant of a take it shifts the whole take.
        edit->dispatchPendingUpdatesSynchronously();

        transport.record (false);
        sendChangeMessage();
    }

    // Takes what the inputs heard just before Record, without leaving a clip in the playlist.
    void SessionController::grabLeadIns (double at)
    {
        auto& transport = edit->getTransport();
        auto seconds = (double) recordOptions.preRecordSeconds;
        if (auto played = at - transport.getTimeWhenStarted().inSeconds(); played > 0.0)
            seconds = jmin (seconds, played);   // from before the song ran there is nothing in time with it
        seconds = jmin (seconds, at);
        if (seconds < 0.05) return;

        Array<te::Clip*> before;
        for (auto* t : getTracks()) before.addArray (t->getClips());
        if (transport.applyRetrospectiveRecord (true).failed()) return;

        for (auto* t : getTracks())
            for (auto* c : Array<te::Clip*> (t->getClips()))
                if (! before.contains (c))
                {
                    auto pos = c->getPosition();
                    if (auto* w = dynamic_cast<te::WaveAudioClip*> (c))
                        take.leadIns.push_back ({ t->itemID, w->getOriginalFile(),
                                                  pos.getStart().inSeconds() - pos.getOffset().inSeconds(), seconds });
                    c->removeFromParent();
                }
    }

    // Puts the lead-in in front of the take's own audio and starts the clip after it.
    bool SessionController::addLeadIn (te::WaveAudioClip& clip, const LeadIn& lead)
    {
        auto file = clip.getOriginalFile();
        auto temp = file.getNonexistentSibling (false);
        auto pos = clip.getPosition();
        int64 leadSamples = 0, total = 0;
        double rate = 0;
        {
            AudioFormatManager fm;
            fm.registerBasicFormats();
            std::unique_ptr<AudioFormatReader> rec (fm.createReaderFor (file)), pre (fm.createReaderFor (lead.file));
            if (rec == nullptr || pre == nullptr || rec->sampleRate != pre->sampleRate || rec->numChannels != pre->numChannels)
                return false;

            rate = rec->sampleRate;
            leadSamples = roundToInt (lead.seconds * rate);
            total = leadSamples + rec->lengthInSamples;
            WavAudioFormat wav;
            auto out = temp.createOutputStream();
            if (out == nullptr) return false;
            std::unique_ptr<AudioFormatWriter> writer (wav.createWriterFor (out.get(), rate, rec->numChannels,
                                                                            (int) jmin (32u, rec->bitsPerSample), {}, 0));
            if (writer == nullptr) { out.reset(); temp.deleteFile(); return false; }
            out.release();

            // The capture sits in song time: take exactly the stretch that ends where the take begins
            // (outside the capture the reader gives silence).
            auto from = (int64) std::llround ((pos.getStart().inSeconds() - lead.seconds - lead.fileStart) * rate);
            if (! writer->writeFromAudioReader (*pre, from, leadSamples) || ! writer->writeFromAudioReader (*rec, 0, -1))
            {
                writer.reset();
                temp.deleteFile();
                return false;
            }
        }
        {
            WavAudioFormat wav;   // only replace the take once the new file is known to be whole
            std::unique_ptr<AudioFormatReader> check (wav.createReaderFor (temp.createInputStream().release(), true));
            if (check == nullptr || check->lengthInSamples != total) { check.reset(); temp.deleteFile(); return false; }
        }

        te::AudioFile audio (engine, file);
        engine.getAudioFileManager().releaseFile (audio);
        if (! temp.replaceFileIn (file)) { temp.deleteFile(); return false; }
        engine.getAudioFileManager().forceFileUpdate (audio);
        clip.sourceMediaChanged();
        pos.offset = pos.offset + te::TimeDuration::fromSeconds ((double) leadSamples / rate);
        clip.setPosition (pos);
        return true;
    }

    int SessionController::firstFreeLane (te::AudioTrack& track, te::TimeRange range, const te::Clip* except)
    {
        int lane = 0;
        for (auto* c : track.getClips())
            if (c != except && takeLaneOf (*c) >= 0 && c->getPosition().time.overlaps (range))
                lane = jmax (lane, takeLaneOf (*c) + 1);
        return lane;
    }

    SessionController::LiveLoop SessionController::liveLoop (te::AudioTrack& track)
    {
        LiveLoop live;
        if (! take.active || ! take.loop || ! isRecording() || ! isRecTrack (track) || ! isArmed (track)) return live;
        auto range = edit->getTransport().getLoopRange();
        auto* context = edit->getTransport().getCurrentPlaybackContext();
        if (context == nullptr || range.getLength().inSeconds() <= 0.0) return live;

        live.active = true;
        live.base = take.loopBase;
        live.start = range.getStart().inSeconds();
        live.length = range.getLength().inSeconds();
        live.elapsed = jmax (0.0, context->getUnloopedPosition().inSeconds() - live.start);   // 0 during the count-in
        live.passes = 1 + (int) (live.elapsed / live.length);
        return live;
    }

    void SessionController::finishTakes()
    {
        if (! take.active || edit == nullptr || isRecording()) return;
        auto done = std::move (take);
        take = {};

        auto& dm = engine.getDeviceManager();
        dm.setCpuLimitBeforeMuting (done.cpuLimit);
        auto dropouts = dm.deviceManager.getXRunCount() - done.xruns;

        Array<te::Clip::Ptr> made;
        for (auto* t : getTracks())
            for (auto* c : t->getClips())
                if (! done.clipsBefore.contains (c->itemID)) made.add (c);

        String message;
        for (auto& lead : done.leadIns)
        {
            for (auto& c : made)
                if (auto* w = dynamic_cast<te::WaveAudioClip*> (c.get()))
                    if (w->getClipTrack() != nullptr && w->getClipTrack()->itemID == lead.track
                         && std::abs (w->getPosition().getStart().inSeconds() - done.start) < 0.05 && addLeadIn (*w, lead))
                    {
                        lead.file.deleteFile();   // it is inside the take now
                        message = "Drag the take's left edge to the left to bring back the " + String (lead.seconds, 1) + " s before you pressed record.";
                        break;
                    }
        }

        // Loop recording: every pass is its own take lane under REC.
        if (auto* rec = getRecTrack(); rec != nullptr && done.loop)
        {
            int lanes = 0;
            for (auto& c : made)
            {
                if (c->getClipTrack() != rec || takeLaneOf (*c) >= 0) continue;
                if (takeFiles (*c).size() > 1)
                    lanes = jmax (lanes, explodeTakes (*c));
                else
                {
                    for (auto* old : laneClips (*rec))
                        if (old->getPosition().time.overlaps (c->getPosition().time)) old->setMuted (true);
                    setTakeLane (*c, done.loopBase);
                }
            }
            if (lanes > 1)
                message = String (lanes) + " takes on their own lanes under REC; the newest plays, the rest are muted. Select a take and Cmd+M mutes/unmutes it, "
                          "[ and ] switch takes at the playhead, Cmd+E or the cut tool cuts, and you can drag pieces between lanes or onto a vocal track.";
        }

        if (dropouts > 0)
            message = "The Mac couldn't keep up " + String (dropouts) + (dropouts == 1 ? " time" : " times")
                      + " during this take, so listen for small gaps. A larger buffer or Tracking Mode helps.";
        if (message.isNotEmpty() && onMessage) onMessage (message);
        notifyChanged();
    }

    void SessionController::stopTransport()
    {
        auto& transport = edit->getTransport();
        auto wasRecording = transport.isRecording();
        auto startedAt = wasRecording ? playStartPosition                 // the clicked position, not the pre-roll start
                                      : transport.getTimeWhenStarted();
        transport.stop (false, false);

        finishTakes();

        // Count-in is for recording only; plain playback starts right away.
        edit->setCountInMode (te::Edit::CountIn::none);

        // Back to where playback/recording started (Pro Tools style), unless switched off.
        // Set it again once Tracktion has finished its own stop handling.
        if (recordOptions.returnToStart)
        {
            transport.setPosition (startedAt);
            MessageManager::callAsync ([a = alive, this, startedAt]
            {
                if (a->load() && ! edit->getTransport().isPlaying())
                    edit->getTransport().setPosition (startedAt);
            });
        }

        sendChangeMessage();
    }

    //==========================================================================
    static const Identifier frozenProp ("mixchiveFrozen"), freezeClipProp ("mixchiveFreezeClip"), wasEnabledProp ("mixchiveWasEnabled");

    bool SessionController::isFrozen (te::AudioTrack& t)   { return (bool) t.state[frozenProp]; }
    bool SessionController::isFreezeClip (te::Clip& c)     { return (bool) c.state[freezeClipProp]; }

    // Which tracks a render includes. (Tracktion 3.2's te::toBitSet sets a bit for every track in
    // the edit, not just the ones passed in, so stems and frozen tracks came out as the whole mix.)
    static BigInteger renderSetFor (te::Edit& e, const Array<te::Track*>& tracks)
    {
        BigInteger bits;
        auto all = te::getAllTracks (e);
        for (auto* t : tracks)
            if (auto index = all.indexOf (t); index >= 0)
                bits.setBit (index);
        return bits;
    }

    // A track inside a bus only reaches the output through that bus, so rendering it alone gives
    // silence. This renders it with its buses, but with every other track in them muted and the
    // buses' own plugins, sends, fader and pan out of the way; everything is put back afterwards.
    struct SoloThroughBuses
    {
        SoloThroughBuses (SessionController& sc, te::AudioTrack& t) : session (sc)
        {
            renderSet.add (&t);
            for (auto* bus = t.getParentFolderTrack(); bus != nullptr; bus = bus->getParentFolderTrack())
            {
                renderSet.add (bus);
                for (auto p : session.getInsertsFor (bus))
                    if (p->isEnabled()) { p->setEnabled (false); disabled.add (p); }
                for (auto* send : session.getSends (bus))
                    if (send->isEnabled()) { send->setEnabled (false); disabled.add (send); }
                if (auto* vol = bus->getVolumePlugin())
                {
                    volumes.add ({ vol, vol->getVolumeDb(), vol->getPan() });
                    vol->setVolumeDb (0.0f);
                    vol->setPan (0.0f);
                }
                if (bus->isMuted (false)) { bus->setMute (false); unmuted.add (bus); }
            }
            if (renderSet.size() > 1)
                for (auto* other : te::getAudioTracks (t.edit))
                    if (other != &t && other->isAChildOf (*renderSet.getLast()) && ! other->isMuted (false))
                        { other->setMute (true); muted.add (other); }
        }

        ~SoloThroughBuses()
        {
            for (auto* m : muted) m->setMute (false);
            for (auto* m : unmuted) m->setMute (true);
            for (auto* p : disabled) p->setEnabled (true);
            for (auto& v : volumes) { v.plugin->setVolumeDb (v.db); v.plugin->setPan (v.pan); }
        }

        SessionController& session;
        Array<te::Track*> renderSet, muted, unmuted;
        Array<te::Plugin*> disabled;
        struct Saved { te::VolumeAndPanPlugin* plugin; float db, pan; };
        Array<Saved> volumes;
    };

    // Renders a track's clips through its inserts, without fader, pan or sends.
    File SessionController::renderTrackInserts (te::AudioTrack& t, const String& suffix, String& error)
    {
        auto folder = audioFilesFolder();
        folder.createDirectory();
        auto file = folder.getNonexistentChildFile (File::createLegalFileName (t.getName()) + "_" + suffix, ".wav");

        auto* vol = t.getVolumePlugin();
        auto savedDb = vol != nullptr ? vol->getVolumeDb() : 0.0f;
        auto savedPan = vol != nullptr ? vol->getPan() : 0.0f;
        auto wasMuted = t.isMuted (false);
        Array<te::Plugin*> disabledSends;
        for (auto* s : getSends (&t))
            if (s->isEnabled()) { s->setEnabled (false); disabledSends.add (s); }
        if (vol != nullptr) { vol->setVolumeDb (0.0f); vol->setPan (0.0f); }
        t.setMute (false);

        SoloThroughBuses solo (*this, t);
        te::Renderer::Parameters r (*edit);
        r.tracksToDo = renderSetFor (*edit, solo.renderSet);
        r.destFile = file;
        r.audioFormat = engine.getAudioFileFormatManager().getWavFormat();
        r.bitDepth = 32;
        r.blockSizeForAudio = jmax (64, engine.getDeviceManager().getBlockSize());
        r.sampleRateForAudio = renderSampleRate();
        r.time = { te::TimePosition(), t.getLengthIncludingInputTracks() };
        r.usePlugins = true;
        r.useMasterPlugins = false;
        r.canRenderInMono = false;

        File rendered;
        {
            // Rendering must not share plugins with live playback: detach, render, reattach.
            const te::Edit::ScopedRenderStatus rendering (*edit, true);   // see renderTracks
            rendered = te::Renderer::renderToFile ("Rendering " + t.getName(), r);
        }

        for (auto* s : disabledSends) s->setEnabled (true);
        if (vol != nullptr) { vol->setVolumeDb (savedDb); vol->setPan (savedPan); }
        t.setMute (wasMuted);

        if (! rendered.existsAsFile())
            error = "Couldn't render " + t.getName() + ".";
        return rendered;
    }

    void SessionController::setFrozen (te::AudioTrack& t, bool shouldFreeze)
    {
        if (shouldFreeze == isFrozen (t))
            return;

        if (shouldFreeze)
        {
            if (t.getClips().isEmpty())
                return;

            String error;
            auto file = renderTrackInserts (t, "Freeze", error);
            if (! file.existsAsFile())
                return;

            beginAction ("Freeze " + t.getName());
            for (auto* c : t.getClips())
                c->setMuted (true);

            // Plugins switch off (and leave the audio graph); remember which were on.
            for (auto p : getInsertsFor (&t))
            {
                p->state.setProperty (wasEnabledProp, p->isEnabled(), nullptr);
                p->setEnabled (false);
            }

            te::AudioFile af (engine, file);
            if (auto clip = t.insertWaveClip (t.getName() + " (frozen)", file,
                                              { { te::TimePosition(), te::TimeDuration::fromSeconds (af.getLength()) }, {} }, false))
            {
                clip->getSourceFileReference().setToDirectFileReference (file, false);
                clip->state.setProperty (freezeClipProp, true, nullptr);
            }

            t.state.setProperty (frozenProp, true, nullptr);
        }
        else
        {
            beginAction ("Unfreeze " + t.getName());
            for (int i = t.getClips().size(); --i >= 0;)
            {
                auto* c = t.getClips()[i];
                if (isFreezeClip (*c)) c->removeFromParent();
                else                    c->setMuted (false);
            }

            for (auto p : getInsertsFor (&t))
                if (p->state.hasProperty (wasEnabledProp))
                {
                    p->setEnabled ((bool) p->state[wasEnabledProp]);
                    p->state.removeProperty (wasEnabledProp, nullptr);
                }

            t.state.removeProperty (frozenProp, nullptr);
        }

        sendChangeMessage();
    }

    bool SessionController::commitTrack (te::AudioTrack& t, String& error)
    {
        if (t.getClips().isEmpty())
        {
            error = "Nothing to commit: " + t.getName() + " has no audio.";
            return false;
        }
        if (isFrozen (t))
            setFrozen (t, false);

        auto rendered = renderTrackInserts (t, "Commit", error);
        if (! rendered.existsAsFile())
            return false;

        // Replace the clips with the printed audio and remove the inserts (one undo step).
        beginAction ("Commit " + t.getName());
        for (int i = t.getClips().size(); --i >= 0;)
            t.getClips()[i]->removeFromParent();
        for (auto p : getInsertsFor (&t))
        {
            for (auto input : { true, false })
                if (auto* stage = stageFor (*p, input))
                    stage->deleteFromParent();
            p->deleteFromParent();
        }

        te::AudioFile af (engine, rendered);
        if (auto clip = t.insertWaveClip (t.getName() + " (committed)", rendered,
                                          { { te::TimePosition(), te::TimeDuration::fromSeconds (af.getLength()) }, {} }, false))
            clip->getSourceFileReference().setToDirectFileReference (rendered, false);
        sendChangeMessage();
        return true;
    }

    //==========================================================================
    int SessionController::trackingBufferFor (const Array<int>& available, int current, int preferred)
    {
        if (current <= preferred || available.isEmpty())
            return current;              // already low: leave it
        for (auto size : available)      // ascending: the first one at or above 128
            if (size >= preferred)
                return size;
        return available.getLast();
    }

    static const Identifier keepInTrackingProp ("mixchiveKeepInTracking");
    static constexpr int heavyChain = 4;

    static bool isWetEffect (const String& name)
    {
        auto n = name.toLowerCase();
        for (auto* w : { "verb", "delay", "echo", "convol", "konvol", "plate", "hall", "room", "space" })
            if (n.contains (w)) return true;
        return false;
    }

    static bool isBackingName (const String& name)
    {
        auto n = name.toLowerCase();
        for (auto* w : { "double", "dub ", "dubs", "adlib", "ad-lib", "ad lib", "background", "backing", "bgv", "back voc", "harmon", "stack", "choir" })
            if (n.contains (w)) return true;
        return false;
    }

    static bool isBeatName (const String& name)
    {
        auto n = name.toLowerCase();
        return n.contains ("instrumental") || n.contains ("beat");
    }

    static bool isLeadVocalName (const String& name)
    {
        auto n = name.toLowerCase();
        return n.contains ("lead") || n.contains ("main vo");
    }

    bool SessionController::restsInTracking (te::Track& t)
    {
        // What you sing on, or sing to, keeps its sound.
        auto essential = [this] (te::Track& x)
        {
            auto* at = dynamic_cast<te::AudioTrack*> (&x);
            return isRecTrack (x) || (at != nullptr && isArmed (*at));
        };
        auto named = [] (te::Track& x, bool (*test) (const String&))
        {
            for (auto* p = &x; p != nullptr; p = p->getParentTrack())
                if (test (p->getName())) return true;
            return false;
        };
        if (isReturn (t) || essential (t)) return false;

        auto keeps = [&] (te::Track& x) { return ! named (x, isBackingName) && (named (x, isLeadVocalName) || named (x, isBeatName)); };
        if (auto* bus = dynamic_cast<te::FolderTrack*> (&t))
        {
            for (auto* kid : bus->getAllAudioSubTracks (true))
                if (essential (*kid) || keeps (*kid)) return false;   // your voice or the beat runs through it
        }
        if (named (t, isBackingName)) return true;
        if (keeps (t)) return false;

        int on = 0;
        for (auto p : getInsertsFor (&t))
            on += p->isEnabled() || isBypassedForTracking (*p) ? 1 : 0;
        return on >= heavyChain;
    }

    bool SessionController::isBypassedForTracking (te::Plugin& p)   { return (int) p.state[trackingBypassProp] > 0; }

    static bool clearTrackingMark (te::Plugin& p)
    {
        if (! SessionController::isBypassedForTracking (p)) return false;
        p.state.removeProperty (trackingBypassProp, nullptr);
        // Frozen while tracking: it stays off until you unfreeze, then comes back.
        auto* at = dynamic_cast<te::AudioTrack*> (p.getOwnerTrack());
        if (at != nullptr && (bool) at->state[frozenProp] && ! p.state[wasEnabledProp].isVoid())
            p.state.setProperty (wasEnabledProp, true, nullptr);
        else
            p.state.setProperty (te::IDs::enabled, true, nullptr);
        return true;
    }

    int SessionController::clearTrackingMarks (te::Edit& e)
    {
        int n = 0;
        auto sweep = [&n] (te::PluginList& list) { for (auto p : list.getPlugins()) n += clearTrackingMark (*p) ? 1 : 0; };
        for (auto* t : te::getAllTracks (e)) sweep (t->pluginList);
        sweep (e.getMasterPluginList());
        return n;
    }

    int SessionController::healTracking()
    {
        if (edit == nullptr || trackingMode) return 0;
        Array<te::Track*> owners { nullptr };
        owners.addArray (getMixerTracks());
        for (auto* t : owners)
            for (auto p : getInsertsFor (t))
                if (isBypassedForTracking (*p))
                    if (auto* out = stageFor (*p, false)) out->setCompensationDb (0.0f);
        return clearTrackingMarks (*edit);
    }

    void SessionController::insertToggledByUser (te::Plugin& p)
    {
        if (! isBypassedForTracking (p)) return;
        p.state.removeProperty (trackingBypassProp, nullptr);
        if (auto* out = stageFor (p, false)) out->setCompensationDb (0.0f);
    }

    static const Identifier chainOffProp ("kordChainOff");   // it was on when its whole chain was bypassed

    SessionController::ChainState SessionController::chainState (te::Track* t)
    {
        bool any = false;
        for (auto p : getInsertsFor (t))
        {
            if (p->isSynth()) continue;
            if (p->isEnabled()) return ChainState::on;
            any = true;
        }
        return any ? ChainState::off : ChainState::empty;
    }

    int SessionController::toggleChain (te::Track* t)
    {
        if (auto* at = dynamic_cast<te::AudioTrack*> (t); at != nullptr && isFrozen (*at)) return 0;
        auto state = chainState (t);
        if (state == ChainState::empty) return 0;

        auto name = t != nullptr ? t->getName() : String ("the master");
        beginAction ((state == ChainState::on ? "Bypass all plugins on " : "Plugins back on: ") + name);
        auto* um = &edit->getUndoManager();
        auto inserts = getInsertsFor (t);
        int changed = 0;
        if (state == ChainState::on)
        {
            for (auto p : inserts)
                if (! p->isSynth() && p->isEnabled())
                {
                    p->state.setProperty (chainOffProp, true, um);
                    p->setEnabled (false);
                    ++changed;
                }
        }
        else
        {
            bool marked = false;
            for (auto p : inserts) marked |= (bool) p->state[chainOffProp];
            for (auto p : inserts)
            {
                if (p->isSynth() || (marked && ! (bool) p->state[chainOffProp])) continue;   // it was off before, so it stays off
                p->state.removeProperty (chainOffProp, um);
                if (isBypassedForTracking (*p)) { if (! marked) insertToggledByUser (*p); else continue; }
                p->setEnabled (true);
                ++changed;
            }
        }
        sendChangeMessage();
        return changed;
    }

    Array<te::Plugin*> SessionController::switchedOffInserts()
    {
        Array<te::Plugin*> off;
        Array<te::Track*> owners;
        owners.addArray (getMixerTracks());
        owners.add (nullptr);
        for (auto* t : owners)
        {
            if (auto* at = dynamic_cast<te::AudioTrack*> (t); at != nullptr && isFrozen (*at)) continue;
            for (auto p : getInsertsFor (t))
                if (! p->isEnabled() && ! isBypassedForTracking (*p)) off.add (p);
        }
        return off;
    }

    int SessionController::switchOnInserts()
    {
        auto off = switchedOffInserts();
        if (off.isEmpty()) return 0;
        beginAction ("Switch plugins on");
        for (auto* p : off) p->setEnabled (true);
        notifyChanged();
        return off.size();
    }

    bool SessionController::keepsOnInTracking (te::Plugin& p) const
    {
        auto v = p.state[keepInTrackingProp];
        if (! v.isVoid())
            return (bool) v;
        // Pitch correction stays on by default: singing without it sounds different.
        auto n = p.getName().toLowerCase();
        return n.contains ("auto-tune") || n.contains ("autotune") || n.contains ("antares") || n.contains ("melodyne");
    }

    void SessionController::setKeepOnInTracking (te::Plugin& p, bool keep)
    {
        beginAction (keep ? "Keep on in Tracking Mode" : "Bypass in Tracking Mode");
        p.state.setProperty (keepInTrackingProp, keep, &edit->getUndoManager());
    }

    std::optional<float> SessionController::learnedGainDb (te::Plugin& p)
    {
        auto* in = stageFor (p, true);
        auto* out = stageFor (p, false);
        if (in == nullptr || out == nullptr)
            return std::nullopt;

        auto pin = in->getAveragePower(), pout = out->getAveragePower();
        if (pin > 1.0e-7)   // above about -70 dBFS: it has heard real audio
        {
            auto db = jlimit (-18.0f, 18.0f, (float) (10.0 * std::log10 (jmax (1.0e-12, pout) / pin)));
            out->state.setProperty (GainStagePlugin::learnedGainProp, db, nullptr);   // remembered with the session
            return db;
        }
        auto stored = out->state[GainStagePlugin::learnedGainProp];
        if (! stored.isVoid())
            return (float) stored;
        return std::nullopt;
    }

    String SessionController::setTrackingMode (bool on)
    {
        auto& dm = engine.getDeviceManager().deviceManager;
        StringArray changed;

        if (on && ! trackingMode)
        {
            if (auto* device = dm.getCurrentAudioDevice())
            {
                // 128 samples (about 3 ms at 48 kHz) is low enough to sing to and still leaves a full
                // vocal chain CPU headroom. The very smallest sizes (16-64) make heavy chains drop
                // out, and dropouts crackle like distortion.
                bufferBeforeTracking = device->getCurrentBufferSizeSamples();
                auto target = trackingBufferFor (device->getAvailableBufferSizes(), bufferBeforeTracking, audioprefs::get().trackingBuffer);
                if (target != bufferBeforeTracking)
                {
                    auto setup = dm.getAudioDeviceSetup();
                    setup.bufferSize = target;
                    dm.setAudioDeviceSetup (setup, true);
                    changed.add ("buffer " + String (bufferBeforeTracking) + " -> " + String (target));
                }
            }

            // Two reasons to switch a plugin off while you track:
            //   1. it adds noticeable latency (lookahead, linear phase, The God Particle), except what you keep
            //      on (Auto-Tune by default);
            //   2. it sits on a chain that can rest (doubles, adlibs, backing vocals, heavy chains).
            // Bypassed plugins leave the audio path completely, so this lowers both delay and CPU load. Each
            // one's level change is made up on its output trim, measured while it ran, so nothing jumps in level.
            auto rate = dm.getCurrentAudioDevice() != nullptr ? dm.getCurrentAudioDevice()->getCurrentSampleRate() : 48000.0;
            auto limit = jmax (1, roundToInt (audioprefs::get().trackingBypassMs * rate / 1000.0));
            Array<te::Track*> owners { nullptr };
            owners.addArray (getMixerTracks());
            StringArray kept, unmeasured, resting;
            for (auto* t : owners)
            {
                auto rests = t != nullptr && restsInTracking (*t);
                int restedHere = 0;
                for (auto p : getInsertsFor (t))
                {
                    if (! p->isEnabled() || p->isSynth()) continue;
                    auto slow = latencySamples (*p) >= limit || p->getName().containsIgnoreCase ("God Particle");
                    if (! slow && ! rests) continue;
                    // On a resting chain only your own "Keep on in Tracking Mode" counts, not the Auto-Tune default.
                    if (rests ? (bool) p->state[keepInTrackingProp] : keepsOnInTracking (*p))
                    {
                        kept.addIfNotAlreadyThere (p->getName());
                        continue;
                    }
                    auto made = learnedGainDb (*p);
                    p->state.setProperty (trackingBypassProp, slow ? 1 : 2, nullptr);
                    p->state.setProperty (te::IDs::enabled, false, nullptr);   // not an undo step
                    if (auto* out = stageFor (*p, false))
                    {
                        // A reverb or delay on a return: without it the dry vocal would come through, so it goes silent.
                        auto effect = t != nullptr && isReturn (*t) && isWetEffect (p->getName());
                        out->setCompensationDb (effect ? -200.0f : made.value_or (0.0f));
                    }
                    if (rests) { ++restedHere; continue; }
                    if (! made) unmeasured.addIfNotAlreadyThere (p->getName());
                    changed.add (p->getName() + (made && std::abs (*made) >= 0.1f ? " (level kept: " + String (*made > 0 ? "+" : "") + String (*made, 1) + " dB)" : String()));
                }
                if (restedHere > 0) resting.add (t->getName());
            }
            if (! resting.isEmpty())
                changed.insert (0, "resting: " + resting.joinIntoString (", "));

            // Freeze the level learning while plugins are off (otherwise it would learn "no change").
            for (auto* t : owners)
                for (auto p : getInsertsFor (t))
                    for (auto input : { true, false })
                        if (auto* st = stageFor (*p, input))
                            st->setLearning (false);

            if (! kept.isEmpty())
                changed.add ("kept on: " + kept.joinIntoString (", "));
            if (! unmeasured.isEmpty())
                changed.add ("not measured yet (play the song once without Tracking Mode): " + unmeasured.joinIntoString (", "));

            trackingMode = true;
        }
        else if (! on && trackingMode)
        {
            trackingMode = false;
            auto restored = healTracking();
            Array<te::Track*> owners { nullptr };
            owners.addArray (getMixerTracks());
            for (auto* t : owners)
                for (auto p : getInsertsFor (t))
                    for (auto input : { true, false })
                        if (auto* st = stageFor (*p, input))
                            st->setLearning (true);
            changed.add ("restored " + String (restored) + " plugin(s)");

            if (bufferBeforeTracking > 0)
            {
                auto setup = dm.getAudioDeviceSetup();
                setup.bufferSize = bufferBeforeTracking;
                dm.setAudioDeviceSetup (setup, true);
                changed.add ("buffer back to " + String (bufferBeforeTracking));
            }
        }

        sendChangeMessage();
        return changed.joinIntoString (", ");
    }
}

namespace mixchive
{
    using namespace juce;

    static const Identifier recTrackProp ("mixchiveRecTrack");

    //==========================================================================
    te::AudioTrack* SessionController::getRecTrack()
    {
        for (auto* t : getTracks())
            if (t->state[recTrackProp])
                return t;
        return nullptr;
    }

    bool SessionController::isRecTrack (te::Track& t)   { return (bool) t.state[recTrackProp]; }

    void SessionController::ensureRecTrack()
    {
        if (getRecTrack() != nullptr)
        {
            placeRecTrack();
            return;
        }
        if ((bool) edit->state["kordNoRec"])
            return;   // you removed it from this session
        createRecTrack();
        edit->getUndoManager().clearUndoHistory();
    }

    void SessionController::createRecTrack()
    {
        auto track = edit->insertNewAudioTrack (te::TrackInsertPoint (nullptr, nullptr), nullptr);
        if (track == nullptr)
            return;

        track->setName ("REC");
        track->setColour (theme::trackPalette()[theme::colours::red]);
        track->state.setProperty (recTrackProp, true, nullptr);
        placeRecTrack();
    }

    // REC sits right under the instrumental (or at the top if there isn't one).
    void SessionController::placeRecTrack()
    {
        auto* rec = getRecTrack();
        if (rec == nullptr)
            return;

        te::Track* instrumental = nullptr;
        for (auto* t : te::getTopLevelTracks (*edit))
            if ((t->isFolderTrack() || t->isAudioTrack()) && t != rec
                 && (t->getName().containsIgnoreCase ("instrumental") || t->getName().containsIgnoreCase ("beat")))
            {
                instrumental = t;
                break;
            }

        auto top = te::getTopLevelTracks (*edit);
        Array<te::Track*> visible;
        for (auto* t : top)
            if (t->isFolderTrack() || t->isAudioTrack())
                visible.add (t);

        auto wanted = instrumental != nullptr ? visible.indexOf (instrumental) + 1 : 0;
        if (visible.indexOf (rec) != wanted)
            edit->moveTrack (rec, te::TrackInsertPoint (nullptr, instrumental));
    }

    te::LevelMeasurer* SessionController::inputMeterFor (te::AudioTrack& t)
    {
        if (auto* inst = instanceFor (t))
            return &inst->getInputDevice().levelMeasurer;
        return nullptr;
    }

    // Loop-recording takes as files, in recording order (the first pass has no "_take_N" suffix).
    Array<File> SessionController::takeFiles (te::Clip& clip)
    {
        Array<File> files;
        auto takes = clip.state.getChildWithName (te::IDs::TAKES);
        for (int i = 0; i < takes.getNumChildren(); ++i)
        {
            auto take = takes.getChild (i);
            te::SourceFileReference ref (clip.edit, take, te::IDs::source);
            files.addIfNotAlreadyThere (ref.getFile());
        }

        std::sort (files.begin(), files.end(), [] (const File& a, const File& b)
                   { return a.getFileNameWithoutExtension().compareNatural (b.getFileNameWithoutExtension()) < 0; });
        return files;
    }

    int SessionController::currentTakeIndex (te::Clip& clip)
    {
        if (auto* w = dynamic_cast<te::WaveAudioClip*> (&clip))
            return takeFiles (clip).indexOf (w->getOriginalFile());
        return -1;
    }

    te::Clip::Ptr SessionController::sendClipTo (te::Clip& clip, te::AudioTrack& target)
    {
        beginAction ("Send to " + target.getName());
        te::Clip::Ptr keep (&clip);
        clip.moveTo (target);
        selectedTrackID = target.itemID;
        cutUnder ({ te::Clip::Ptr (&clip) });
        notifyChanged();
        return keep;
    }

    // Plays a different take: the clip simply points at that take's audio file.
    static void useTakeFile (te::Clip& clip, const File& file)
    {
        if (auto* w = dynamic_cast<te::WaveAudioClip*> (&clip))
            w->getSourceFileReference().setToDirectFileReference (file, false);
    }

    void SessionController::chooseTake (te::Clip& clip, int takeIndex)
    {
        auto files = takeFiles (clip);
        if (! isPositiveAndBelow (takeIndex, files.size()))
            return;

        beginAction ("Choose take " + String (takeIndex + 1));
        useTakeFile (clip, files[takeIndex]);
        sendChangeMessage();
    }

    static void removeTakeFile (te::Clip& clip, const File& file, juce::UndoManager* um)
    {
        auto takes = clip.state.getChildWithName (te::IDs::TAKES);
        for (int i = takes.getNumChildren(); --i >= 0;)
        {
            auto take = takes.getChild (i);
            te::SourceFileReference ref (clip.edit, take, te::IDs::source);
            if (ref.getFile() == file)
                takes.removeChild (i, um);
        }
    }

    te::Clip::Ptr SessionController::placeTakePiece (te::Clip& recClip, int takeIndex, double from, double to, te::AudioTrack& target, double at)
    {
        auto files = takeFiles (recClip);
        if (! isPositiveAndBelow (takeIndex, files.size()) || ! files[takeIndex].existsAsFile() || to - from < 0.01)
            return {};

        // Every take (and every comp piece) shares the recording's timeline: the file's 0 is where the
        // recording started, so the offset into the file follows from this clip's own start and offset.
        auto pos = recClip.getPosition();
        auto fileOffset = pos.getOffset().inSeconds() + (from - pos.getStart().inSeconds());
        if (fileOffset < 0.0)
        {
            at -= fileOffset;
            from -= fileOffset;
            fileOffset = 0.0;
        }

        beginAction ("Paste take " + String (takeIndex + 1) + " piece");
        te::ClipPosition cp { { te::TimePosition::fromSeconds (jmax (0.0, at)), te::TimeDuration::fromSeconds (to - from) },
                              te::TimeDuration::fromSeconds (fileOffset) };
        auto made = target.insertWaveClip (target.getName() + " T" + String (takeIndex + 1), files[takeIndex], cp, false);
        if (made == nullptr)
            return {};
        made->getSourceFileReference().setToDirectFileReference (files[takeIndex], false);
        made->setFadeIn (te::TimeDuration::fromSeconds (0.01));
        made->setFadeOut (te::TimeDuration::fromSeconds (0.01));
        cutUnder ({ te::Clip::Ptr (made.get()) });
        selectedTrackID = target.itemID;
        notifyChanged();
        return made.get();
    }

    int SessionController::takeLaneOf (const te::Clip& c)
    {
        return (int) c.state.getProperty ("mixchiveTakeLane", -1);
    }

    void SessionController::setTakeLane (te::Clip& c, int lane)
    {
        if (lane < 0) c.state.removeProperty ("mixchiveTakeLane", &edit->getUndoManager());
        else          c.state.setProperty ("mixchiveTakeLane", lane, &edit->getUndoManager());
    }

    int SessionController::explodeTakes (te::Clip& loopClip)
    {
        auto files = takeFiles (loopClip);
        auto* at = dynamic_cast<te::AudioTrack*> (loopClip.getClipTrack());
        if (files.size() < 2 || at == nullptr) return 0;

        auto pos = loopClip.getPosition();
        // Takes recorded over an earlier set of lanes go below them; the older ones are muted.
        auto base = firstFreeLane (*at, pos.time, &loopClip);
        for (auto* c : at->getClips())
            if (c != &loopClip && takeLaneOf (*c) >= 0 && c->getPosition().time.overlaps (pos.time))
                c->setMuted (true);

        // You usually stop somewhere in a pass: that take ends where its audio ends. When it's only a
        // second or less, the last full take plays instead.
        auto lengthOf = [&] (int k) { return te::AudioFile (engine, files[k]).getLength(); };
        auto playing = files.size() - 1;
        if (lengthOf (playing) < 1.0) --playing;

        auto name = loopClip.getName().upToLastOccurrenceOf (" take", false, true);
        if (name.isEmpty()) name = at->getName();
        te::Clip::Ptr keep (&loopClip);
        for (int k = 0; k < files.size(); ++k)
        {
            if (! files[k].existsAsFile()) continue;
            auto own = pos;
            if (auto left = lengthOf (k) - pos.getOffset().inSeconds(); left > 0.0 && left < pos.getLength().inSeconds())
                own.time = own.time.withEnd (pos.getStart() + te::TimeDuration::fromSeconds (left));
            if (auto made = at->insertWaveClip (name + " take " + String (k + 1), files[k], own, false))
            {
                made->getSourceFileReference().setToDirectFileReference (files[k], false);
                made->setMuted (k != playing);   // the newest plays
                setTakeLane (*made, base + k);
            }
        }
        loopClip.removeFromParent();
        notifyChanged();
        return files.size();
    }

    int SessionController::flipLaneTakeAt (te::AudioTrack& track, double seconds, int direction)
    {
        auto t = te::TimePosition::fromSeconds (seconds);
        Array<te::Clip*> here;
        for (auto* c : track.getClips())
            if (takeLaneOf (*c) >= 0 && c->getPosition().time.contains (t))
                here.add (c);
        if (here.isEmpty()) return -1;
        std::sort (here.begin(), here.end(), [] (auto* a, auto* b) { return takeLaneOf (*a) < takeLaneOf (*b); });

        int now = -1;
        for (int i = 0; i < here.size(); ++i) if (! here[i]->isMuted()) { now = i; break; }
        auto next = now < 0 ? (direction > 0 ? 0 : here.size() - 1) : (now + direction + here.size()) % here.size();
        beginAction ("Switch take");
        for (int i = 0; i < here.size(); ++i)
            here[i]->setMuted (i != next);
        notifyChanged();
        return takeLaneOf (*here[next]);
    }

    int SessionController::toggleClipMute (const Array<te::Clip::Ptr>& clips)
    {
        if (clips.isEmpty()) return 0;
        // Mixed selection: mute them all first (like Logic); all muted: unmute them all.
        bool allMuted = true;
        for (auto& c : clips) allMuted &= c->isMuted();
        beginAction (allMuted ? "Unmute clips" : "Mute clips");
        for (auto& c : clips) c->setMuted (! allMuted);
        notifyChanged();
        return allMuted ? 0 : clips.size();
    }

    int SessionController::flipTake (te::Clip& clip, int direction)
    {
        auto count = takeFiles (clip).size();
        if (count < 2) return -1;
        auto now = jmax (0, currentTakeIndex (clip));
        auto next = (now + direction + count) % count;
        chooseTake (clip, next);
        return next;
    }

    te::Clip::Ptr SessionController::sendTakeTo (te::Clip& recClip, int takeIndex, te::AudioTrack& target)
    {
        auto files = takeFiles (recClip);
        if (! isPositiveAndBelow (takeIndex, files.size()) || ! files[takeIndex].existsAsFile())
            return {};

        auto file = files[takeIndex];
        auto wasPlaying = currentTakeIndex (recClip) == takeIndex;
        beginAction ("Send take " + String (takeIndex + 1) + " to " + target.getName());

        // Same position and offset as the take on the REC track
        auto made = target.insertWaveClip (target.getName() + " take " + String (takeIndex + 1), file, recClip.getPosition(), false);
        if (made != nullptr) made->getSourceFileReference().setToDirectFileReference (file, false);

        if (made != nullptr && &target != recClip.getClipTrack()) cutUnder ({ te::Clip::Ptr (made.get()) });

        // Take it off the REC track so it isn't heard twice.
        te::Clip::Ptr keep (&recClip);
        if (files.size() <= 1)
        {
            recClip.removeFromParent();
        }
        else
        {
            removeTakeFile (recClip, file, &edit->getUndoManager());
            if (wasPlaying)
                useTakeFile (recClip, takeFiles (recClip)[0]);
        }

        selectedTrackID = target.itemID;
        notifyChanged();
        return made.get();
    }

    //==========================================================================
    String SessionController::setUpBeat (te::Clip& clip, const File& f)
    {
        auto info = beat::parseName (f.getFileNameWithoutExtension());
        StringArray done;

        if (info.title.isNotEmpty() && info.title != f.getFileNameWithoutExtension())
        {
            clip.setName (info.title);
            done.add ("\"" + info.title + "\"");
        }

        // Start on the first sound, so bar 1 is where the beat comes in.
        auto silence = beat::leadingSilenceSeconds (f);
        if (silence > 0.01 && silence < 3.0)
        {
            auto start = clip.getPosition().getStart();
            clip.setStart (start + te::TimeDuration::fromSeconds (silence), true, false);
            clip.setStart (start, false, true);
            done.add ("trimmed " + String (silence, 2) + " s of silence so it starts on bar 1");
        }

        if (info.bpm > 0.0)
        {
            if (edit->getTransport().isPlaying())
            {
                pendingBpm = info.bpm;
                pendingBpmMessage = "Tempo set to " + String (info.bpm, info.bpm == std::round (info.bpm) ? 0 : 1) + " BPM from the beat's name.";
            }
            else
                setBpm (info.bpm);
            done.add (String (info.bpm, info.bpm == std::round (info.bpm) ? 0 : 1) + " BPM");
        }
        if (info.keyRoot >= 0)
        {
            setKey (info.keyRoot, info.minor);
            done.add (getKeyName());
        }

        auto needTempo = info.bpm <= 0.0, needKey = info.keyRoot < 0;
        if (needTempo || needKey)
            detectTempoAsync (f, needTempo, needKey);

        String fromName = info.bpm > 0.0 || info.keyRoot >= 0 ? " (tempo/key from the file name)" : String();
        auto message = "Beat set up: " + done.joinIntoString (", ") + fromName + ".";
        if (needTempo || needKey)
            message << " Listening for the " << (needTempo && needKey ? "tempo and key" : needTempo ? "tempo" : "key") << "...";
        return done.isEmpty() && ! needTempo && ! needKey ? String() : message;
    }

    void SessionController::detectTempoAsync (const File& beat, bool wantTempo, bool wantKey)
    {
        auto a = alive;
        auto& eng = engine;
        Thread::launch ([a, beat, &eng, this, wantTempo, wantKey]
        {
            AudioFormatManager fm;
            fm.registerBasicFormats();
            std::unique_ptr<AudioFormatReader> reader (fm.createReaderFor (beat));
            if (reader == nullptr) return;

            auto channels = (int) jmin (2u, reader->numChannels);
            te::TempoDetect detect (channels, reader->sampleRate);
            auto bpm = wantTempo ? detect.processReader (*reader) : 0.0f;
            auto sensible = wantTempo && detect.isBpmSensible();
            auto key = wantKey ? detectKey (beat) : std::pair<int, bool> { -1, false };
            ignoreUnused (eng);

            MessageManager::callAsync ([a, this, bpm, sensible, key, wantTempo, wantKey, name = beat.getFileName()]
            {
                if (! a->load()) return;
                if (wantKey && key.first >= 0)
                    setKey (key.first, key.second);
                auto keyText = wantKey && key.first >= 0 ? ", " + getKeyName() : String();
                if (! wantTempo)
                {
                    if (onMessage) onMessage (wantKey && key.first >= 0 ? "Beat key: " + getKeyName() + " (detected from " + name + ", a best guess: click the key to correct it)."
                                                                        : "Couldn't hear a clear key in " + name + ". Click the key to set it.");
                    return;
                }
                if (! sensible || bpm < 50.0f || bpm > 220.0f)
                {
                    if (onMessage) onMessage ("Couldn't detect a clear tempo in " + name + keyText + ". Drag or double-click the tempo to set it.");
                    return;
                }

                auto rounded = (double) roundToInt (bpm);
                pendingBpm = rounded;   // applied by the timer once playback is stopped
                pendingBpmMessage = "Beat: " + String ((int) rounded) + " BPM" + keyText + " (from " + name
                                    + ", a best guess: drag the tempo or click the key to correct it).";
                if (edit->getTransport().isPlaying() && onMessage)
                    onMessage ("Detected " + String ((int) rounded) + " BPM in " + name + ". It's applied when you stop playback.");
            });
        });
    }

    bool SessionController::bounceMix (File& result, String& error)
    {
        BounceOptions o;
        auto r = bounce (o, {});
        if (! r.files.isEmpty())
        {
            result = File (r.files[0]);
            return true;
        }
        error = r.problems.isEmpty() ? String ("The bounce failed.") : r.problems[0];
        return false;
    }

    File SessionController::lameExecutable()
    {
       #if JUCE_WINDOWS
        auto bundled = paths::helpersDir().getChildFile ("lame.exe");
       #else
        auto bundled = paths::helpersDir().getChildFile ("lame");
       #endif
        if (bundled.existsAsFile()) return bundled;
       #if JUCE_LINUX
        for (auto* p : { "/usr/bin/lame", "/usr/local/bin/lame" })
            if (File (p).existsAsFile()) return File (p);
       #endif
        return {};
    }

    bool SessionController::renderTracks (const Array<te::Track*>& tracks, bool usePlugins, bool useMaster,
                                          const File& dest, int bitDepth, te::TimeRange range, bool ringOut, double sampleRate)
    {
        te::Renderer::Parameters r (*edit);
        r.destFile = dest;
        r.audioFormat = engine.getAudioFileFormatManager().getWavFormat();
        r.bitDepth = bitDepth;
        r.blockSizeForAudio = jmax (64, engine.getDeviceManager().getBlockSize());
        r.sampleRateForAudio = sampleRate > 0 ? sampleRate : renderSampleRate();
        r.ditheringEnabled = bitDepth < 24;
        r.time = { te::TimePosition(), edit->getLength() + te::TimeDuration::fromSeconds (3.0) };   // reverb tails
        if (range.getLength().inSeconds() > 0.01)
            r.time = { range.getStart(), range.getEnd() + te::TimeDuration::fromSeconds (ringOut ? 3.0 : 0.0) };
        r.usePlugins = usePlugins;
        r.useMasterPlugins = useMaster;
        r.tracksToDo = renderSetFor (*edit, tracks);

        // Rendering must not share plugins with live playback. ScopedRenderStatus detaches playback
        // and marks the session as rendering for the whole job, so nothing that happens meanwhile
        // (an audio or MIDI device change, an input being opened) can reattach it and run the same
        // plugins on two threads at once. That corrupted memory. Playback is reattached afterwards.
        const te::Edit::ScopedRenderStatus rendering (*edit, true);
        return te::Renderer::renderToFile ("Bouncing " + dest.getFileNameWithoutExtension(), r).existsAsFile();
    }

    static float peakOf (const File& f)
    {
        AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> reader (fm.createReaderFor (f));
        if (reader == nullptr) return 0.0f;
        Range<float> levels[2];
        reader->readMaxLevels (0, reader->lengthInSamples, levels, (int) jmin (2u, reader->numChannels));
        return jmax (levels[0].getLength() > 0 ? jmax (std::abs (levels[0].getStart()), std::abs (levels[0].getEnd())) : 0.0f,
                     levels[1].getLength() > 0 ? jmax (std::abs (levels[1].getStart()), std::abs (levels[1].getEnd())) : 0.0f);
    }

    String SessionController::bounceName (te::TimeRange part)
    {
        auto base = isUntitled() ? String ("Untitled") : projectFile.getFileNameWithoutExtension();
        if (part.getLength().inSeconds() > 0.01)
        {
            auto bar = [this] (te::TimePosition t) { return edit->tempoSequence.toBarsAndBeats (t).bars + 1; };
            auto endBar = bar (part.getEnd() - te::TimeDuration::fromSeconds (0.001));
            base << " (bar " << bar (part.getStart()) << (endBar > bar (part.getStart()) ? "-" + String (endBar) : String()) << ")";
        }
        return base;
    }

    SessionController::BounceResult SessionController::bounce (const BounceOptions& o, std::function<void (const String&)> progress)
    {
        BounceResult result;
        auto say = [&] (const String& m) { if (progress) progress (m); };

        if (edit->getLength().inSeconds() <= 0.0)
        {
            result.problems.add ("Nothing to bounce yet.");
            return result;
        }

        using F = BounceOptions::Format;
        auto isMp3 = [] (F f) { return f == F::mp3_320 || f == F::mp3_192; };
        auto extOf = [&] (F f) { return f == F::aac256 ? String (".m4a") : isMp3 (f) ? String (".mp3") : String (".wav"); };

        Array<F> formats;   // one per file type, the main one first
        Array<F> asked { o.format };
        asked.addArray (o.also);
        for (auto f : asked)
        {
            bool have = false;
            for (auto g : formats) have |= extOf (g) == extOf (f);
            if (have) continue;
            if (isMp3 (f) && ! lameExecutable().existsAsFile())
            {
                result.problems.add ("MP3 needs the LAME encoder: run scripts/build-lame.sh once, then rebuild. WAV and AAC work now.");
                continue;
            }
            formats.add (f);
        }
        if (formats.isEmpty())
            return result;

        auto base = bounceName (o.range);
        auto custom = File::createLegalFileName (o.name.trim());
        // A fresh folder for every bounce (two in the same minute must not mix their files).
        result.folder = projectFile.getParentDirectory().getChildFile ("Bounces")
                            .getChildFile (File::createLegalFileName ((custom.isNotEmpty() ? custom : base) + " " + Time::getCurrentTime().formatted ("%Y-%m-%d %H.%M.%S")))
                            .getNonexistentSibling (false);
        result.folder.createDirectory();

        auto keepWav = false;
        auto bitDepth = 24;
        for (auto f : formats)
            if (extOf (f) == ".wav")
            {
                keepWav = true;
                bitDepth = f == F::wav32 ? 32 : f == F::wav16 ? 16 : 24;
            }

        // Render once to WAV, then make the other formats from it.
        auto produce = [&] (const File& folder, const String& name, std::function<bool (const File&)> render) -> bool
        {
            auto wav = folder.getChildFile (name + ".wav");
            if (! keepWav) wav = wav.getNonexistentSibling();
            if (! render (wav))
            {
                result.problems.add ("Couldn't render " + name);
                return false;
            }

            auto allGood = true, kept = keepWav;
            for (auto f : formats)
            {
                auto dest = folder.getChildFile (name + extOf (f));
                if (extOf (f) == ".wav") { result.files.add (dest.getFullPathName()); continue; }

                auto ok = false;
                if (f == F::aac256 && ! File ("/usr/bin/afconvert").existsAsFile())
                {
                    String why;
                    ok = encodeM4a (wav, dest, why);
                    if (! ok && ! kept)
                    {
                        dest.deleteFile();
                        auto stays = folder.getChildFile (name + ".wav");
                        if (wav != stays) wav.moveFileTo (stays);
                        wav = stays;
                        kept = true;
                        result.files.add (stays.getFullPathName());
                        result.problems.add ("Couldn't make " + dest.getFileName() + " (" + why + "): kept " + stays.getFileName() + " instead.");
                        continue;
                    }
                }
                else
                {
                    ChildProcess p;
                    StringArray args;
                    if (f == F::aac256)
                        args = { "/usr/bin/afconvert", "-f", "m4af", "-d", (o.sampleRate > 0 ? o.sampleRate : renderSampleRate()) > 48000.0 ? "aac@48000" : "aac",
                                 "-b", "256000", "-q", "127", wav.getFullPathName(), dest.getFullPathName() };
                    else
                        args = { lameExecutable().getFullPathName(), "--silent", "-b", f == F::mp3_320 ? "320" : "192",
                                 "-q", "0", wav.getFullPathName(), dest.getFullPathName() };
                    ok = p.start (args, 0) && p.waitForProcessToFinish (10 * 60 * 1000) && dest.existsAsFile();
                }

                if (ok) result.files.add (dest.getFullPathName());
                else  { result.problems.add ("Couldn't encode " + dest.getFileName()); allGood = false; }
            }
            if (! kept) wav.deleteFile();
            return allGood;
        };

        auto legal = [] (const String& n) { return File::createLegalFileName (n); };

        if (o.mix)
        {
            say ("Bouncing the mix...");
            produce (result.folder, custom.isNotEmpty() ? custom : legal (base + " - Mix"), [&] (const File& f)
            {
                return renderTracks (te::getAllTracks (*edit), true, true, f, bitDepth, o.range, o.ringOut, o.sampleRate);
            });
        }

        // Stems: every track with audio (REC only if it holds takes), returns excluded.
        Array<te::AudioTrack*> stemTracks;
        for (auto* t : getTracks())
            if (! isReturn (*t) && ! t->getClips().isEmpty())
                stemTracks.add (t);

        auto renderStem = [&] (te::AudioTrack& t, bool mixed, const File& f) -> bool
        {
            // Solo render of one track; inside a bus the track is rendered on its own (bus processing excluded).
            Array<te::Track*> tracks { &t };
            if (! renderTracks (tracks, mixed, false, f, bitDepth, o.range, o.ringOut, o.sampleRate))
                return false;

            if (peakOf (f) > 0.0f || ! mixed)
                return true;

            // Some graphs only produce audio for a nested track together with its bus: render the bus
            // with only this track audible and the bus's own processing switched off.
            auto* bus = t.getParentFolderTrack();
            if (bus == nullptr)
                return true;

            Array<te::Track*> muted;
            for (auto* sib : getTracks())
                if (sib != &t && sib->getParentFolderTrack() == bus && ! sib->isMuted (false))
                    { sib->setMute (true); muted.add (sib); }
            Array<te::Plugin*> bypassed;
            for (auto p : getInsertsFor (bus))
                if (p->isEnabled()) { p->setEnabled (false); bypassed.add (p); }
            auto* busVol = volumeFor (bus);
            auto db = busVol != nullptr ? busVol->getVolumeDb() : 0.0f;
            auto pan = busVol != nullptr ? busVol->getPan() : 0.0f;
            if (busVol != nullptr) { busVol->setVolumeDb (0.0f); busVol->setPan (0.0f); }

            auto ok = renderTracks ({ &t, bus }, true, false, f, bitDepth, o.range, o.ringOut, o.sampleRate);

            for (auto* m : muted) m->setMute (false);
            for (auto* p : bypassed) p->setEnabled (true);
            if (busVol != nullptr) { busVol->setVolumeDb (db); busVol->setPan (pan); }
            return ok;
        };

        if (o.stemsMixed)
        {
            auto folder = result.folder.getChildFile ("Stems (mixed)");
            folder.createDirectory();
            for (auto* t : stemTracks)
            {
                say ("Mixed stem: " + t->getName());
                produce (folder, legal (t->getName()), [&] (const File& f) { return renderStem (*t, true, f); });
            }
        }

        if (o.stemsDry)
        {
            auto folder = result.folder.getChildFile ("Stems (dry)");
            folder.createDirectory();
            for (auto* t : stemTracks)
            {
                say ("Dry stem: " + t->getName());
                produce (folder, legal (t->getName()), [&] (const File& f) { return renderStem (*t, false, f); });
            }
        }

        if (o.busStems)
        {
            auto folder = result.folder.getChildFile ("Bus stems");
            folder.createDirectory();
            for (auto* bus : getBuses())
            {
                Array<te::Track*> tracks { bus };
                bool hasAudio = false;
                for (auto* t : getTracks())
                    if (t->getParentFolderTrack() == bus)
                    {
                        tracks.add (t);
                        hasAudio |= ! t->getClips().isEmpty();
                    }
                if (! hasAudio) continue;

                say ("Bus stem: " + bus->getName());
                produce (folder, legal (bus->getName()), [&] (const File& f) { return renderTracks (tracks, true, false, f, bitDepth, o.range, o.ringOut, o.sampleRate); });
            }
        }

        say ("Done.");
        return result;
    }

    //==========================================================================
    static const Identifier autoFadeInProp ("mixchiveAutoFadeIn"), autoFadeOutProp ("mixchiveAutoFadeOut");

    void SessionController::updateCrossfades (te::AudioTrack& t)
    {
        Array<te::AudioClipBase*> clips;
        for (auto* c : t.getClips())
            if (auto* a = dynamic_cast<te::AudioClipBase*> (c))
                if (! a->isMuted())
                    clips.add (a);

        std::sort (clips.begin(), clips.end(), [] (te::AudioClipBase* a, te::AudioClipBase* b)
                   { return a->getPosition().getStart() < b->getPosition().getStart(); });

        std::map<te::AudioClipBase*, std::pair<double, bool>> wantIn, wantOut;   // length, isCrossfade

        for (int i = 0; i + 1 < clips.size(); ++i)
        {
            auto* prev = clips[i];
            auto* next = clips[i + 1];
            auto overlap = prev->getPosition().getEnd().inSeconds() - next->getPosition().getStart().inSeconds();

            if (overlap > 0.0005)
            {
                overlap = jmin (overlap, prev->getPosition().getLength().inSeconds(), next->getPosition().getLength().inSeconds());
                wantOut[prev] = { jmax (wantOut[prev].first, overlap), true };
                wantIn[next]  = { jmax (wantIn[next].first, overlap), true };
            }
            else if (std::abs (overlap) <= 0.0005)
            {
                if (wantOut[prev].first < 0.005) wantOut[prev] = { 0.005, false };
                if (wantIn[next].first < 0.005)  wantIn[next]  = { 0.005, false };
            }
        }

        for (auto* c : clips)
        {
            for (auto in : { true, false })
            {
                auto& prop = in ? autoFadeInProp : autoFadeOutProp;
                auto current = (in ? c->getFadeIn() : c->getFadeOut()).inSeconds();
                auto lastAuto = c->state.hasProperty (prop) ? (double) c->state[prop] : -1.0;
                auto managedByUs = lastAuto >= 0.0 && std::abs (current - lastAuto) < 1.0e-6;

                auto& want = in ? wantIn : wantOut;
                auto it = want.find (c);

                if (it != want.end() && it->second.first > 0.0)
                {
                    // Never override a fade you made yourself.
                    if (current <= 0.0 || managedByUs)
                    {
                        auto len = te::TimeDuration::fromSeconds (it->second.first);
                        auto type = it->second.second ? te::AudioFadeCurve::convex : te::AudioFadeCurve::linear;   // equal-power for crossfades
                        if (in) { c->setFadeInType (type);  c->setFadeIn (len); }
                        else    { c->setFadeOutType (type); c->setFadeOut (len); }
                        c->state.setProperty (prop, (in ? c->getFadeIn() : c->getFadeOut()).inSeconds(), nullptr);
                    }
                }
                else if (managedByUs)
                {
                    if (in) c->setFadeIn ({});
                    else    c->setFadeOut ({});
                    c->state.removeProperty (prop, nullptr);
                }
            }
        }
    }

    void SessionController::updateAllCrossfades()
    {
        if (edit == nullptr) return;
        for (auto* t : getTracks())
            updateCrossfades (*t);
    }

    //==========================================================================
    static const Identifier keyRootProp ("mixchiveKeyRoot"), keyMinorProp ("mixchiveKeyMinor");
    static const char* noteNames[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };

    int SessionController::getKeyRoot()   { return edit->state.hasProperty (keyRootProp) ? (int) edit->state[keyRootProp] : -1; }
    bool SessionController::isMinorKey()  { return (bool) edit->state[keyMinorProp]; }

    String SessionController::getKeyName()
    {
        auto root = getKeyRoot();
        return root < 0 ? String() : String (noteNames[root % 12]) + (isMinorKey() ? " minor" : " major");
    }

    void SessionController::setKey (int root, bool minor)
    {
        if (root < 0) { edit->state.removeProperty (keyRootProp, &edit->getUndoManager()); }
        else
        {
            edit->state.setProperty (keyRootProp, root % 12, &edit->getUndoManager());
            edit->state.setProperty (keyMinorProp, minor, &edit->getUndoManager());
        }
        sendChangeMessage();
    }

    // Krumhansl-Schmuckler key finding on a chromagram of the whole file.
    std::pair<int, bool> SessionController::detectKey (const File& file)
    {
        AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> reader (fm.createReaderFor (file));
        if (reader == nullptr || reader->lengthInSamples < 4096)
            return { -1, false };

        constexpr int order = 13, size = 1 << order, hop = size;   // 8192-point frames
        juce::dsp::FFT fft (order);
        std::vector<float> window (size), data (size * 2);
        for (int i = 0; i < size; ++i)
            window[(size_t) i] = 0.5f - 0.5f * std::cos (MathConstants<float>::twoPi * (float) i / (float) (size - 1));

        double chroma[12] {};
        AudioBuffer<float> buf ((int) jmin (2u, reader->numChannels), size);
        auto sr = reader->sampleRate;
        auto frames = (int) std::min<int64> (reader->lengthInSamples / hop, 2000);   // ~6 min max

        for (int f = 0; f < frames; ++f)
        {
            reader->read (&buf, 0, size, (int64) f * hop, true, buf.getNumChannels() > 1);
            std::fill (data.begin(), data.end(), 0.0f);
            for (int i = 0; i < size; ++i)
            {
                auto v = buf.getSample (0, i);
                if (buf.getNumChannels() > 1) v = 0.5f * (v + buf.getSample (1, i));
                data[(size_t) i] = v * window[(size_t) i];
            }
            fft.performFrequencyOnlyForwardTransform (data.data());

            for (int bin = 1; bin < size / 2; ++bin)
            {
                auto freq = bin * sr / size;
                if (freq < 55.0 || freq > 2000.0) continue;
                auto midi = 69.0 + 12.0 * std::log2 (freq / 440.0);
                auto pc = ((int) std::round (midi) % 12 + 12) % 12;
                chroma[pc] += std::log1p ((double) data[(size_t) bin]);
            }
        }

        static const double major[] = { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
        static const double minor[] = { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };

        auto correlate = [&] (const double* profile, int root)
        {
            double mx = 0, my = 0;
            for (int i = 0; i < 12; ++i) { mx += chroma[(i + root) % 12]; my += profile[i]; }
            mx /= 12; my /= 12;
            double sxy = 0, sxx = 0, syy = 0;
            for (int i = 0; i < 12; ++i)
            {
                auto x = chroma[(i + root) % 12] - mx, y = profile[i] - my;
                sxy += x * y; sxx += x * x; syy += y * y;
            }
            return sxx > 0 && syy > 0 ? sxy / std::sqrt (sxx * syy) : 0.0;
        };

        int bestRoot = -1; bool bestMinor = false; double best = 0.3;   // below this it's too unclear to call
        for (int root = 0; root < 12; ++root)
            for (auto isMinor : { false, true })
            {
                auto r = correlate (isMinor ? minor : major, root);
                if (r > best) { best = r; bestRoot = root; bestMinor = isMinor; }
            }
        return { bestRoot, bestMinor };
    }
}

namespace mixchive
{
    void SessionController::restartPlayback()
    {
        if (edit == nullptr || edit->isRendering() || isRecording())
            return;
        auto& t = edit->getTransport();
        auto wasPlaying = t.isPlaying();
        if (wasPlaying) t.stop (false, false);
        t.freePlaybackContext();
        t.ensureContextAllocated (true);
        if (wasPlaying) t.play (false);
    }
}

namespace mixchive
{
    using namespace juce;

    //==========================================================================
    // Swipe comping: pieces of one recording, each playing its own take, with short crossfades.
    namespace
    {
        constexpr double compSeam = 0.010;   // crossfade at each seam

        bool sameRecording (te::Clip& a, te::Clip& b)
        {
            auto fa = SessionController::takeFiles (a);
            return fa.size() > 1 && fa == SessionController::takeFiles (b);
        }

        Array<te::Clip*> piecesOf (te::AudioTrack& track, te::Clip& any)
        {
            Array<te::Clip*> pieces;
            for (auto* c : track.getClips())
                if (c == &any || sameRecording (*c, any))
                    pieces.add (c);
            std::sort (pieces.begin(), pieces.end(), [] (te::Clip* a, te::Clip* b) { return a->getPosition().getStart() < b->getPosition().getStart(); });
            return pieces;
        }

        double fileSeconds (const File& f, te::Edit& edit)
        {
            te::AudioFile af (edit.engine, f);
            return af.getLength();
        }
    }

    void SessionController::compTakeRange (te::Clip& anyPiece, int takeIndex, double from, double to)
    {
        auto* track = dynamic_cast<te::AudioTrack*> (anyPiece.getClipTrack());
        auto files = takeFiles (anyPiece);
        if (track == nullptr || ! isPositiveAndBelow (takeIndex, files.size()))
            return;
        if (to < from) std::swap (from, to);
        if (to - from < 0.005)
            return;

        beginAction ("Comp take " + String (takeIndex + 1));
        te::Clip::Ptr keepAlive (&anyPiece);

        // 1. Seams back to plain cuts, so the split points are exact.
        auto pieces = piecesOf (*track, anyPiece);
        for (int i = 0; i + 1 < pieces.size(); ++i)
        {
            auto end = pieces[i]->getPosition().getEnd().inSeconds(), next = pieces[i + 1]->getPosition().getStart().inSeconds();
            if (end > next && end - next <= compSeam + 0.001)
                pieces[i]->setEnd (te::TimePosition::fromSeconds (next), true);
        }

        // 2. Cut at the swipe's edges and play the chosen take in between.
        auto splitAt = [&] (double t)
        {
            for (auto* c : piecesOf (*track, anyPiece))
            {
                auto pos = c->getPosition();
                if (t > pos.getStart().inSeconds() + 0.001 && t < pos.getEnd().inSeconds() - 0.001)
                {
                    te::splitClips (te::SelectableList ({ c }), te::TimePosition::fromSeconds (t));
                    return;
                }
            }
        };
        splitAt (from);
        splitAt (to);

        for (auto* c : piecesOf (*track, anyPiece))
        {
            auto pos = c->getPosition();
            if (pos.getStart().inSeconds() >= from - 0.001 && pos.getEnd().inSeconds() <= to + 0.001)
                useTakeFile (*c, files[takeIndex]);
        }

        // 3. Join neighbours that now play the same take continuously.
        pieces = piecesOf (*track, anyPiece);
        for (int i = pieces.size() - 1; --i >= 0;)
        {
            auto* a = dynamic_cast<te::WaveAudioClip*> (pieces[i]);
            auto* b = dynamic_cast<te::WaveAudioClip*> (pieces[i + 1]);
            if (a == nullptr || b == nullptr || a->getOriginalFile() != b->getOriginalFile())
                continue;
            auto pa = a->getPosition(), pb = b->getPosition();
            if (std::abs (pa.getEnd().inSeconds() - pb.getStart().inSeconds()) > 0.001
                 || std::abs (pb.getOffset().inSeconds() - (pa.getOffset().inSeconds() + pa.getLength().inSeconds())) > 0.001)
                continue;
            a->setEnd (pb.getEnd(), true);
            a->setFadeOut (b->getFadeOut());
            b->removeFromParent();
        }

        // 4. A short crossfade at each seam: the left piece runs on into the right one.
        pieces = piecesOf (*track, anyPiece);
        for (int i = 0; i + 1 < pieces.size(); ++i)
        {
            auto* a = dynamic_cast<te::WaveAudioClip*> (pieces[i]);
            if (a == nullptr) continue;
            auto pa = a->getPosition();
            auto next = pieces[i + 1]->getPosition().getStart().inSeconds();
            if (std::abs (pa.getEnd().inSeconds() - next) > 0.001)
                continue;
            if (pa.getOffset().inSeconds() + pa.getLength().inSeconds() + compSeam <= fileSeconds (a->getOriginalFile(), *edit))
                a->setEnd (te::TimePosition::fromSeconds (next + compSeam), true);
        }

        notifyChanged();
    }

    Array<te::Clip*> SessionController::compPieces (te::Clip& anyPiece)
    {
        if (auto* track = dynamic_cast<te::AudioTrack*> (anyPiece.getClipTrack()))
            return piecesOf (*track, anyPiece);
        return {};
    }

    void SessionController::sendCompTo (te::Clip& anyPiece, te::AudioTrack& target)
    {
        auto pieces = compPieces (anyPiece);
        beginAction ("Send comp to " + target.getName());
        Array<te::Clip::Ptr> moved;
        for (auto* c : pieces)
        {
            te::Clip::Ptr keep (c);
            c->moveTo (target);
            moved.add (keep);
        }
        cutUnder (moved);
        selectedTrackID = target.itemID;
        notifyChanged();
    }
}

namespace mixchive
{
    using namespace juce;

    //==========================================================================
    namespace
    {
        const Identifier lyricsType ("MIXCHIVE_LYRICS"), lyricsText ("text"), lyricsPins ("pins");
    }

    static ValueTree lyricsState (te::Edit& e)
    {
        return e.state.getOrCreateChildWithName (lyricsType, nullptr);
    }

    String SessionController::getLyrics()            { return lyricsState (*edit)[lyricsText].toString(); }
    StringArray SessionController::getLyricLines()   { return StringArray::fromLines (getLyrics()); }

    std::vector<double> SessionController::getLyricPins()
    {
        auto lines = getLyricLines();
        auto saved = StringArray::fromTokens (lyricsState (*edit)[lyricsPins].toString(), ",", {});
        std::vector<double> pins ((size_t) lines.size(), -1.0);
        for (int i = 0; i < jmin (lines.size(), saved.size()); ++i)
            pins[(size_t) i] = saved[i].isEmpty() ? -1.0 : saved[i].getDoubleValue();
        return pins;
    }

    static void storePins (te::Edit& e, const std::vector<double>& pins, UndoManager* um = nullptr)
    {
        StringArray s;
        for (auto p : pins) s.add (p < 0 ? String ("-1") : String (p, 3));
        lyricsState (e).setProperty (lyricsPins, s.joinIntoString (","), um);
        e.markAsChanged();
    }

    void SessionController::setLyricPins (const std::vector<double>& pins)
    {
        storePins (*edit, pins, &edit->getUndoManager());
        sendChangeMessage();
    }

    void SessionController::setLyrics (const String& text)
    {
        if (text == getLyrics()) return;
        auto oldLines = getLyricLines();
        auto oldPins = getLyricPins();
        auto newLines = StringArray::fromLines (text);

        // Each new line takes the pin of an unused old line with the same text (nearest one first).
        std::vector<double> pins ((size_t) newLines.size(), -1.0);
        std::vector<bool> used ((size_t) oldLines.size(), false);
        for (int i = 0; i < newLines.size(); ++i)
        {
            if (newLines[i].trim().isEmpty()) continue;
            int best = -1;
            for (int j = 0; j < oldLines.size(); ++j)
                if (! used[(size_t) j] && oldLines[j] == newLines[i] && (best < 0 || std::abs (j - i) < std::abs (best - i)))
                    best = j;
            if (best >= 0)
            {
                used[(size_t) best] = true;
                pins[(size_t) i] = oldPins[(size_t) best];
            }
        }

        lyricsState (*edit).setProperty (lyricsText, text, nullptr);
        storePins (*edit, pins);
        sendChangeMessage();
    }

    void SessionController::pinLyricLine (int line, double seconds)
    {
        auto pins = getLyricPins();
        if (! isPositiveAndBelow (line, (int) pins.size())) return;
        pins[(size_t) line] = seconds < 0 ? -1.0 : seconds;
        storePins (*edit, pins);
        sendChangeMessage();
    }

    int SessionController::pinNextLyricLine (double seconds)
    {
        auto lines = getLyricLines();
        auto pins = getLyricPins();
        // The first line with text after the last line pinned before this moment that isn't pinned yet.
        int start = 0;
        for (int i = 0; i < (int) pins.size(); ++i)
            if (pins[(size_t) i] >= 0 && pins[(size_t) i] <= seconds) start = i + 1;
        for (int i = start; i < lines.size(); ++i)
            if (lines[i].trim().isNotEmpty() && pins[(size_t) i] < 0)
            {
                pinLyricLine (i, seconds);
                return i;
            }
        return -1;
    }

    void SessionController::clearLyricPins()
    {
        storePins (*edit, std::vector<double> ((size_t) getLyricLines().size(), -1.0));
        sendChangeMessage();
    }

    int SessionController::lyricLineAt (double seconds)
    {
        auto pins = getLyricPins();
        int line = -1;
        double best = -1.0;
        for (int i = 0; i < (int) pins.size(); ++i)
            if (pins[(size_t) i] >= 0 && pins[(size_t) i] <= seconds + 1.0e-6 && pins[(size_t) i] >= best)
            {
                best = pins[(size_t) i];
                line = i;
            }
        return line;
    }

    String SessionController::barLabel (double seconds)
    {
        auto bb = edit->tempoSequence.toBarsAndBeats (te::TimePosition::fromSeconds (jmax (0.0, seconds)));
        return String (bb.bars + 1) + "." + String (bb.getWholeBeats() + 1);
    }
}

namespace mixchive
{
    using namespace juce;

    //==========================================================================
    namespace
    {
        // Where the singing is in a clip: first and last moments above -42 dBFS (seconds in the clip's source).
        std::optional<std::pair<double, double>> soundRange (const File& file, double from, double to)
        {
            AudioFormatManager formats;
            formats.registerBasicFormats();
            std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (file));
            if (reader == nullptr) return std::nullopt;

            auto sr = reader->sampleRate;
            auto start = (int64) (jmax (0.0, from) * sr), end = jmin (reader->lengthInSamples, (int64) (to * sr));
            if (end <= start) return std::nullopt;

            const float threshold = Decibels::decibelsToGain (-42.0f);
            const int block = (int) (sr * 0.02);   // 20 ms windows
            AudioBuffer<float> buf ((int) reader->numChannels, block);
            int64 first = -1, last = -1;
            for (auto pos = start; pos < end; pos += block)
            {
                auto n = (int) jmin ((int64) block, end - pos);
                reader->read (&buf, 0, n, pos, true, true);
                float peak = 0.0f;
                for (int ch = 0; ch < buf.getNumChannels(); ++ch)
                    peak = jmax (peak, buf.getMagnitude (ch, 0, n));
                if (peak >= threshold)
                {
                    if (first < 0) first = pos;
                    last = pos + n;
                }
            }
            if (first < 0) return std::nullopt;
            return std::make_pair (first / sr, last / sr);
        }
    }

    Array<te::Clip*> SessionController::captureLastSeconds (double maxSeconds, const String& clipName, String& message)
    {
        Array<te::Clip*> made;
        auto& transport = edit->getTransport();
        transport.ensureContextAllocated();

        Array<te::Clip*> before;
        for (auto* t : getTracks())
            before.addArray (t->getClips());

        auto& dm = engine.getDeviceManager();
        for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
            if (auto* wip = dm.getWaveInDevice (i))
                applyRecordingFileMask (*wip);
        audioFilesFolder().createDirectory();

        auto result = transport.applyRetrospectiveRecord (true);
        if (result.failed())
        {
            message = "Nothing to capture: arm a track with an input (REC is armed when you choose its input).";
            return made;
        }

        for (auto* t : getTracks())
            for (auto* c : t->getClips())
                if (! before.contains (c))
                    made.add (c);

        for (int i = made.size(); --i >= 0;)
        {
            auto* c = made[i];
            auto pos = c->getPosition();
            if (pos.getLength().inSeconds() > maxSeconds)
                trimClipStart (*c, pos.getEnd().inSeconds() - maxSeconds);

            // Trim to the singing (a little air either side); nothing sung means no clip.
            auto* w = dynamic_cast<te::WaveAudioClip*> (c);
            pos = c->getPosition();
            auto range = w != nullptr ? soundRange (w->getOriginalFile(), pos.getOffset().inSeconds(),
                                                    pos.getOffset().inSeconds() + pos.getLength().inSeconds())
                                      : std::nullopt;
            if (! range)
            {
                c->removeFromParent();
                made.remove (i);
                continue;
            }
            auto toTimeline = pos.getStart().inSeconds() - pos.getOffset().inSeconds();
            auto newStart = jmax (pos.getStart().inSeconds(), toTimeline + range->first - 0.25);
            auto newEnd = jmin (pos.getEnd().inSeconds(), toTimeline + range->second + 0.4);
            trimClipStart (*c, newStart);
            if (newEnd < c->getPosition().getEnd().inSeconds())
                trimClipEnd (*c, newEnd);
            c->setName (clipName);
        }

        message = made.isEmpty() ? "Nothing was sung in the last " + String ((int) maxSeconds) + " s (only silence)."
                                 : "Captured " + String (made.getFirst()->getPosition().getLength().inSeconds(), 1)
                                     + " s of what you sang onto " + made.getFirst()->getTrack()->getName() + ".";
        notifyChanged();
        return made;
    }
}

namespace mixchive
{
    double SessionController::clipOriginalBpm (te::Clip& c)
    {
        if (auto* a = dynamic_cast<te::AudioClipBase*> (&c))
        {
            auto info = a->getWaveInfo();
            return info.sampleRate > 0 ? a->getLoopInfo().getBpm (info) : 0.0;
        }
        return 0.0;
    }

    bool SessionController::clipFollowsTempo (te::Clip& c)
    {
        auto* a = dynamic_cast<te::AudioClipBase*> (&c);
        return a != nullptr && a->getAutoTempo();
    }

    void SessionController::setClipTempo (const juce::Array<te::Clip::Ptr>& clips, bool followTempo, double originalBpm)
    {
        beginAction (followTempo ? "Follow the session tempo" : "Play at the original speed");
        for (auto& c : clips)
            if (auto* a = dynamic_cast<te::AudioClipBase*> (c.get()))
            {
                auto info = a->getWaveInfo();
                if (info.sampleRate <= 0) continue;
                if (followTempo)
                {
                    auto loop = a->getLoopInfo();
                    loop.setBpm (originalBpm > 20 ? originalBpm : getBpm(), info);
                    a->setLoopInfo (loop);
                    a->setTimeStretchMode (te::TimeStretcher::soundtouchBetter);
                    a->setAutoTempo (true);
                }
                else
                    a->setAutoTempo (false);
                a->changed();
            }
        sendChangeMessage();
    }

    void SessionController::setClipTranspose (const juce::Array<te::Clip::Ptr>& clips, float semitones)
    {
        beginAction ("Transpose");
        for (auto& c : clips)
            if (auto* a = dynamic_cast<te::AudioClipBase*> (c.get()))
            {
                if (std::abs (semitones) > 0.001f) a->setTimeStretchMode (te::TimeStretcher::soundtouchBetter);
                a->setPitchChange (semitones);
                a->changed();
            }
        sendChangeMessage();
    }
}
