// Markers and arrangement sections: copy, move or delete a whole part of the song
// (every track's audio, automation, lyric pins and the markers) in one undoable step.

#include "SessionController.h"

namespace mixchive
{
    using namespace juce;

    namespace
    {
        const Identifier markersType ("MIXCHIVE_MARKERS"), markerType ("MARKER"), markerTime ("time"), markerName ("name");

        ValueTree markersState (te::Edit& e)    { return e.state.getOrCreateChildWithName (markersType, nullptr); }

        constexpr double eps = 0.0005;

        // Every automation curve in the session: tracks, buses, returns and the master.
        void forEachCurve (te::Edit& e, const std::function<void (te::AutomationCurve&)>& fn)
        {
            auto doPlugin = [&] (te::Plugin& p)
            {
                for (auto* param : p.getAutomatableParameters())
                    fn (param->getCurve());
            };
            for (auto* t : te::getAllTracks (e))
                for (auto* p : t->pluginList)
                    doPlugin (*p);
            for (auto* p : e.getMasterPluginList())
                doPlugin (*p);
            if (auto master = e.getMasterVolumePlugin())
                doPlugin (*master);
        }

        // Shift points at/after `time` by `amount` (positive: make room; Tracktion does this for clip tracks itself).
        void shiftCurve (te::AutomationCurve& curve, double time, double amount)
        {
            if (curve.getNumPoints() == 0) return;
            auto at = te::TimePosition::fromSeconds (time);
            auto valueAt = curve.getValueAt (at);
            for (int k = curve.getNumPoints(); --k >= 0;)
                if (curve.getPointTime (k) >= at)
                    curve.movePoint (k, curve.getPointTime (k) + te::TimeDuration::fromSeconds (amount), curve.getPointValue (k), false);
            if (! approximatelyEqual (valueAt, curve.getValueAt (at)))
                curve.addPoint (at, valueAt, 0.0f);
            auto after = at + te::TimeDuration::fromSeconds (amount);
            if (! approximatelyEqual (valueAt, curve.getValueAt (after)))
                curve.addPoint (after, valueAt, 0.0f);
        }

        // Make room at `time` for `length` seconds on every track, the tempo track and every curve.
        void insertSpace (te::Edit& e, double time, double length)
        {
            // (Tracktion's insertSpaceIntoEdit assumes each track's clips are in time order, which
            // isn't true once clips have been duplicated, and skips the buses' and master's automation.)
            auto at = te::TimePosition::fromSeconds (time);
            auto amount = te::TimeDuration::fromSeconds (length);
            for (auto* ct : te::getClipTracks (e))
            {
                ct->splitAt (at);
                Array<te::Clip*> later;
                for (auto* c : ct->getClips())
                    if (c->getPosition().time.getCentre() >= at)
                        later.add (c);
                for (auto* c : later)
                    c->setStart (c->getPosition().getStart() + amount, false, true);
            }
            e.tempoSequence.insertSpaceIntoSequence (at, amount, false);
            forEachCurve (e, [&] (te::AutomationCurve& c) { shiftCurve (c, time, length); });
        }

        void removeRange (te::Edit& e, te::TimeRange range)
        {
            // Clip tracks, buses and the tempo; the master's automation is left to us.
            te::deleteRegionOfTracks (e, range, false, te::CloseGap::yes, nullptr);
            for (auto* p : e.getMasterPluginList())
                for (auto* param : p->getAutomatableParameters())
                    param->getCurve().removeRegionAndCloseGap (range);
            if (auto master = e.getMasterVolumePlugin())
                for (auto* param : master->getAutomatableParameters())
                    param->getCurve().removeRegionAndCloseGap (range);
        }

