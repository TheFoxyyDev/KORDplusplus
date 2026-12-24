// Take lanes: comping, phrase splitting, shootout, scores, flattening, tidying.
// Every loop-recording pass is an ordinary clip on the REC track with a "mixchiveTakeLane" number.

#include "SessionController.h"
#include "PitchEngine.h"
#include "Psychoacoustics.h"
#include "AudioHelpers.h"
#include <set>
#include <map>

namespace mixchive
{
    using namespace juce;
    using namespace audiohelp;
    namespace
    {
        constexpr double edgeTol = 0.002;   // s: points closer than this count as the same
        constexpr double seamFade = 0.006;  // s: fade each side of a comp seam


    }

    //==============================================================================
    Array<te::Clip*> SessionController::laneClips (te::AudioTrack& track, int lane)
    {
        Array<te::Clip*> out;
        for (auto* c : track.getClips())
            if (auto l = takeLaneOf (*c); l >= 0 && (lane < 0 || l == lane))
                out.add (c);
        std::sort (out.begin(), out.end(), [] (auto* a, auto* b) { return startOf (*a) < startOf (*b); });
        return out;
    }

    void SessionController::compLaneRange (te::AudioTrack& track, int lane, double from, double to, bool newUndoStep)
    {
        if (to < from) std::swap (from, to);
        if (to - from < 0.01) return;
        if (newUndoStep) beginAction ("Comp take " + String (lane + 1));

        // Cut every lane at the two edges, so the stretch is its own piece on each lane
        for (auto t : { from, to })
            for (auto* c : laneClips (track))
                if (t > startOf (*c) + edgeTol && t < endOf (*c) - edgeTol)
                    track.splitClip (*c, te::TimePosition::fromSeconds (t));

        for (auto* c : laneClips (track))
        {
            auto s = startOf (*c), e = endOf (*c);
            if (s >= from - edgeTol && e <= to + edgeTol)
                c->setMuted (takeLaneOf (*c) != lane);

            // Short fades at the seams, so a switch between takes never clicks
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (c))
            {
                auto len = e - s;
                auto atSeam = [&] (double x) { return std::abs (x - from) < edgeTol || std::abs (x - to) < edgeTol; };
                if (atSeam (s) && ac->getFadeIn().inSeconds() < seamFade && len > 4 * seamFade)
                    ac->setFadeIn (te::TimeDuration::fromSeconds (seamFade));
                if (atSeam (e) && ac->getFadeOut().inSeconds() < seamFade && len > 4 * seamFade)
                    ac->setFadeOut (te::TimeDuration::fromSeconds (seamFade));
            }
        }
        notifyChanged();
    }

    void SessionController::useLane (te::AudioTrack& track, int lane)
    {
        auto clips = laneClips (track, lane);
        if (clips.isEmpty()) return;
        double from = 1.0e9, to = 0;
        for (auto* c : clips) { from = jmin (from, startOf (*c)); to = jmax (to, endOf (*c)); }
        beginAction ("Use take " + String (lane + 1));
        compLaneRange (track, lane, from, to, false);
        for (auto* c : laneClips (track, lane)) c->setMuted (false);
        notifyChanged();
    }

    void SessionController::setLaneMuted (te::AudioTrack& track, int lane, bool muted)
    {
        beginAction (muted ? "Mute take" : "Unmute take");
        for (auto* c : laneClips (track, lane)) c->setMuted (muted);
        notifyChanged();
    }

    bool SessionController::isLaneMuted (te::AudioTrack& track, int lane)
    {
        auto clips = laneClips (track, lane);
        for (auto* c : clips) if (! c->isMuted()) return false;
        return ! clips.isEmpty();
    }

    // Solo isn't an edit: it isn't undone with Cmd+Z and leaves your comp as it was.
    void SessionController::soloLane (te::AudioTrack& track, int lane)
    {
        auto current = soloedLane (track);
        if (current >= 0)
        {
            for (auto* c : laneClips (track))
                if (c->state.hasProperty ("mixchiveSoloWasMuted"))
                {
                    c->state.setProperty (te::IDs::mute, (bool) c->state["mixchiveSoloWasMuted"], nullptr);
                    c->state.removeProperty ("mixchiveSoloWasMuted", nullptr);
                }
            track.state.removeProperty ("mixchiveSoloLane", nullptr);
        }
        if (lane >= 0 && lane != current)
        {
            for (auto* c : laneClips (track))
            {
                c->state.setProperty ("mixchiveSoloWasMuted", c->isMuted(), nullptr);
                c->state.setProperty (te::IDs::mute, takeLaneOf (*c) != lane, nullptr);
            }
            track.state.setProperty ("mixchiveSoloLane", lane, nullptr);
        }
        notifyChanged();
    }

    int SessionController::soloedLane (te::AudioTrack& track) const
    {
        return (int) track.state.getProperty ("mixchiveSoloLane", -1);
    }

    String SessionController::laneName (te::AudioTrack& track, int lane) const
    {
        auto n = track.state.getProperty ("mixchiveTakeName" + String (lane)).toString();
        return n.isNotEmpty() ? n : "Take " + String (lane + 1);
    }

    void SessionController::setLaneName (te::AudioTrack& track, int lane, const String& name)
    {
        beginAction ("Rename take");
        if (name.trim().isEmpty()) track.state.removeProperty ("mixchiveTakeName" + String (lane), &edit->getUndoManager());
        else                       track.state.setProperty ("mixchiveTakeName" + String (lane), name.trim(), &edit->getUndoManager());
        notifyChanged();
    }

    //==============================================================================
    // Phrases: where most takes are quiet for a moment (a breath or a pause), cut there.
    Array<double> SessionController::phraseSplitPoints (te::AudioTrack& track)
    {
        auto clips = laneClips (track);
        if (clips.isEmpty()) return {};
        double from = 1.0e9, to = 0;
        for (auto* c : clips) { from = jmin (from, startOf (*c)); to = jmax (to, endOf (*c)); }

        constexpr double frame = 0.02;
        auto frames = (int) ((to - from) / frame);
        std::vector<int> covering ((size_t) frames, 0), quiet ((size_t) frames, 0);

        for (auto* c : clips)
        {
            AudioBuffer<float> audio;
            double sr = 0;
            if (! readClip (*c, startOf (*c), endOf (*c), audio, sr)) continue;
            auto rms = frameRms (toMono (audio), sr, frame);
            auto loud = percentile (rms, 0.9f);
            auto threshold = jmax (loud * 0.06f, 0.0025f);   // about 24 dB under the loud parts, never under -52 dBFS
            auto first = (int) ((startOf (*c) - from) / frame);
            for (size_t i = 0; i < rms.size(); ++i)
                if (auto f = first + (int) i; isPositiveAndBelow (f, frames))
                {
                    ++covering[(size_t) f];
                    if (rms[i] < threshold) ++quiet[(size_t) f];
                }
        }

        Array<double> points;
        int runStart = -1;
        for (int f = 0; f <= frames; ++f)
        {
            auto isQuiet = f < frames && covering[(size_t) f] > 0 && quiet[(size_t) f] * 10 >= covering[(size_t) f] * 6;   // 60% of takes
            if (isQuiet && runStart < 0) runStart = f;
            if (! isQuiet && runStart >= 0)
            {
                auto len = (f - runStart) * frame;
                auto mid = from + (runStart + f) * 0.5 * frame;
                if (len >= 0.18 && mid - from > 0.3 && to - mid > 0.3)
                    points.add (mid);
                runStart = -1;
            }
        }
        return points;
    }

    int SessionController::splitTakesAtPhrases (te::AudioTrack& track)
    {
        auto points = phraseSplitPoints (track);
        if (points.isEmpty()) return 0;
        beginAction ("Split takes at phrases");
        for (auto t : points)
            for (auto* c : laneClips (track))
                if (t > startOf (*c) + 0.05 && t < endOf (*c) - 0.05)
                    if (auto* piece = track.splitClip (*c, te::TimePosition::fromSeconds (t)))
                    {
                        // A soft cut in the pause: no click when lines come from different takes
                        if (auto* a = dynamic_cast<te::AudioClipBase*> (c))     a->setFadeOut (te::TimeDuration::fromSeconds (0.01));
                        if (auto* b = dynamic_cast<te::AudioClipBase*> (piece)) b->setFadeIn (te::TimeDuration::fromSeconds (0.01));
                    }
        notifyChanged();
        return points.size() + 1;
    }

    //==============================================================================
    // Scores per line: pitch (how close to a semitone the sung notes sit), timing (start of the
    // line against the other takes), level (not too soft, no clipping) and clean (noise floor and
    // harshness against the other takes). A guide, not a verdict on the performance.
    Array<SessionController::LineScore> SessionController::scoreTakes (te::AudioTrack& track)
    {
        Array<LineScore> out;
        auto clips = laneClips (track);
        if (clips.isEmpty()) return out;
        double from = 1.0e9, to = 0;
        std::set<int> lanes;
        for (auto* c : clips) { from = jmin (from, startOf (*c)); to = jmax (to, endOf (*c)); lanes.insert (takeLaneOf (*c)); }

        auto edges = phraseSplitPoints (track);
        edges.insert (0, from);
        edges.add (to);

        for (int li = 0; li + 1 < edges.size(); ++li)
        {
            auto a = edges[li], b = edges[li + 1];
            struct Raw { int lane; float cents, onset, rmsDb, clips, snr, harsh; bool silent; };
            std::vector<Raw> raws;

            for (auto lane : lanes)
            {
                te::Clip* c = nullptr;
                for (auto* x : laneClips (track, lane))
                    if (startOf (*x) <= (a + b) * 0.5 && endOf (*x) >= (a + b) * 0.5) c = x;
                if (c == nullptr) continue;

                AudioBuffer<float> audio;
                double sr = 0;
                if (! readClip (*c, a, b, audio, sr)) continue;
                auto mono = toMono (audio);
                auto rms = frameRms (mono, sr);
                auto loud = percentile (rms, 0.9f);
                Raw r { lane, 50.0f, 0.0f, -100.0f, 0.0f, 0.0f, 0.0f, loud < 0.003f };

                if (! r.silent)
                {
                    auto threshold = loud * 0.12f;
                    for (size_t i = 0; i < rms.size(); ++i)
                        if (rms[i] > threshold) { r.onset = (float) i * 0.02f; break; }

                    float sum = 0; int n = 0;
                    for (auto v : rms) if (v > threshold) { sum += v * v; ++n; }
                    r.rmsDb = Decibels::gainToDecibels (std::sqrt (sum / (float) jmax (1, n)));
                    r.snr = Decibels::gainToDecibels (loud) - Decibels::gainToDecibels (jmax (1.0e-5f, percentile (rms, 0.08f)));

                    for (int ch = 0; ch < audio.getNumChannels(); ++ch)
                        for (int i = 0; i < audio.getNumSamples(); ++i)
                            if (std::abs (audio.getSample (ch, i)) >= 0.989f) r.clips += 1.0f;

                    auto pa = pitch::analyse (mono, sr);
                    float dev = 0; int voiced = 0;
                    for (auto m : pa.midi)
                        if (m > 0) { dev += std::abs (m - std::round (m)) * 100.0f; ++voiced; }
                    r.cents = voiced > 5 ? dev / (float) voiced : 25.0f;

                    auto ps = psycho::analyse (audio, sr);
                    float h = 0; int hn = 0;
                    for (auto& f : ps.frames)
                        if (f[psycho::loudness] > -45.0f) { h += f[psycho::harshness]; ++hn; }
                    r.harsh = hn > 0 ? h / (float) hn : 0.0f;
                }
                raws.push_back (r);
            }
            if (raws.empty()) continue;

            std::vector<float> onsets, harsh;
            for (auto& r : raws) if (! r.silent) { onsets.push_back (r.onset); harsh.push_back (r.harsh); }
            auto medOnset = percentile (onsets, 0.5f), medHarsh = percentile (harsh, 0.5f);

            for (auto& r : raws)
            {
                LineScore s;
                s.from = a; s.to = b; s.lane = r.lane; s.silent = r.silent;
                if (! r.silent)
                {
                    s.pitch = jlimit (0.0f, 1.0f, 1.0f - (r.cents - 8.0f) / 30.0f);
                    s.timing = jlimit (0.0f, 1.0f, 1.0f - std::abs (r.onset - medOnset) / 0.15f);
                    auto outside = r.rmsDb < -30.0f ? -30.0f - r.rmsDb : (r.rmsDb > -8.0f ? r.rmsDb + 8.0f : 0.0f);
                    s.level = jlimit (0.0f, 1.0f, 1.0f - outside / 12.0f - jmin (1.0f, r.clips / 40.0f));
                    auto noise = jlimit (0.0f, 1.0f, (r.snr - 18.0f) / 24.0f);
                    auto harshPart = jlimit (0.0f, 1.0f, 1.0f - jmax (0.0f, r.harsh - medHarsh) / 6.0f);
                    s.clean = 0.5f * noise + 0.5f * harshPart;
                    s.total = 100.0f * (0.35f * s.pitch + 0.25f * s.timing + 0.2f * s.level + 0.2f * s.clean);
                }
                out.add (s);
            }
        }
        return out;
    }

    int SessionController::suggestComp (te::AudioTrack& track, String& summary)
    {
        auto scores = scoreTakes (track);
        if (scores.isEmpty()) return 0;

        beginAction ("Suggested comp");
        std::map<int, int> wins;
        int lines = 0;
        for (int i = 0; i < scores.size();)
        {
            auto a = scores[i].from;
            int best = -1; float bestTotal = -1;
            int j = i;
            for (; j < scores.size() && std::abs (scores[j].from - a) < 1.0e-9; ++j)
                if (! scores[j].silent && scores[j].total > bestTotal) { bestTotal = scores[j].total; best = j; }
            if (best >= 0)
            {
                compLaneRange (track, scores[best].lane, scores[best].from, scores[best].to, false);
                ++wins[scores[best].lane];
                ++lines;
            }
            // Put each take's score on its piece of this line (shown on the clip)
            for (int k = i; k < j; ++k)
                for (auto* c : laneClips (track, scores[k].lane))
                    if (startOf (*c) >= scores[k].from - edgeTol && endOf (*c) <= scores[k].to + edgeTol)
                    {
                        c->state.setProperty ("mixchiveTakeScore", scores[k].silent ? -1 : roundToInt (scores[k].total), nullptr);
                        c->state.setProperty ("mixchiveTakeBest", k == best, nullptr);
                    }
            i = j;
        }
        StringArray parts;
        for (auto& [lane, n] : wins) parts.add (laneName (track, lane) + ": " + String (n));
        summary = parts.joinIntoString (", ");
        notifyChanged();
        return lines;
    }

    //==============================================================================
    // Shootout: on every pass of the loop the next take plays in the loop range.
    struct SessionController::Shootout : public juce::Timer
    {
        SessionController& s;
        te::AudioTrack::Ptr track;
        std::vector<int> lanes;
        double from = 0, to = 0, last = 0;
        size_t index = 0;
        int pass = 1, stoppedTicks = 0;

        Shootout (SessionController& sc, te::AudioTrack& t) : s (sc), track (&t) {}

        void apply (bool undoStep)
        {
            s.compLaneRange (*track, lanes[index], from, to, undoStep);
            if (s.onMessage)
                s.onMessage ("Shootout: " + s.laneName (*track, lanes[index]) + " plays (" + String ((int) index + 1) + " of " + String ((int) lanes.size())
                             + "). Press K to keep it, Esc to stop.");
        }

        void timerCallback() override
        {
            auto& tr = s.getEdit().getTransport();
            if (! tr.isPlaying())
            {
                if (++stoppedTicks > 45) s.stopShootout (true);   // stopped for 1.5 s: keep what's playing
                return;
            }
            stoppedTicks = 0;
            auto now = tr.getPosition().inSeconds();
            if (now < last - 0.25 && now <= from + 0.5)   // the loop jumped back: next take
            {
                index = (index + 1) % lanes.size();
                ++pass;
                apply (false);
            }
            last = now;
        }
    };

    void SessionController::startShootout (te::AudioTrack& track)
    {
        stopShootout (true);
        auto& tr = edit->getTransport();
        auto loop = tr.getLoopRange();
        if (loop.getLength().inSeconds() < 0.2)
        {
            if (onMessage) onMessage ("Shootout: set a loop around one line first (right-drag in the ruler).");
            return;
        }
        auto sh = std::make_shared<Shootout> (*this, track);
        sh->from = loop.getStart().inSeconds();
        sh->to = loop.getEnd().inSeconds();
        std::set<int> lanes;
        for (auto* c : laneClips (track))
            if (endOf (*c) > sh->from + 0.05 && startOf (*c) < sh->to - 0.05)
                lanes.insert (takeLaneOf (*c));
        if (lanes.size() < 2)
        {
            if (onMessage) onMessage ("Shootout: the loop needs at least two takes under it.");
            return;
        }
        sh->lanes.assign (lanes.begin(), lanes.end());
        beginAction ("Take shootout");
        shootout = sh;
        sh->apply (false);
        tr.looping = true;
        if (! tr.isPlaying())
        {
            tr.setPosition (loop.getStart());
            tr.play (false);
        }
        sh->last = tr.getPosition().inSeconds();
        sh->startTimerHz (30);
    }

    void SessionController::stopShootout (bool keep)
    {
        if (shootout == nullptr) return;
        auto sh = shootout;
        shootout = nullptr;
        sh->stopTimer();
        if (keep && onMessage)
            onMessage ("Kept " + laneName (*sh->track, sh->lanes[sh->index]) + " for this line. Cmd+Z goes back.");
        notifyChanged();
    }

    //==============================================================================
    // One clean clip of what the take lanes play (dry: no plugins), on another track.
    te::Clip::Ptr SessionController::flattenComp (te::AudioTrack& rec, te::AudioTrack& target, bool clearLanes, String& error)
    {
        Array<te::Clip*> pieces;
        for (auto* c : laneClips (rec))
            if (! c->isMuted()) pieces.add (c);
        if (pieces.isEmpty()) { error = "Nothing plays on the take lanes: unmute the pieces you want first."; return {}; }

        double from = 1.0e9, to = 0, rate = 0;
        int channels = 1;
        AudioFormatManager fm;
        fm.registerBasicFormats();
        for (auto* c : pieces)
        {
            from = jmin (from, startOf (*c)); to = jmax (to, endOf (*c));
            if (auto* w = dynamic_cast<te::WaveAudioClip*> (c))
                if (std::unique_ptr<AudioFormatReader> r (fm.createReaderFor (w->getOriginalFile())); r != nullptr)
                {
                    if (rate == 0) rate = r->sampleRate;
                    channels = jmax (channels, (int) r->numChannels);
                }
        }
        if (rate <= 0) { error = "The take files can't be read."; return {}; }

        AudioBuffer<float> mix (jmin (2, channels), (int) ((to - from) * rate) + 1);
        mix.clear();
        for (auto* c : pieces)
        {
            AudioBuffer<float> audio;
            double sr = 0;
            if (! readClip (*c, startOf (*c), endOf (*c), audio, sr)) continue;
            if (std::abs (sr - rate) > 1.0) { error = "Some takes have a different sample rate and were left out."; continue; }

            // The clip's own fades, with their curve
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (c))
            {
                auto n = audio.getNumSamples();
                auto fi = (int) (ac->getFadeIn().inSeconds() * sr), fo = (int) (ac->getFadeOut().inSeconds() * sr);
                for (int i = 0; i < n; ++i)
                {
                    float g = 1.0f;
                    if (i < fi) g *= te::AudioFadeCurve::alphaToGainForType (ac->getFadeInType(), (float) i / (float) fi);
                    if (i >= n - fo) g *= te::AudioFadeCurve::alphaToGainForType (ac->getFadeOutType(), (float) (n - i) / (float) fo);
                    if (g < 1.0f)
                        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
                            audio.setSample (ch, i, audio.getSample (ch, i) * g);
                }
            }
            auto at = (int) ((startOf (*c) - from) * rate);
            auto n = jmin (audio.getNumSamples(), mix.getNumSamples() - at);
            if (at < 0 || n <= 0) continue;
            for (int ch = 0; ch < mix.getNumChannels(); ++ch)
                mix.addFrom (ch, at, audio, jmin (ch, audio.getNumChannels() - 1), 0, n);
        }

        auto folder = audioFilesFolder();
        folder.createDirectory();
        auto file = folder.getNonexistentChildFile (File::createLegalFileName (target.getName() + " comp"), ".wav", false);
        {
            WavAudioFormat wav;
            std::unique_ptr<OutputStream> os (file.createOutputStream());
            if (os == nullptr) { error = "Can't write " + file.getFullPathName(); return {}; }
            std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (os.get(), rate, (unsigned int) mix.getNumChannels(), 24, {}, 0));
            if (w == nullptr) { error = "Can't write the comp file."; return {}; }
            os.release();
            w->writeFromAudioSampleBuffer (mix, 0, mix.getNumSamples());
        }

        beginAction ("Flatten comp to " + target.getName());
        te::ClipPosition pos { { te::TimePosition::fromSeconds (from), te::TimePosition::fromSeconds (to) }, {} };
        auto made = target.insertWaveClip (target.getName() + " comp", file, pos, false);
        if (made != nullptr) made->getSourceFileReference().setToDirectFileReference (file, false);
        if (clearLanes)
            for (auto* c : laneClips (rec))
                if (endOf (*c) > from && startOf (*c) < to)
                    c->removeFromParent();
        notifyChanged();
        return made;
    }

    //==============================================================================
    File SessionController::trashFolder() const
    {
        return audioFilesFolder().getParentDirectory().getChildFile ("Trash");
    }

    int SessionController::trashFileCount (int64* bytes) const
    {
        auto files = trashFolder().findChildFiles (File::findFiles, true);
        if (bytes != nullptr)
        {
            *bytes = 0;
            for (auto& f : files) *bytes += f.getSize();
        }
        return files.size();
    }

    bool SessionController::emptyTrash()
    {
        auto t = trashFolder();
        return ! t.exists() || t.deleteRecursively();
    }

    // Removes the muted take pieces. Take files nothing plays any more go to the project's Trash
    // folder (the clips are pointed there first, so Cmd+Z still works until you empty the Trash).
    int SessionController::deleteUnusedTakes (te::AudioTrack& track, String& summary)
    {
        Array<te::Clip*> remove;
        for (auto* c : laneClips (track))
            if (c->isMuted()) remove.add (c);
        if (remove.isEmpty()) { summary = "No muted takes to delete."; return 0; }

        // Files still used by any clip that stays
        std::set<String> used;
        for (auto* t : getTracks())
            for (auto* c : t->getClips())
                if (! remove.contains (c))
                    if (auto* w = dynamic_cast<te::WaveAudioClip*> (c))
                        used.insert (w->getOriginalFile().getFullPathName());

        beginAction ("Delete unused takes");
        std::map<String, File> moved;
        auto trash = trashFolder();
        for (auto* c : remove)
        {
            if (auto* w = dynamic_cast<te::WaveAudioClip*> (c))
            {
                auto f = w->getOriginalFile();
                auto key = f.getFullPathName();
                // The first piece of an unused take moves its file; later pieces of the same take reuse that move
                if (moved.count (key) == 0 && used.count (key) == 0 && f.existsAsFile())
                {
                    trash.createDirectory();
                    auto dest = trash.getNonexistentChildFile (f.getFileNameWithoutExtension(), f.getFileExtension(), false);
                    if (f.moveFileTo (dest)) moved[key] = dest;
                }
                // Point the clip at the Trash copy outside the undo history: Cmd+Z then brings back a
                // clip that still plays (an undoable change here would be undone too, back to the old path).
                if (moved.count (key) > 0)
                    c->state.setProperty (te::IDs::source, moved[key].getFullPathName(), nullptr);
            }
            c->removeFromParent();
        }

        // Close the gaps: lanes that still have clips are renumbered from the top
        std::set<int> lanes;
        for (auto* c : laneClips (track)) lanes.insert (takeLaneOf (*c));
        int k = 0;
        for (auto lane : lanes)
        {
            if (lane != k)
                for (auto* c : laneClips (track, lane)) setTakeLane (*c, k);
            ++k;
        }
        summary = String (remove.size()) + " muted piece" + (remove.size() == 1 ? "" : "s") + " deleted"
                  + (moved.empty() ? String (".") : "; " + String ((int) moved.size()) + " take file" + (moved.size() == 1 ? "" : "s") + " moved to the Trash folder.");
        notifyChanged();
        return remove.size();
    }

    void SessionController::setTakesCollapsed (te::AudioTrack& t, bool c)
    {
        t.state.setProperty ("mixchiveTakesCollapsed", c, nullptr);
        notifyChanged();
    }

    bool SessionController::areTakesCollapsed (te::AudioTrack& t) const
    {
        return (bool) t.state.getProperty ("mixchiveTakesCollapsed", false);
    }

    void SessionController::setTakeLaneHeight (te::AudioTrack& t, int h)
    {
        t.state.setProperty ("mixchiveTakeHeight", jlimit (30, 120, h), nullptr);
        notifyChanged();
    }

    int SessionController::takeLaneHeight (te::AudioTrack& t) const
    {
        return jlimit (30, 120, (int) t.state.getProperty ("mixchiveTakeHeight", 44));
    }
}
