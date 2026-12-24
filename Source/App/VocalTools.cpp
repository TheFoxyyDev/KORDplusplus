// Vocal tools: strip silence, clip gain riding, adlib assistant, doubles and harmonies,
// align to the lead, timeline notes and the song checklist.

#include "SessionController.h"
#include "PitchEngine.h"
#include "AudioHelpers.h"
#include <set>

namespace mixchive
{
    using namespace juce;
    using namespace audiohelp;

    namespace
    {
        // Cuts a clip at the edges of `keep` (edit times). Pieces outside `keep` are removed when
        // removeOutside, else kept. New cut edges get `fade`. Returns the pieces (in time order).
        Array<te::Clip*> cutClip (te::Clip& clip, const std::vector<std::pair<double, double>>& keep, bool removeOutside, double fade)
        {
            auto* track = clip.getClipTrack();
            Array<te::Clip*> pieces;
            if (track == nullptr) return pieces;

            auto s0 = startOf (clip), e0 = endOf (clip);
            std::vector<double> cuts;
            for (auto& [a, b] : keep)
            {
                if (a > s0 + 0.005 && a < e0 - 0.005) cuts.push_back (a);
                if (b > s0 + 0.005 && b < e0 - 0.005) cuts.push_back (b);
            }
            std::sort (cuts.begin(), cuts.end());
            cuts.erase (std::unique (cuts.begin(), cuts.end(), [] (double x, double y) { return std::abs (x - y) < 0.005; }), cuts.end());

            pieces.add (&clip);
            for (auto t : cuts)
            {
                auto* last = pieces.getLast();
                if (t > startOf (*last) + 0.005 && t < endOf (*last) - 0.005)
                    if (auto* right = track->splitClip (*last, te::TimePosition::fromSeconds (t)))
                        pieces.add (right);
            }

            auto isCut = [&] (double x) { for (auto c : cuts) if (std::abs (c - x) < 0.005) return true; return false; };
            Array<te::Clip*> kept;
            for (auto* p : pieces)
            {
                auto mid = (startOf (*p) + endOf (*p)) * 0.5;
                bool inside = false;
                for (auto& [a, b] : keep) inside |= mid >= a && mid <= b;
                if (removeOutside && ! inside) { p->removeFromParent(); continue; }
                if (auto* ac = dynamic_cast<te::AudioClipBase*> (p))
                {
                    auto len = endOf (*p) - startOf (*p);
                    auto f = jmin (fade, len * 0.25);
                    if (isCut (startOf (*p)) && ac->getFadeIn().inSeconds() < f)  ac->setFadeIn (te::TimeDuration::fromSeconds (f));
                    if (isCut (endOf (*p)) && ac->getFadeOut().inSeconds() < f)   ac->setFadeOut (te::TimeDuration::fromSeconds (f));
                }
                kept.add (p);
            }
            return kept;
        }

        bool nameHas (te::Track& t, std::initializer_list<const char*> words)
        {
            auto n = t.getName().toLowerCase();
            for (auto* w : words) if (n.contains (w)) return true;
            return false;
        }