        // After space was made at `dest`, put a copy of [src, src + length) there.
        void copyContent (te::Edit& e, double src, double dest, double length)
        {
            auto srcRange = te::TimeRange (te::TimePosition::fromSeconds (src), te::TimeDuration::fromSeconds (length));
            auto offset = te::TimeDuration::fromSeconds (dest - src);

            for (auto* t : te::getClipTracks (e))
            {
                Array<te::Clip*> sources;
                for (auto* c : t->getClips())
                {
                    auto pos = c->getPosition().time;
                    if (pos.getEnd() > srcRange.getStart() + te::TimeDuration::fromSeconds (eps)
                        && pos.getStart() < srcRange.getEnd() - te::TimeDuration::fromSeconds (eps))
                        sources.add (c);
                }

                for (auto* c : sources)
                {
                    auto copy = te::duplicateClip (*c);
                    if (copy == nullptr) continue;
                    bool cutStart = false, cutEnd = false;
                    if (copy->getPosition().getStart() < srcRange.getStart())
                    {
                        copy->setStart (srcRange.getStart(), true, false);
                        cutStart = true;
                    }
                    if (copy->getPosition().getEnd() > srcRange.getEnd())
                    {
                        copy->setEnd (srcRange.getEnd(), true);
                        cutEnd = true;
                    }
                    copy->setStart (copy->getPosition().getStart() + offset, false, true);

                    // A cut through the middle of a sound gets a 5 ms fade so it doesn't click.
                    if (auto* a = dynamic_cast<te::AudioClipBase*> (copy.get()))
                    {
                        auto shortFade = te::TimeDuration::fromSeconds (0.005);
                        if (cutStart && a->getFadeIn() < shortFade) a->setFadeIn (shortFade);
                        if (cutEnd && a->getFadeOut() < shortFade) a->setFadeOut (shortFade);
                    }
                }
            }

            forEachCurve (e, [&] (te::AutomationCurve& curve)
            {
                if (curve.getNumPoints() == 0) return;   // not automated: leave it that way
                auto s0 = te::TimePosition::fromSeconds (src), s1 = te::TimePosition::fromSeconds (src + length - eps);
                auto startValue = curve.getValueAt (s0), endValue = curve.getValueAt (s1);
                struct Pt { double t; float v, c; };
                std::vector<Pt> pts;
                for (int k = 0; k < curve.getNumPoints(); ++k)
                {
                    auto pt = curve.getPointTime (k).inSeconds();
                    if (pt >= src && pt < src + length - eps)
                        pts.push_back ({ pt - src + dest, curve.getPointValue (k), curve.getPointCurve (k) });
                }
                curve.removePointsInRegion (te::TimeRange (te::TimePosition::fromSeconds (dest), te::TimePosition::fromSeconds (dest + length - eps)));
                curve.addPoint (te::TimePosition::fromSeconds (dest), startValue, 0.0f);
                for (auto& p : pts)
                    curve.addPoint (te::TimePosition::fromSeconds (p.t), p.v, p.c);
                curve.addPoint (te::TimePosition::fromSeconds (dest + length - eps), endValue, 0.0f);
            });
        }

        void writeMarkers (te::Edit& e, std::vector<SessionController::Marker> markers)
        {
            std::stable_sort (markers.begin(), markers.end(), [] (auto& a, auto& b) { return a.time < b.time; });
            auto st = markersState (e);
            auto* um = &e.getUndoManager();
            st.removeAllChildren (um);
            for (auto& m : markers)
            {
                ValueTree v (markerType);
                v.setProperty (markerTime, jmax (0.0, m.time), nullptr);
                v.setProperty (markerName, m.name, nullptr);
                st.appendChild (v, um);
            }
            e.markAsChanged();
        }
    }

    //==========================================================================
    std::vector<SessionController::Marker> SessionController::getMarkers()
    {
        std::vector<Marker> markers;
        for (auto v : markersState (*edit))
            if (v.hasType (markerType))
                markers.push_back ({ (double) v[markerTime], v[markerName].toString() });
        std::stable_sort (markers.begin(), markers.end(), [] (auto& a, auto& b) { return a.time < b.time; });
        return markers;
    }

    String SessionController::suggestSectionName (int existingCount)
    {
        static const char* order[] = { "Intro", "Verse 1", "Hook", "Verse 2", "Hook", "Bridge", "Hook", "Outro" };
        return isPositiveAndBelow (existingCount, (int) std::size (order)) ? String (order[existingCount])
                                                                            : "Section " + String (existingCount + 1);
    }

    int SessionController::addMarker (double seconds, String name)
    {
        auto markers = getMarkers();
        for (size_t i = 0; i < markers.size(); ++i)
            if (std::abs (markers[i].time - seconds) < 0.01)
                return (int) i;   // already one there
        if (name.trim().isEmpty())
            name = suggestSectionName ((int) markers.size());
        markers.push_back ({ jmax (0.0, seconds), name.trim() });
        writeMarkers (*edit, markers);
        sendChangeMessage();
        auto now = getMarkers();
        for (size_t i = 0; i < now.size(); ++i)
            if (std::abs (now[i].time - seconds) < 0.01) return (int) i;
        return -1;
    }

    void SessionController::renameMarker (int index, const String& name)
    {
        auto markers = getMarkers();
        if (! isPositiveAndBelow (index, (int) markers.size()) || name.trim().isEmpty()) return;
        markers[(size_t) index].name = name.trim();
        writeMarkers (*edit, markers);
        sendChangeMessage();
    }

    void SessionController::moveMarker (int index, double seconds)
    {
        auto markers = getMarkers();
        if (! isPositiveAndBelow (index, (int) markers.size())) return;
        markers[(size_t) index].time = jmax (0.0, seconds);
        writeMarkers (*edit, markers);
        sendChangeMessage();
    }

    void SessionController::removeMarker (int index)
    {
        auto markers = getMarkers();
        if (! isPositiveAndBelow (index, (int) markers.size())) return;
        markers.erase (markers.begin() + index);
        writeMarkers (*edit, markers);
        sendChangeMessage();
    }

    double SessionController::songEnd()
    {
        double end = 0.0;
        for (auto* t : te::getClipTracks (*edit))
            for (auto* c : t->getClips())
                end = jmax (end, c->getPosition().getEnd().inSeconds());
        auto bar = 240.0 / jmax (20.0, getBpm());
        return std::ceil (end / bar - 1.0e-6) * bar;
    }

    bool SessionController::wrapAtSongEnd()
    {
        auto& transport = edit->getTransport();
        if (! transport.isPlaying() || transport.isRecording() || transport.looping || isShootoutRunning()
             || Time::getMillisecondCounter() - lastWrap < 400)   // the playhead reads its old spot for a moment
            return false;

        double end = 0.0;
        for (auto* t : te::getClipTracks (*edit))
            for (auto* c : t->getClips())
                if (! c->isMuted())
                    end = jmax (end, c->getPosition().getEnd().inSeconds());
        if (end <= 0.0)
            return false;
        auto bar = 240.0 / jmax (20.0, getBpm());
        end = std::ceil (end / bar - 1.0e-6) * bar;   // the last bar plays out, so the beat stays in time
        if (transport.getPosition().inSeconds() < end)
            return false;

        lastWrap = Time::getMillisecondCounter();
        transport.setPosition ({});
        return true;
    }

    int SessionController::sectionAt (double seconds)
    {
        int found = -1;
        auto markers = getMarkers();
        for (size_t i = 0; i < markers.size(); ++i)
            if (markers[i].time <= seconds + 1.0e-6) found = (int) i;
        return found;
    }

    te::TimeRange SessionController::sectionRange (int index)
    {
        auto markers = getMarkers();
        if (! isPositiveAndBelow (index, (int) markers.size())) return {};
        auto start = markers[(size_t) index].time;
        auto bar = 240.0 / jmax (20.0, getBpm());
        auto end = (size_t) index + 1 < markers.size() ? markers[(size_t) index + 1].time : jmax (songEnd(), start + bar);
        return { te::TimePosition::fromSeconds (start), te::TimePosition::fromSeconds (end) };
    }

    Array<double> SessionController::sectionBoundaries()
    {
        Array<double> b;
        for (auto& m : getMarkers()) b.addIfNotAlreadyThere (m.time);
        if (! b.isEmpty()) b.addIfNotAlreadyThere (sectionRange ((int) getMarkers().size() - 1).getEnd().inSeconds());
        return b;
    }