        File writeWav (const File& file, const AudioBuffer<float>& audio, double sr)
        {
            WavAudioFormat wav;
            file.deleteFile();
            std::unique_ptr<OutputStream> os (file.createOutputStream());
            if (os == nullptr) return {};
            std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (os.get(), sr, (unsigned int) audio.getNumChannels(), 24, {}, 0));
            if (w == nullptr) return {};
            os.release();
            w->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
            return file;
        }
    }

    //==============================================================================
    std::vector<std::pair<double, double>> SessionController::soundRanges (te::Clip& clip, double minGap, double pad)
    {
        std::vector<std::pair<double, double>> out;
        AudioBuffer<float> audio;
        double sr = 0;
        auto s0 = startOf (clip), e0 = endOf (clip);
        if (! readClip (clip, s0, e0, audio, sr)) return out;

        constexpr double frame = 0.01;
        auto rms = frameRms (toMono (audio), sr, frame);
        auto loud = percentile (rms, 0.95f);
        auto threshold = jmax (loud * 0.01f, 0.0018f);   // 40 dB under the loud parts, never under -55 dBFS

        std::vector<std::pair<double, double>> runs;
        int start = -1;
        for (int i = 0; i <= (int) rms.size(); ++i)
        {
            auto on = i < (int) rms.size() && rms[(size_t) i] > threshold;
            if (on && start < 0) start = i;
            if (! on && start >= 0) { runs.push_back ({ s0 + start * frame, s0 + i * frame }); start = -1; }
        }
        // Join runs separated by less than minGap, drop clicks shorter than 50 ms
        for (auto& r : runs)
        {
            if (! out.empty() && r.first - out.back().second < minGap) out.back().second = r.second;
            else out.push_back (r);
        }
        std::vector<std::pair<double, double>> padded;
        for (auto& [a, b] : out)
            if (b - a >= 0.05)
                padded.push_back ({ jmax (s0, a - pad), jmin (e0, b + pad) });
        // Padding can make neighbours touch: join them
        std::vector<std::pair<double, double>> joined;
        for (auto& r : padded)
        {
            if (! joined.empty() && r.first <= joined.back().second) joined.back().second = jmax (joined.back().second, r.second);
            else joined.push_back (r);
        }
        return joined;
    }

    // Only silences of a second or more are taken out, with 0.3 s of room left on each side.
    int SessionController::stripSilence (const Array<te::Clip::Ptr>& clips, String& summary)
    {
        beginAction ("Strip silence");
        int removedGaps = 0, pieces = 0;
        double removedSeconds = 0;
        for (auto& c : clips)
        {
            auto ranges = soundRanges (*c, 1.0, 0.3);
            if (ranges.empty()) continue;
            double kept = 0;
            for (auto& [a, b] : ranges) kept += b - a;
            auto before = endOf (*c) - startOf (*c);
            if (before - kept < 0.5) continue;   // nothing big to take out
            removedSeconds += before - kept;
            auto made = cutClip (*c, ranges, true, 0.03);
            pieces += made.size();
            removedGaps += jmax (0, (int) ranges.size() - 1) + (ranges.front().first > startOf (*c) + 0.01 ? 1 : 0);
        }
        notifyChanged();
        summary = removedSeconds > 0 ? "Silence taken out: " + String (removedSeconds, 1) + " s in " + String (pieces) + " pieces "
                                       "(only gaps of 1 s or more; 0.3 s of room kept around every phrase, with fades)."
                                     : "No long silences found (it only cuts gaps of 1 s or more).";
        return removedGaps;
    }

    // Every phrase is brought toward the middle level of all phrases (at most 6 dB either way),
    // as clip gain, so the compressor after it works less hard.
    int SessionController::rideClipGain (const Array<te::Clip::Ptr>& clips, String& summary)
    {
        struct Phrase { te::Clip::Ptr clip; double a, b; float db; };
        std::vector<Phrase> phrases;
        for (auto& c : clips)
        {
            AudioBuffer<float> audio;
            double sr = 0;
            for (auto& [a, b] : soundRanges (*c, 0.35, 0.05))
                if (readClip (*c, a, b, audio, sr))
                {
                    auto rms = frameRms (toMono (audio), sr, 0.02);
                    auto loud = percentile (rms, 0.9f);
                    float sum = 0; int n = 0;
                    for (auto v : rms) if (v > loud * 0.25f) { sum += v * v; ++n; }
                    auto db = Decibels::gainToDecibels (std::sqrt (sum / (float) jmax (1, n)));
                    if (db > -50.0f) phrases.push_back ({ c, a, b, db });
                }
        }
        if (phrases.size() < 2) { summary = "Not enough phrases to even out."; return 0; }

        std::vector<float> levels;
        for (auto& p : phrases) levels.push_back (p.db);
        auto target = percentile (levels, 0.5f);

        beginAction ("Even out vocal level");
        int changed = 0;
        float lo = 0, hi = 0;
        for (auto& c : clips)
        {
            std::vector<Phrase*> mine;
            for (auto& p : phrases) if (p.clip == c) mine.push_back (&p);
            if (mine.empty()) continue;

            // Cut in the middle of the gaps between phrases (silence), so a cut never clicks
            std::vector<std::pair<double, double>> parts;
            auto s0 = startOf (*c), e0 = endOf (*c);
            for (size_t i = 0; i < mine.size(); ++i)
            {
                auto a = i == 0 ? s0 : (mine[i - 1]->b + mine[i]->a) * 0.5;
                auto b = i + 1 == mine.size() ? e0 : (mine[i]->b + mine[i + 1]->a) * 0.5;
                parts.push_back ({ a, b });
            }
            auto pieces = cutClip (*c, parts, false, 0.01);
            for (auto* piece : pieces)
            {
                auto mid = (startOf (*piece) + endOf (*piece)) * 0.5;
                for (size_t k = 0; k < parts.size(); ++k)
                    if (mid >= parts[k].first && mid <= parts[k].second)
                    {
                        auto g = jlimit (-6.0f, 6.0f, target - mine[k]->db);
                        if (std::abs (g) >= 0.5f)
                            if (auto* ac = dynamic_cast<te::AudioClipBase*> (piece))
                            {
                                ac->setGainDB (ac->getGainDB() + g);
                                ++changed;
                                lo = jmin (lo, g); hi = jmax (hi, g);
                            }
                        break;
                    }
            }
        }
        notifyChanged();
        summary = changed > 0 ? String (changed) + " phrases evened out (" + String (lo, 1) + " to +" + String (hi, 1) + " dB clip gain, toward "
                                + String (target, 1) + " dBFS). Cmd+Z undoes."
                              : "The phrases are already within half a dB of each other.";
        return changed;
    }

    // One long adlib pass: cut at the pauses, every adlib to the next Adlib track in turn, in time.
    int SessionController::spreadAdlibs (te::Clip& clip, String& summary)
    {
        auto* source = dynamic_cast<te::AudioTrack*> (clip.getClipTrack());
        Array<te::AudioTrack*> targets;
        for (auto* t : getTracks())
            if (nameHas (*t, { "adlib", "ad-lib", "ad lib" }) && ! isReturn (*t))
                targets.add (t);
        while (targets.size() > 2) targets.removeLast();
        if (targets.isEmpty()) { summary = "Make a track with \"Adlib\" in its name first (e.g. Adlib 1 and Adlib 2)."; return 0; }

        auto ranges = soundRanges (clip, 0.4, 0.12);
        if (ranges.empty()) { summary = "No adlibs found in this clip (it's silent)."; return 0; }

        beginAction ("Spread adlibs");
        auto pieces = cutClip (clip, ranges, true, 0.02);
        int i = 0;
        for (auto* p : pieces)
        {
            auto* t = targets[i++ % targets.size()];
            if (p->getClipTrack() != t) p->moveTo (*t);
            if (takeLaneOf (*p) >= 0) { setTakeLane (*p, -1); p->setMuted (false); }
        }
        ignoreUnused (source);
        notifyChanged();
        StringArray names;
        for (auto* t : targets) names.add (t->getName());
        summary = String (pieces.size()) + " adlibs cut at the pauses and spread over " + names.joinIntoString (" and ") + ", in time. Cmd+Z undoes.";
        return pieces.size();
    }

    //==============================================================================
    float SessionController::diatonicShift (float midi, int keyRoot, bool minor, int steps)
    {
        if (keyRoot < 0)   // no key: a major 3rd / perfect 5th
            return steps == 2 ? 4.0f : steps == 4 ? 7.0f : steps == -2 ? -3.0f : (float) steps * 2.0f;

        static const int majorScale[] = { 0, 2, 4, 5, 7, 9, 11 }, minorScale[] = { 0, 2, 3, 5, 7, 8, 10 };
        auto* scale = minor ? minorScale : majorScale;
        auto note = (int) std::round (midi);
        auto rel = ((note - keyRoot) % 12 + 12) % 12;
        int degree = 0, best = 99;
        for (int d = 0; d < 7; ++d)
            if (auto dist = std::abs (scale[d] - rel); dist < best) { best = dist; degree = d; }
        auto target = degree + steps;
        auto octave = (int) std::floor ((float) target / 7.0f);
        auto deg = ((target % 7) + 7) % 7;
        return (float) (scale[deg] + 12 * octave - scale[degree]);
    }

    void SessionController::makeVoiceCopy (te::Clip& clip, VoiceCopy kind, std::function<void (const String&)> done)
    {
        AudioBuffer<float> audio;
        double sr = 0;
        auto* track = dynamic_cast<te::AudioTrack*> (clip.getClipTrack());
        if (track == nullptr || ! readClip (clip, startOf (clip), endOf (clip), audio, sr))
        {
            if (done) done ("This clip's audio can't be read.");
            return;
        }

        auto root = getKeyRoot();
        auto minor = isMinorKey();
        auto start = startOf (clip);
        auto trackName = track->getName();
        auto label = kind == VoiceCopy::doubleTrack ? String ("Double") : kind == VoiceCopy::thirdUp ? String ("Harmony 3rd up")
                   : kind == VoiceCopy::fifthUp ? String ("Harmony 5th up") : String ("Harmony 3rd down");
        te::AudioTrack::Ptr source (track);
        auto aliveFlag = alive;
        auto folder = audioFilesFolder();

        if (done) done ("Making the " + label.toLowerCase() + " in the background...");

        Thread::launch ([this, aliveFlag, audio = std::move (audio), sr, kind, root, minor, start, trackName, label, source, folder, done]() mutable
        {
            auto mono = toMono (audio);
            auto analysis = pitch::analyse (mono, sr);
            auto notes = pitch::segment (analysis);
            Random rng ((int64) trackName.hashCode());
            for (auto& n : notes)
            {
                if (kind == VoiceCopy::doubleTrack)
                    n.shift = (rng.nextBool() ? 1.0f : -1.0f) * (0.05f + 0.05f * rng.nextFloat());   // 5-10 cents off, like a second take
                else
                    n.shift = diatonicShift (n.pitch, root, minor, kind == VoiceCopy::thirdUp ? 2 : kind == VoiceCopy::fifthUp ? 4 : -2);
            }
            auto out = pitch::render (mono, analysis, pitch::targetCurve (analysis, notes));

            MessageManager::callAsync ([this, aliveFlag, out = std::move (out), sr, kind, start, trackName, label, source, folder, done]
            {
                if (! aliveFlag->load()) return;
                folder.createDirectory();
                auto file = writeWav (folder.getNonexistentChildFile (File::createLegalFileName (trackName + " " + label), ".wav", false), out, sr);
                if (file == File()) { if (done) done ("Couldn't write the " + label.toLowerCase() + " file."); return; }

                beginAction ("Make " + label.toLowerCase());
                auto name = trackName + " " + label;
                te::AudioTrack* target = nullptr;
                for (auto* t : getTracks()) if (t->getName() == name) target = t;
                if (target == nullptr) target = addTrack (name, source->getParentFolderTrack());
                if (target == nullptr) { if (done) done ("Couldn't make a track for it."); return; }

                // A double sits a little late and a little lower, like a real second take
                auto offset = kind == VoiceCopy::doubleTrack ? 0.018 : 0.0;
                auto len = out.getNumSamples() / sr;
                te::ClipPosition pos { { te::TimePosition::fromSeconds (start + offset), te::TimePosition::fromSeconds (start + offset + len) }, {} };
                if (auto made = target->insertWaveClip (name, file, pos, false))
                {
                    made->getSourceFileReference().setToDirectFileReference (file, false);
                    if (auto* ac = dynamic_cast<te::AudioClipBase*> (made.get()))
                        ac->setGainDB (kind == VoiceCopy::doubleTrack ? -3.0f : -5.0f);
                }
                notifyChanged();
                if (done) done (label + " made on \"" + name + "\""
                                + (kind == VoiceCopy::doubleTrack ? String (" (18 ms later, 5-10 cents off per note, -3 dB).")
                                                                   : String (" (in the song's key, -5 dB). Pan it away from the lead for width.")));
            });
        });
    }

    //==============================================================================
    te::AudioTrack* SessionController::findLeadTrack (te::AudioTrack* notThis)
    {
        for (auto* t : getTracks())
            if (t != notThis && nameHas (*t, { "main", "lead" }) && ! t->getClips().isEmpty())
                return t;
        return nullptr;
    }

    // Word by word: the dub is cut in its small gaps and each word is moved to where the same
    // word starts in the lead (found with dynamic time warping on loudness and brightness).
    int SessionController::alignToLead (te::Clip& dub, te::AudioTrack& lead, String& summary)
    {
        auto s0 = startOf (dub), e0 = endOf (dub);
        constexpr double frame = 0.01, margin = 0.3;

        AudioBuffer<float> dubAudio;
        double sr = 0;
        if (! readClip (dub, s0, e0, dubAudio, sr)) { summary = "This clip's audio can't be read."; return 0; }

        // The lead over the same stretch (plus a margin), mixed from its playing clips
        auto g0 = jmax (0.0, s0 - margin), g1 = e0 + margin;
        AudioBuffer<float> guide (1, (int) ((g1 - g0) * sr) + 1);
        guide.clear();
        bool any = false;
        for (auto* c : lead.getClips())
        {
            if (c->isMuted() || endOf (*c) <= g0 || startOf (*c) >= g1) continue;
            AudioBuffer<float> part;
            double psr = 0;
            if (! readClip (*c, g0, g1, part, psr) || std::abs (psr - sr) > 1.0) continue;
            auto at = (int) ((jmax (g0, startOf (*c)) - g0) * sr);
            auto m = toMono (part);
            guide.addFrom (0, at, m, 0, 0, jmin (m.getNumSamples(), guide.getNumSamples() - at));
            any = true;
        }
        if (! any) { summary = lead.getName() + " has no audio under this clip."; return 0; }

        auto features = [&] (const AudioBuffer<float>& mono)
        {
            auto hop = (int) (frame * sr);
            std::vector<std::array<float, 2>> f;
            for (int i = 0; i + hop <= mono.getNumSamples(); i += hop)
            {
                auto* d = mono.getReadPointer (0, i);
                double e = 0, de = 0;
                for (int k = 0; k < hop; ++k) { e += d[k] * d[k]; if (k > 0) de += (d[k] - d[k - 1]) * (d[k] - d[k - 1]); }
                auto db = (float) jmax (-60.0, 10.0 * std::log10 (e / hop + 1.0e-12));
                auto bright = (float) std::sqrt (de / (e + 1.0e-9));
                f.push_back ({ db, bright });
            }
            for (int k = 0; k < 2; ++k)   // normalise each feature
            {
                double mean = 0, var = 0;
                for (auto& x : f) mean += x[(size_t) k];
                mean /= std::max<size_t> (1, f.size());
                for (auto& x : f) var += (x[(size_t) k] - mean) * (x[(size_t) k] - mean);
                auto sd = (float) std::sqrt (var / std::max<size_t> (1, f.size())) + 1.0e-6f;
                for (auto& x : f) x[(size_t) k] = (x[(size_t) k] - (float) mean) / sd;
            }
            return f;
        };
        auto fd = features (toMono (dubAudio)), fg = features (guide);
        auto n = (int) fd.size(), m = (int) fg.size();
        if (n < 10 || m < 10) { summary = "The clip is too short to align."; return 0; }

        // DTW in a band of +-250 ms around "same time"
        const int band = 25, base = (int) ((s0 - g0) / frame);
        const float inf = 1.0e9f;
        std::vector<std::vector<float>> cost ((size_t) n, std::vector<float> (2 * band + 1, inf));
        auto dist = [&] (int i, int j) { auto a = fd[(size_t) i][0] - fg[(size_t) j][0], b = fd[(size_t) i][1] - fg[(size_t) j][1]; return a * a + 0.5f * b * b; };
        auto at = [&] (int i, int j) -> float { auto k = j - (i + base) + band; return (i < 0 || k < 0 || k > 2 * band || j < 0 || j >= m) ? inf : cost[(size_t) i][(size_t) k]; };
        for (int i = 0; i < n; ++i)
            for (int k = 0; k <= 2 * band; ++k)
            {
                auto j = i + base + k - band;
                if (j < 0 || j >= m) continue;
                auto best = (i == 0) ? 0.0f : jmin (at (i - 1, j - 1), at (i - 1, j), at (i, j - 1));
                if (i == 0 && k > 0) best = jmin (best + 0.0f, at (i, j - 1));
                cost[(size_t) i][(size_t) k] = dist (i, j) + best;
            }
        // Back-track: for every dub frame, the guide frame it matches
        std::vector<int> map ((size_t) n, 0);
        {
            int i = n - 1, j = -1;
            float bestEnd = inf;
            for (int k = 0; k <= 2 * band; ++k)
                if (cost[(size_t) i][(size_t) k] < bestEnd) { bestEnd = cost[(size_t) i][(size_t) k]; j = i + base + k - band; }
            if (j < 0) { summary = "Couldn't match this clip to the lead."; return 0; }
            while (i >= 0)
            {
                map[(size_t) i] = j;
                if (i == 0) break;
                auto d = at (i - 1, j - 1), u = at (i - 1, j), l = at (i, j - 1);
                if (d <= u && d <= l) { --i; --j; }
                else if (u <= l)      { --i; }
                else                  { --j; }
            }
        }

        // Words in the dub (short gaps split them) and how far each has to move
        auto words = soundRanges (dub, 0.06, 0.0);
        if (words.size() < 1) { summary = "No words found in this clip."; return 0; }
        std::vector<double> shifts;
        for (auto& [a, b] : words)
        {
            auto i = jlimit (0, n - 1, (int) ((a - s0) / frame));
            auto target = g0 + map[(size_t) i] * frame;
            shifts.push_back (jlimit (-0.15, 0.15, target - a));
        }

        beginAction ("Align to " + lead.getName());
        std::vector<std::pair<double, double>> parts;
        for (size_t w = 0; w < words.size(); ++w)
        {
            auto a = w == 0 ? s0 : (words[w - 1].second + words[w].first) * 0.5;
            auto b = w + 1 == words.size() ? e0 : (words[w].second + words[w + 1].first) * 0.5;
            parts.push_back ({ a, b });
        }
        auto pieces = cutClip (dub, parts, false, 0.005);
        int movedCount = 0;
        double total = 0, biggest = 0;
        for (auto* p : pieces)
        {
            auto mid = (startOf (*p) + endOf (*p)) * 0.5;
            for (size_t w = 0; w < parts.size(); ++w)
                if (mid >= parts[w].first && mid <= parts[w].second)
                {
                    auto d = shifts[w];
                    if (std::abs (d) >= 0.006)
                    {
                        p->setStart (te::TimePosition::fromSeconds (jmax (0.0, startOf (*p) + d)), false, true);
                        ++movedCount;
                        total += std::abs (d);
                        biggest = jmax (biggest, std::abs (d));
                    }
                    break;
                }
        }
        notifyChanged();
        summary = movedCount > 0 ? String (movedCount) + " of " + String ((int) words.size()) + " words moved to line up with " + lead.getName()
                                   + " (average " + String (roundToInt (1000.0 * total / movedCount)) + " ms, biggest " + String (roundToInt (1000.0 * biggest)) + " ms). Cmd+Z undoes."
                                 : "Already in time with " + lead.getName() + " (every word within 6 ms).";
        return movedCount;
    }

    //==============================================================================
    namespace { const Identifier notesType ("MIXCHIVENOTES"), noteType ("NOTE"), checkType ("MIXCHIVECHECKLIST"), itemType ("ITEM"); }

    std::vector<SessionController::TimelineNote> SessionController::getNotes()
    {
        std::vector<TimelineNote> out;
        for (auto v : edit->state.getChildWithName (notesType))
            out.push_back ({ (double) v["time"], v["text"].toString() });
        std::stable_sort (out.begin(), out.end(), [] (auto& a, auto& b) { return a.time < b.time; });
        return out;
    }

    static ValueTree sortedNoteAt (ValueTree notes, int index)
    {
        std::vector<ValueTree> v;
        for (auto c : notes) v.push_back (c);
        std::stable_sort (v.begin(), v.end(), [] (auto& a, auto& b) { return (double) a["time"] < (double) b["time"]; });
        return isPositiveAndBelow (index, (int) v.size()) ? v[(size_t) index] : ValueTree();
    }

    void SessionController::addNote (double seconds, const String& text)
    {
        if (text.trim().isEmpty()) return;
        beginAction ("Add note");
        auto notes = edit->state.getOrCreateChildWithName (notesType, &edit->getUndoManager());
        ValueTree n (noteType);
        n.setProperty ("time", seconds, nullptr);
        n.setProperty ("text", text.trim(), nullptr);
        notes.appendChild (n, &edit->getUndoManager());
        notifyChanged();
    }

    void SessionController::editNote (int index, const String& text)
    {
        auto n = sortedNoteAt (edit->state.getChildWithName (notesType), index);
        if (! n.isValid()) return;
        if (text.trim().isEmpty()) { removeNote (index); return; }
        beginAction ("Edit note");
        n.setProperty ("text", text.trim(), &edit->getUndoManager());
        notifyChanged();
    }

    void SessionController::removeNote (int index)
    {
        auto notes = edit->state.getChildWithName (notesType);
        auto n = sortedNoteAt (notes, index);
        if (! n.isValid()) return;
        beginAction ("Delete note");
        notes.removeChild (n, &edit->getUndoManager());
        notifyChanged();
    }

    //==============================================================================
    // The checklist: ticks itself from what's in the session; you can tick, untick or hide any item.
    std::vector<SessionController::CheckItem> SessionController::checklist()
    {
        auto list = edit->state.getChildWithName (checkType);
        auto stateOf = [&] (const String& key) -> int
        {
            for (auto v : list) if (v["key"].toString() == key) return (int) v["state"];
            return -1;
        };

        auto hasAudio = [&] (std::initializer_list<const char*> words, double from = -1, double to = -1)
        {
            for (auto* t : getTracks())
                if (nameHas (*t, words))
                    for (auto* c : t->getClips())
                        if (! c->isMuted() && (from < 0 || (endOf (*c) > from + 0.5 && startOf (*c) < to - 0.5)))
                            return true;
            return false;
        };

        std::vector<CheckItem> out;
        auto addAuto = [&] (const String& key, const String& text, bool isDone)
        {
            auto st = stateOf (key);
            if (st == 2) return;   // hidden
            out.push_back ({ key, text, st < 0 ? isDone : st == 1, true, st >= 0 });
        };

        addAuto ("beat", "Beat in the session", hasAudio ({ "beat", "instrumental", "instr" }));
        auto markers = getMarkers();
        if (markers.empty())
            addAuto ("vocals", "Main vocals", hasAudio ({ "main", "lead" }));
        for (size_t i = 0; i < markers.size(); ++i)
        {
            auto r = sectionRange ((int) i);
            addAuto ("sec:" + markers[i].name + ":" + String ((int) i), markers[i].name + ": main vocals",
                     hasAudio ({ "main", "lead" }, r.getStart().inSeconds(), r.getEnd().inSeconds()));
        }
        addAuto ("adlibs", "Adlibs", hasAudio ({ "adlib", "ad-lib", "ad lib" }));
        addAuto ("doubles", "Doubles / harmonies", hasAudio ({ "double", "harmony", "dbl", "harm" }));
        addAuto ("mix", "Mix", false);
        auto bounces = audioFilesFolder().getParentDirectory().getChildFile ("Bounces");
        addAuto ("master", "Master / bounce", bounces.isDirectory() && ! bounces.findChildFiles (File::findFiles, true).isEmpty());

        for (auto v : list)
            if (v["key"].toString().startsWith ("user:"))
                out.push_back ({ v["key"].toString(), v["text"].toString(), (int) v["state"] == 1, false, false });
        return out;
    }

    void SessionController::setCheckState (const String& key, int state)
    {
        auto list = edit->state.getOrCreateChildWithName (checkType, &edit->getUndoManager());
        for (auto v : list)
            if (v["key"].toString() == key)
            {
                if (state < 0 && ! key.startsWith ("user:")) list.removeChild (v, &edit->getUndoManager());
                else v.setProperty ("state", jmax (0, state), &edit->getUndoManager());
                notifyChanged();
                return;
            }
        if (state < 0) return;
        ValueTree v (itemType);
        v.setProperty ("key", key, nullptr);
        v.setProperty ("state", state, nullptr);
        list.appendChild (v, &edit->getUndoManager());
        notifyChanged();
    }

    void SessionController::addCheckItem (const String& text)
    {
        if (text.trim().isEmpty()) return;
        auto list = edit->state.getOrCreateChildWithName (checkType, &edit->getUndoManager());
        ValueTree v (itemType);
        v.setProperty ("key", "user:" + Uuid().toString(), nullptr);
        v.setProperty ("text", text.trim(), nullptr);
        v.setProperty ("state", 0, nullptr);
        list.appendChild (v, &edit->getUndoManager());
        notifyChanged();
    }

    void SessionController::removeCheckItem (const String& key)
    {
        if (! key.startsWith ("user:")) { setCheckState (key, 2); return; }   // built-in items are hidden
        auto list = edit->state.getChildWithName (checkType);
        for (auto v : list)
            if (v["key"].toString() == key) { list.removeChild (v, &edit->getUndoManager()); break; }
        notifyChanged();
    }
}