    //==========================================================================
    bool SessionController::copySection (int index, double dest, String& message)
    {
        auto markers = getMarkers();
        if (! isPositiveAndBelow (index, (int) markers.size())) { message = "No such section."; return false; }
        auto range = sectionRange (index);
        auto a = range.getStart().inSeconds(), b = range.getEnd().inSeconds(), length = b - a;
        if (dest > a + eps && dest < b - eps) { message = "A section can't be copied into itself."; return false; }
        if (isRecording()) { message = "Stop recording first."; return false; }

        auto name = markers[(size_t) index].name;
        auto pins = getLyricPins();

        insertSpace (*edit, dest, length);
        auto src = a >= dest - eps ? a + length : a;
        copyContent (*edit, src, dest, length);

        for (auto& m : markers)  if (m.time >= dest - eps) m.time += length;
        markers.push_back ({ dest, name });
        writeMarkers (*edit, markers);
        for (auto& p : pins)  if (p >= dest - eps) p += length;
        setLyricPins (pins);

        message = "Copied \"" + name + "\" (" + String (length / (240.0 / jmax (20.0, getBpm())), 0) + " bars) to bar " + barLabel (dest).upToFirstOccurrenceOf (".", false, false) + ".";
        notifyChanged();
        return true;
    }

    bool SessionController::deleteSection (int index, String& message)
    {
        auto markers = getMarkers();
        if (! isPositiveAndBelow (index, (int) markers.size())) { message = "No such section."; return false; }
        if (isRecording()) { message = "Stop recording first."; return false; }
        auto range = sectionRange (index);
        auto a = range.getStart().inSeconds(), b = range.getEnd().inSeconds(), length = b - a;
        auto name = markers[(size_t) index].name;
        auto pins = getLyricPins();

        removeRange (*edit, range);

        std::vector<Marker> kept;
        for (auto& m : markers)
        {
            if (m.time >= a - eps && m.time < b - eps) continue;
            kept.push_back ({ m.time >= b - eps ? m.time - length : m.time, m.name });
        }
        writeMarkers (*edit, kept);
        for (auto& p : pins)
            if (p >= 0.0) p = p >= b - eps ? p - length : p >= a - eps ? -1.0 : p;
        setLyricPins (pins);

        message = "Deleted \"" + name + "\"; everything after it moved up.";
        notifyChanged();
        return true;
    }

    bool SessionController::moveSection (int index, double dest, String& message)
    {
        auto markers = getMarkers();
        if (! isPositiveAndBelow (index, (int) markers.size())) { message = "No such section."; return false; }
        if (isRecording()) { message = "Stop recording first."; return false; }
        auto range = sectionRange (index);
        auto a = range.getStart().inSeconds(), b = range.getEnd().inSeconds(), length = b - a;
        if (dest > a - eps && dest < b + eps) { message = "The section is already there."; return false; }

        auto name = markers[(size_t) index].name;
        auto pins = getLyricPins();

        // Copy the content to the new place, then take out the original (which moved if it was after).
        insertSpace (*edit, dest, length);
        auto src = a >= dest ? a + length : a;
        copyContent (*edit, src, dest, length);
        removeRange (*edit, te::TimeRange (te::TimePosition::fromSeconds (src), te::TimeDuration::fromSeconds (length)));

        // Markers and lyric pins follow the same rearrangement.
        auto remap = [=] (double t)
        {
            if (t >= a - eps && t < b - eps)               return dest <= a ? t - (a - dest) : t + (dest - b);
            if (dest <= a && t >= dest - eps && t < a - eps) return t + length;
            if (dest >= b && t >= b - eps && t < dest - eps) return t - length;
            return t;
        };
        for (auto& m : markers) m.time = remap (m.time);
        writeMarkers (*edit, markers);
        for (auto& p : pins) if (p >= 0.0) p = remap (p);
        setLyricPins (pins);

        message = "Moved \"" + name + "\".";
        notifyChanged();
        return true;
    }
}
