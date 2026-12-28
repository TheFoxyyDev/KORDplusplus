#include "StemImport.h"
#include "BeatSetup.h"
#include "Theme.h"
#include <juce_dsp/juce_dsp.h>

namespace mixchive::stems
{
    using namespace juce;

    //==============================================================================
    const char* roleName (Role r)
    {
        switch (r)
        {
            case Role::beat:        return "Beat / instrumental";
            case Role::leadVocal:   return "Lead vocal";
            case Role::doubleVocal: return "Double";
            case Role::adlib:       return "Adlib";
            case Role::harmony:     return "Harmony / backing";
            case Role::fxVocal:     return "FX vocal";
            case Role::kick:        return "Kick";
            case Role::bass:        return "808 / bass";
            case Role::drums:       return "Drums / perc";
            case Role::music:       return "Music (keys, synths...)";
            case Role::fx:          return "FX / risers";
            case Role::roughMix:    return "Rough mix (reference)";
            case Role::other:       return "Other";
            case Role::ignore:      return "Don't import";
            default:                return "";
        }
    }

    bool isVocal (Role r)      { return r == Role::leadVocal || r == Role::doubleVocal || r == Role::adlib || r == Role::harmony || r == Role::fxVocal; }
    bool isInstrument (Role r) { return r == Role::beat || r == Role::kick || r == Role::bass || r == Role::drums || r == Role::music || r == Role::fx || r == Role::other; }

    Role roleFromName (const String& fileName)
    {
        auto n = " " + fileName.toLowerCase().replaceCharacters ("_-.()[]", "       ") + " ";
        auto has = [&] (std::initializer_list<const char*> words)
        {
            for (auto* w : words) if (n.contains (w)) return true;
            return false;
        };
        if (has ({ "rough", " ref ", "reference", "demo mix", " mix ", "2mix", " 2 mix" }) && ! has ({ " stem" }))  return Role::roughMix;
        if (has ({ "adlib", "ad lib", " adl", " ads " }))                                                       return Role::adlib;
        if (has ({ "dbl", "double", " dub", " dubs" }))                                                          return Role::doubleVocal;
        if (has ({ "harm", " bgv", " bg ", "backing", " stack", " choir", " oohs", " ahhs" }))                   return Role::harmony;
        if (has ({ "fx vox", "vox fx", "fx vocal", "vocal fx", "phone", "telephone", " chop", "vocal chop" }))   return Role::fxVocal;
        if (has ({ "vox", "vocal", " lead ", " main ", " verse", " hook", " chorus", "acapella", "acappella" }))  return Role::leadVocal;
        if (has ({ "instrumental", " inst ", " instr", " beat", "2trk", "2 track", "2track", " prod " }))         return Role::beat;
        if (has ({ " kick", " kck", " kik" }))                                                                    return Role::kick;
        if (has ({ "808", " bass", " sub " }))                                                                    return Role::bass;
        if (has ({ " snare", " clap", " hat", " hh ", " hihat", " perc", " drum", " rim", " ride", " crash", " tom", " shaker" })) return Role::drums;
        if (has ({ " fx ", " riser", " sweep", " impact", " transition", " noise", " uplifter", " downlifter" })) return Role::fx;
        if (has ({ " key", " piano", " synth", " pad", " guitar", " gtr", " pluck", " bell", " melody", " lead synth", " strings", " flute", " organ", " arp", " sample", " chord" })) return Role::music;
        return Role::other;
    }

    String FileInfo::summaryLine() const
    {
        if (! analysed) return "checking...";
        if (! readable) return "can't be read";
        auto mins = (int) (seconds / 60.0), secs = (int) std::fmod (seconds, 60.0);
        return String (sampleRate / 1000.0, sampleRate == 44100.0 ? 1 : 0) + " kHz / " + String (bits) + "-bit / "
               + (channels == 1 ? "mono" : channels == 2 ? "stereo" : String (channels) + " ch") + " / "
               + String (mins) + ":" + String (secs).paddedLeft ('0', 2);
    }

    //==============================================================================
    namespace
    {
        struct Extra { float quiet45 = 0, quiet20 = 0, crestDb = 99, nearPeak = 0; };
        std::map<String, Extra> extras;   // per file, for issues that depend on the role
        CriticalSection extrasLock;

        constexpr double bandHop = 0.25;
        const float bandEdges[] = { 20, 120, 400, 1500, 4000, 9000, 20000 };
    }

    static void updateIssues (FileInfo& f, const StringArray& pairIssues)
    {
        f.issues.clear();
        if (! f.readable) { f.issues.add ("Can't be read"); return; }
        if (f.silent) { f.issues.add ("Silent (nothing above -60 dBFS)"); }
        if (f.clipSpots > 0) f.issues.add ("Clipped in " + String (f.clipSpots) + " spot" + (f.clipSpots == 1 ? "" : "s"));
        if (f.fakeStereo) f.issues.add ("Stereo file, but mono inside (left = right)");
        if (f.channels == 2 && ! f.fakeStereo && f.lrCorrelation < -0.3f) f.issues.add ("Left and right partly out of phase");

        Extra x;
        { const ScopedLock sl (extrasLock); x = extras[f.file.getFullPathName()]; }
        if (! f.silent)
        {
            if (x.crestDb < 8.0f && f.peakDb > -1.5f && x.nearPeak > 0.0005f && f.role != Role::roughMix && f.role != Role::beat)
                f.issues.add ("Looks limited or heavily compressed (peaks flat at the top)");
            if (isVocal (f.role) && x.quiet20 > 0.2f && x.quiet45 < 0.03f)
                f.issues.add ("May already have reverb or delay on it (the pauses never get quiet)");
        }
        f.issues.addArray (pairIssues);
    }

    void analyse (FileInfo& f, std::function<bool()> shouldStop)
    {
        AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> r (fm.createReaderFor (f.file));
        f.analysed = true;
        if (r == nullptr) { f.readable = false; updateIssues (f, {}); return; }

        f.sampleRate = r->sampleRate;
        f.bits = (int) r->bitsPerSample;
        f.channels = (int) r->numChannels;
        f.seconds = (double) r->lengthInSamples / r->sampleRate;

        const int chans = jmin (2, f.channels), block = 1 << 16;
        AudioBuffer<float> buf (chans, block);
        auto decim = jmax (1, roundToInt (f.sampleRate / 4000.0));
        auto frameLen = jmax (1, (int) (0.05 * f.sampleRate));
        double sumSq = 0, sLL = 0, sRR = 0, sLR = 0, sD = 0, frameAcc = 0, decAcc = 0;
        int frameN = 0, decN = 0, clipRun = 0;
        int64 total = 0, near = 0;
        float peak = 0;
        double first = -1;
        std::vector<float> frames;
        f.lowRate.clear();
        f.clipSpots = 0;

        for (int64 pos = 0; pos < r->lengthInSamples; pos += block)
        {
            if (shouldStop && shouldStop()) return;
            auto n = (int) jmin ((int64) block, r->lengthInSamples - pos);
            r->read (&buf, 0, n, pos, true, chans > 1);
            for (int i = 0; i < n; ++i)
            {
                auto L = buf.getSample (0, i), R = chans > 1 ? buf.getSample (1, i) : L;
                auto m = 0.5f * (L + R);
                auto a = jmax (std::abs (L), std::abs (R));
                peak = jmax (peak, a);
                if (a >= 0.95f) ++near;
                if (a >= 0.999f) { if (++clipRun == 3) ++f.clipSpots; } else clipRun = 0;
                if (first < 0 && a > 0.00316f) first = (double) (pos + i) / f.sampleRate;
                sumSq += m * m;
                sLL += L * L; sRR += R * R; sLR += L * R; sD += (L - R) * (L - R);
                frameAcc += m * m;
                if (++frameN == frameLen) { frames.push_back ((float) std::sqrt (frameAcc / frameLen)); frameAcc = 0; frameN = 0; }
                decAcc += m;
                if (++decN == decim) { f.lowRate.push_back ((float) (decAcc / decim)); decAcc = 0; decN = 0; }
            }
            total += n;
        }

        f.peakDb = Decibels::gainToDecibels (peak, -100.0f);
        f.rmsDb = Decibels::gainToDecibels ((float) std::sqrt (sumSq / (double) jmax ((int64) 1, total)), -100.0f);
        f.silent = f.peakDb < -60.0f;
        f.firstSound = first < 0 ? 0.0 : first;
        f.fakeStereo = f.channels == 2 && ! f.silent && sD < 1.0e-7 * (sLL + sRR);
        f.lrCorrelation = (float) (sLR / std::sqrt (sLL * sRR + 1.0e-12));

        // How quiet the pauses get, crest factor, peaks at the top
        Extra x;
        if (! frames.empty())
        {
            auto sorted = frames;
            std::sort (sorted.begin(), sorted.end());
            auto loud = sorted[(size_t) (0.95 * (double) (sorted.size() - 1))];
            int q45 = 0, q20 = 0, active = 0;
            double activeSq = 0;
            for (auto v : frames)
            {
                if (v < loud * 0.0056f) ++q45;
                if (v < loud * 0.1f) ++q20;
                if (v > loud * 0.03f) { ++active; activeSq += v * v; }
            }
            x.quiet45 = (float) q45 / (float) frames.size();
            x.quiet20 = (float) q20 / (float) frames.size();
            auto activeDb = Decibels::gainToDecibels ((float) std::sqrt (activeSq / jmax (1, active)), -100.0f);
            x.crestDb = f.peakDb - activeDb;
            x.nearPeak = (float) near / (float) jmax ((int64) 1, total);
        }
        { const ScopedLock sl (extrasLock); extras[f.file.getFullPathName()] = x; }

        // Band energy every 0.25 s (a 2048-point window at each step)
        dsp::FFT fft (11);
        std::vector<float> win (4096, 0.0f), hann (2048);
        for (int i = 0; i < 2048; ++i) hann[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * MathConstants<float>::pi * (float) i / 2047.0f);
        AudioBuffer<float> w (chans, 2048);
        f.bands.clear();
        for (double t = 0; t + 2048.0 / f.sampleRate < f.seconds; t += bandHop)
        {
            if (shouldStop && shouldStop()) return;
            r->read (&w, 0, 2048, (int64) (t * f.sampleRate), true, chans > 1);
            std::fill (win.begin(), win.end(), 0.0f);
            for (int i = 0; i < 2048; ++i)
                win[(size_t) i] = hann[(size_t) i] * 0.5f * (w.getSample (0, i) + w.getSample (chans - 1, i));
            fft.performFrequencyOnlyForwardTransform (win.data());
            std::array<float, 6> e {};
            for (int bin = 1; bin < 1024; ++bin)
            {
                auto hz = (float) bin * (float) f.sampleRate / 2048.0f;
                for (int b = 0; b < 6; ++b)
                    if (hz >= bandEdges[b] && hz < bandEdges[b + 1]) { e[(size_t) b] += win[(size_t) bin] * win[(size_t) bin]; break; }
            }
            f.bands.push_back (e);
        }
        updateIssues (f, {});
    }

    void checkTogether (std::vector<FileInfo>& files)
    {
        std::map<String, StringArray> pair;
        std::vector<FileInfo*> stems;
        for (auto& f : files)
            if (f.analysed && f.readable && f.import && f.role != Role::ignore)
                stems.push_back (&f);

        // Sample rate and bit depth: the most common one is "right"
        std::map<double, int> rates;
        std::map<int, int> bits;
        std::map<int, int> lengths;   // in 0.5 s steps, stems only (a rough mix may be longer or shorter)
        for (auto* f : stems)
        {
            ++rates[f->sampleRate];
            ++bits[f->bits];
            if (f->role != Role::roughMix && ! f->silent) ++lengths[roundToInt (f->seconds * 2.0)];
        }
        auto mode = [] (auto& m) { auto best = m.begin(); for (auto it = m.begin(); it != m.end(); ++it) if (it->second > best->second) best = it; return best->first; };
        if (! rates.empty())
        {
            auto rate = mode (rates);
            auto bit = mode (bits);
            for (auto* f : stems)
            {
                if (rates.size() > 1 && f->sampleRate != rate)
                    pair[f->file.getFullPathName()].add ("Sample rate " + String (f->sampleRate / 1000.0, 1) + " kHz; the others are " + String (rate / 1000.0, 1) + " kHz");
                if (bits.size() > 1 && f->bits != bit)
                    pair[f->file.getFullPathName()].add (String (f->bits) + "-bit; the others are " + String (bit) + "-bit");
            }
        }
        if (! lengths.empty())
        {
            auto len = mode (lengths) / 2.0;
            for (auto* f : stems)
                if (f->role != Role::roughMix && ! f->silent && std::abs (f->seconds - len) > 0.25)
                    pair[f->file.getFullPathName()].add ("A different length (" + String (f->seconds, 1) + " s; most are " + String (len, 1)
                                                         + " s): it may not start at the same point");
        }

        // Phase between stems: strongly opposite = probably flipped polarity
        for (size_t i = 0; i < stems.size(); ++i)
            for (size_t j = i + 1; j < stems.size(); ++j)
            {
                auto* a = stems[i]; auto* b = stems[j];
                if (a->silent || b->silent || a->role == Role::roughMix || b->role == Role::roughMix) continue;
                auto n = jmin (a->lowRate.size(), b->lowRate.size());
                if (n < 4000) continue;
                double ab = 0, aa = 0, bb = 0;
                for (size_t k = 0; k < n; ++k) { ab += a->lowRate[k] * b->lowRate[k]; aa += a->lowRate[k] * a->lowRate[k]; bb += b->lowRate[k] * b->lowRate[k]; }
                auto c = ab / std::sqrt (aa * bb + 1.0e-12);
                if (c < -0.4)
                {
                    pair[a->file.getFullPathName()].add ("Opposite polarity to " + b->file.getFileNameWithoutExtension() + "? (they cancel each other)");
                    pair[b->file.getFullPathName()].add ("Opposite polarity to " + a->file.getFileNameWithoutExtension() + "? (they cancel each other)");
                }
            }

        for (auto& f : files)
            if (f.analysed)
                updateIssues (f, pair[f.file.getFullPathName()]);
    }

    //==============================================================================
    // Least-squares fit (non-negative, multiplicative updates) of the stems' band energies to the
    // rough mix's, after lining the two up in time.
    std::map<String, float> matchRough (const std::vector<FileInfo>& files, StringArray& notFound)
    {
        std::map<String, float> out;
        const FileInfo* rough = nullptr;
        std::vector<const FileInfo*> stems;
        for (auto& f : files)
        {
            if (! f.analysed || ! f.readable || ! f.import || f.role == Role::ignore) continue;
            if (f.role == Role::roughMix) { if (rough == nullptr) rough = &f; }
            else if (! f.silent && ! f.bands.empty()) stems.push_back (&f);
        }
        if (rough == nullptr || stems.empty() || rough->bands.empty()) return out;

        size_t T = 0;
        for (auto* s : stems) T = jmax (T, s->bands.size());
        auto bandsOf = [] (const FileInfo* f, size_t t) -> std::array<float, 6> { return t < f->bands.size() ? f->bands[t] : std::array<float, 6> {}; };

        // Line up: envelope of the sum of stems against the rough, +-10 s
        std::vector<double> sumEnv (T, 0.0), roughEnv (rough->bands.size(), 0.0);
        for (size_t t = 0; t < T; ++t) for (auto* s : stems) for (auto v : bandsOf (s, t)) sumEnv[t] += v;
        for (size_t t = 0; t < roughEnv.size(); ++t) for (auto v : rough->bands[t]) roughEnv[t] += v;
        int bestLag = 0;
        double bestC = -1;
        for (int lag = -40; lag <= 40; ++lag)
        {
            double ab = 0, aa = 0, bb = 0;
            for (size_t t = 0; t < T; ++t)
            {
                auto rt = (int) t + lag;
                if (rt < 0 || rt >= (int) roughEnv.size()) continue;
                auto a = std::sqrt (sumEnv[t]), b = std::sqrt (roughEnv[(size_t) rt]);
                ab += a * b; aa += a * a; bb += b * b;
            }
            auto c = ab / std::sqrt (aa * bb + 1.0e-12);
            if (c > bestC) { bestC = c; bestLag = lag; }
        }

        // Band weights: every band counts, not just the loud low end
        std::array<double, 6> bandMean {};
        for (auto& b : rough->bands) for (int k = 0; k < 6; ++k) bandMean[(size_t) k] += b[(size_t) k];
        std::array<double, 6> wb {};
        for (int k = 0; k < 6; ++k) wb[(size_t) k] = 1.0 / (bandMean[(size_t) k] / (double) rough->bands.size() + 1.0e-9);

        std::vector<size_t> times;
        for (size_t t = 0; t < T; ++t)
            if (auto rt = (int) t + bestLag; rt >= 0 && rt < (int) rough->bands.size()) times.push_back (t);
        if (times.size() < 20) return out;

        auto n = stems.size();
        std::vector<double> w (n, 1.0);
        std::vector<std::array<double, 6>> model (times.size());
        for (int iter = 0; iter < 400; ++iter)
        {
            for (size_t k = 0; k < times.size(); ++k)
            {
                model[k] = {};
                for (size_t i = 0; i < n; ++i)
                {
                    auto e = bandsOf (stems[i], times[k]);
                    for (int b = 0; b < 6; ++b) model[k][(size_t) b] += w[i] * e[(size_t) b];
                }
            }
            for (size_t i = 0; i < n; ++i)
            {
                double num = 0, den = 0;
                for (size_t k = 0; k < times.size(); ++k)
                {
                    auto e = bandsOf (stems[i], times[k]);
                    auto rb = rough->bands[(size_t) ((int) times[k] + bestLag)];
                    for (int b = 0; b < 6; ++b)
                    {
                        num += wb[(size_t) b] * e[(size_t) b] * rb[(size_t) b];
                        den += wb[(size_t) b] * e[(size_t) b] * model[k][(size_t) b];
                    }
                }
                if (den > 0) w[i] *= num / den;
            }
        }

        float top = -1000;
        std::vector<float> db (n);
        for (size_t i = 0; i < n; ++i) { db[i] = (float) (10.0 * std::log10 (w[i] + 1.0e-12)); top = jmax (top, db[i]); }
        for (size_t i = 0; i < n; ++i)
        {
            auto rel = db[i] - top;
            if (rel < -45.0f) notFound.add (stems[i]->file.getFileNameWithoutExtension());
            else out[stems[i]->file.getFullPathName()] = jmax (-30.0f, rel);
        }
        return out;
    }

    const std::vector<std::pair<const char*, const char*>>& vocalChain()
    {
        static const std::vector<std::pair<const char*, const char*>> chain {
            { "Waves", "NS1" }, { "FabFilter", "Pro-Q" }, { "Antares", "Auto-Tune Pro" }, { "Waves", "CLA-2A" },
            { "FabFilter", "Pro-Q" }, { "Waves", "R-Vox" }, { "Waves", "Sibilance" } };
        return chain;
    }

    //==============================================================================
    namespace
    {
        String cleanName (const File& f)
        {
            auto info = beat::parseName (f.getFileNameWithoutExtension());
            auto s = info.title.replaceCharacters ("_.", "  ").trim();
            while (s.isNotEmpty() && (CharacterFunctions::isDigit (s[0]) || s[0] == ' ' || s[0] == '-')) s = s.substring (1);
            s = s.trim();
            if (s.isEmpty()) s = f.getFileNameWithoutExtension();
            return s.substring (0, 28).trim();
        }

        const char* busFor (Role r)
        {
            switch (r)
            {
                case Role::leadVocal:   return "LEAD VOCALS";
                case Role::doubleVocal: case Role::harmony: return "DOUBLES";
                case Role::adlib:       return "ADLIBS";
                case Role::fxVocal:     return "FX VOCALS";
                case Role::roughMix:    return nullptr;
                default:                return "INSTRUMENTAL";
            }
        }

        int colourFor (Role r)
        {
            switch (r)
            {
                case Role::leadVocal:   return theme::colours::orange;
                case Role::doubleVocal: return theme::colours::amber;
                case Role::harmony:     return theme::colours::teal;
                case Role::adlib:       return theme::colours::purple;
                case Role::fxVocal:     return theme::colours::pink;
                case Role::roughMix:    return theme::colours::slate;
                default:                return theme::colours::green;   // beat and instruments
            }
        }

        // Template track names a role fills first (when they're empty)
        std::vector<String> templateNames (Role r)
        {
            switch (r)
            {
                case Role::leadVocal:   return { "Main Vocal 1", "Main Vocal 2" };
                case Role::doubleVocal: return { "Double 1", "Double 2" };
                case Role::adlib:       return { "Adlib 1", "Adlib 2" };
                case Role::beat:        return { "Instrumental" };
                default:                return {};
            }
        }

        String numberedName (Role r)
        {
            switch (r)
            {
                case Role::leadVocal:   return "Main Vocal";
                case Role::doubleVocal: return "Double";
                case Role::adlib:       return "Adlib";
                case Role::harmony:     return "Harmony";
                case Role::fxVocal:     return "FX Vocal";
                case Role::beat:        return "Instrumental";
                default:                return {};
            }
        }

        struct ImportJob : public Timer
        {
            SessionController& s;
            PluginCatalog& catalog;
            std::vector<FileInfo> files;
            Options o;
            std::function<void (const String&)> progress, done;
            std::deque<std::function<void()>> steps;
            std::map<String, te::AudioTrack::Ptr> trackOf;   // file path -> its track
            StringArray report, missing;
            int pluginsAdded = 0;

            ImportJob (SessionController& sc, PluginCatalog& c, std::vector<FileInfo> f, Options op,
                       std::function<void (const String&)> p, std::function<void (const String&)> d)
                : s (sc), catalog (c), files (std::move (f)), o (op), progress (std::move (p)), done (std::move (d)) {}

            te::FolderTrack* bus (const String& name, Role role)
            {
                for (auto* b : s.getBuses())
                    if (b->getName().equalsIgnoreCase (name)) return b;
                return s.addBus (name, theme::trackPalette()[colourFor (role)]);
            }

            te::AudioTrack* trackFor (Role role, const File& file)
            {
                for (auto& n : templateNames (role))
                    for (auto* t : s.getTracks())
                        if (t->getName() == n && t->getClips().isEmpty() && ! s.isRecTrack (*t))
                        {
                            bool taken = false;
                            for (auto& [path, tr] : trackOf) taken |= tr.get() == t;
                            if (! taken) return t;
                        }

                StringArray existing;
                for (auto* t : s.getTracks()) existing.add (t->getName());
                String name;
                if (role == Role::roughMix) name = "Rough mix (reference)";
                else if (auto base = numberedName (role); base.isNotEmpty())
                {
                    int k = 1;
                    while (existing.contains (base + " " + String (k))) ++k;
                    name = base + " " + String (k);
                }
                else
                {
                    name = cleanName (file);
                    for (int k = 2; existing.contains (name); ++k) name = cleanName (file) + " " + String (k);
                }
                auto* b = busFor (role) != nullptr ? bus (busFor (role), role) : nullptr;
                auto* t = s.addTrack (name, b);
                if (t != nullptr) t->setColour (theme::trackPalette()[colourFor (role)]);
                return t;
            }

            void build()
            {
                std::vector<FileInfo*> toImport;
                for (auto& f : files)
                    if (f.import && f.readable && f.role != Role::ignore && (f.role != Role::roughMix || o.roughAsReference))
                        toImport.push_back (&f);

                steps.push_back ([this]
                {
                    if (o.newSession)
                    {
                        String err;
                        if (! s.isUntitled() && s.hasUnsavedChanges()) s.save (err);
                        s.newSession (std::nullopt);
                        report.add ("New session from the vocal template");
                    }
                    if (o.recTrack) s.addRecTrack();
                    else if (auto* rec = s.getRecTrack())
                    {
                        bool empty = true;   // nothing in the session yet
                        for (auto* t : s.getTracks()) empty &= t->getClips().isEmpty();
                        if (empty) s.deleteTrack (rec);
                    }
                    s.beginAction ("Import stems");
                });

                // Tempo and key: the beat's name, any stem's name, the folder's name; else listen to the beat
                steps.push_back ([this]
                {
                    if (! o.tempoAndKey) return;
                    std::vector<String> names;
                    for (auto& f : files) if (f.role == Role::beat) names.push_back (f.file.getFileNameWithoutExtension());
                    for (auto& f : files) names.push_back (f.file.getFileNameWithoutExtension());
                    if (! files.empty()) names.push_back (files.front().file.getParentDirectory().getFileName());
                    double bpm = 0; int root = -1; bool minor = false;
                    for (auto& n : names)
                    {
                        auto info = beat::parseName (n);
                        if (bpm <= 0 && info.bpm > 0) bpm = info.bpm;
                        if (root < 0 && info.keyRoot >= 0) { root = info.keyRoot; minor = info.minor; }
                    }
                    if (bpm > 0) { s.setBpm (bpm); report.add (String (bpm, bpm == std::round (bpm) ? 0 : 1) + " BPM (from the file names)"); }
                    if (root >= 0) { s.setKey (root, minor); report.add (s.getKeyName() + " (from the file names)"); }
                    if (bpm <= 0 || root < 0)
                    {
                        File listen;
                        for (auto& f : files) if (f.role == Role::beat && f.readable) { listen = f.file; break; }
                        if (listen == File()) for (auto& f : files) if (f.role == Role::roughMix && f.readable) { listen = f.file; break; }
                        if (listen == File()) for (auto& f : files) if (isInstrument (f.role) && f.readable && ! f.silent) { listen = f.file; break; }
                        if (listen != File())
                        {
                            s.detectTempoAsync (listen, bpm <= 0, root < 0);
                            report.add ("Listening to " + listen.getFileNameWithoutExtension() + " for the " + (bpm <= 0 && root < 0 ? "tempo and key" : bpm <= 0 ? "tempo" : "key"));
                        }
                    }
                });

                for (auto* f : toImport)
                    steps.push_back ([this, f]
                    {
                        progress ("Adding " + f->file.getFileName() + "...");
                        auto* t = trackFor (f->role, f->file);
                        if (t == nullptr) { report.add ("Couldn't make a track for " + f->file.getFileName()); return; }
                        String err;
                        if (! s.addAudioFile (f->file, t, 0.0, err)) { report.add (f->file.getFileName() + ": " + err); return; }
                        trackOf[f->file.getFullPathName()] = t;
                        if (auto* c = t->getClips().getLast()) c->setName (cleanName (f->file));
                        if (f->role == Role::roughMix) t->setMute (true);
                    });

                // Line up: the same shift for every stem, so they stay in sync; the beat's first hit on bar 1
                steps.push_back ([this]
                {
                    if (! o.lineUp) return;
                    double songStart = -1, earliest = 1.0e9;
                    for (auto& f : files)
                        if (trackOf.count (f.file.getFullPathName()) > 0 && f.role != Role::roughMix && ! f.silent)
                        {
                            earliest = jmin (earliest, f.firstSound);
                            if (f.role == Role::beat && (songStart < 0 || f.firstSound < songStart)) songStart = f.firstSound;
                        }
                    if (earliest > 1.0e8) return;
                    if (songStart < 0) songStart = earliest;
                    if (songStart < 0.01) { report.add ("Stems already start on bar 1"); return; }
                    auto bar = 240.0 / jmax (1.0, s.getBpm());
                    auto pickup = songStart - earliest;
                    auto P = pickup > 0.001 ? std::ceil (pickup / bar) * bar : 0.0;
                    auto shift = P - songStart;   // where file time 0 goes
                    for (auto& f : files)
                    {
                        auto it = trackOf.find (f.file.getFullPathName());
                        if (it == trackOf.end() || f.role == Role::roughMix) continue;
                        if (auto* c = it->second->getClips().getLast())
                        {
                            auto len = c->getPosition().getLength().inSeconds() + c->getPosition().getOffset().inSeconds();
                            auto start = jmax (0.0, shift), offset = jmax (0.0, -shift);
                            c->setPosition ({ { te::TimePosition::fromSeconds (start), te::TimePosition::fromSeconds (start + len - offset) },
                                              te::TimeDuration::fromSeconds (offset) });
                        }
                    }
                    report.add ("Lined up: " + String (songStart, 2) + " s of lead-in trimmed from every stem"
                                + (P > 0 ? " (the song starts on bar " + String (roundToInt (P / bar) + 1) + ", the pickup before it)" : String (" (the beat starts on bar 1)")));
                });

                // Faders from the rough mix
                steps.push_back ([this]
                {
                    if (! o.matchRoughMix) return;
                    bool hasRough = false;
                    for (auto& f : files) hasRough |= f.role == Role::roughMix && f.import;
                    if (! hasRough) return;
                    progress ("Matching the rough mix...");
                    StringArray notFound;
                    auto gains = matchRough (files, notFound);
                    StringArray set;
                    for (auto& [path, db] : gains)
                        if (auto it = trackOf.find (path); it != trackOf.end())
                            if (auto* v = s.volumeFor (it->second.get()))
                            {
                                v->setVolumeDb (db);
                                set.add (it->second->getName() + " " + String (db, 1));
                            }
                    if (! set.isEmpty()) report.add ("Faders matched to the rough mix: " + set.joinIntoString (", ") + " dB");
                    if (! notFound.isEmpty()) report.add ("Not heard in the rough mix (left at 0 dB): " + notFound.joinIntoString (", "));
                });

                // The vocal chain, one plugin per step
                for (auto& f : files)
                    if (o.vocalChain && f.chain && f.role != Role::roughMix)
                        for (auto& [vendor, name] : vocalChain())
                            steps.push_back ([this, path = f.file.getFullPathName(), vendor = String (vendor), name = String (name)]
                            {
                                auto it = trackOf.find (path);
                                if (it == trackOf.end()) return;
                                auto desc = catalog.findPreferred (vendor, name);
                                if (! desc) desc = catalog.findPreferred ({}, name);
                                if (! desc) { missing.addIfNotAlreadyThere (name); return; }
                                progress ("Loading " + desc->name + " on " + it->second->getName() + "...");
                                String err;
                                if (s.addPluginTo (*desc, it->second.get(), -1, err) != nullptr) ++pluginsAdded;
                                else missing.addIfNotAlreadyThere (name + " (" + err + ")");
                            });

                // Reverb and delay sends, ready on the vocals
                steps.push_back ([this]
                {
                    if (! o.sends) return;
                    auto findReturn = [this] (std::initializer_list<const char*> words) -> te::AudioTrack*
                    {
                        for (auto* r : s.getReturns())
                            for (auto* w : words) if (r->getName().containsIgnoreCase (w)) return r;
                        return nullptr;
                    };
                    auto* verb = findReturn ({ "VINTAGE" });
                    if (verb == nullptr) { auto d = catalog.findPreferred ("Valhalla", "ValhallaVintageVerb"); verb = s.addReturn ("VINTAGEVERB", d ? &*d : nullptr); }
                    auto* delay = findReturn ({ "DELAY" });
                    if (delay == nullptr) { auto d = catalog.findPreferred ("Waves", "H-Delay"); delay = s.addReturn ("DELAY", d ? &*d : nullptr); }
                    int added = 0;
                    for (auto& f : files)
                    {
                        auto it = trackOf.find (f.file.getFullPathName());
                        if (it == trackOf.end() || ! isVocal (f.role)) continue;
                        for (auto* r : { verb, delay })
                        {
                            if (r == nullptr) continue;
                            auto bus = s.returnBusFor (*r);
                            bool has = false;
                            for (auto* send : s.getSends (it->second.get())) has |= send->busNumber == bus;
                            if (! has && s.addSend (it->second.get(), bus, -60.0f) != nullptr) ++added;
                        }
                    }
                    if (added > 0) report.add (String (added) + " sends to VintageVerb and H-Delay on the vocals, at -60 dB (ready: turn them up to taste)");
                });

                steps.push_back ([this]
                {
                    s.notifyChanged();
                    if (pluginsAdded > 0) report.add (String (pluginsAdded) + " plugins loaded in the vocal chains");
                    if (! missing.isEmpty()) report.add ("Not installed / couldn't load: " + missing.joinIntoString (", "));
                    int n = 0;
                    for (auto& f : files) if (trackOf.count (f.file.getFullPathName()) > 0) ++n;
                    report.insert (0, String (n) + " file" + (n == 1 ? "" : "s") + " imported");
                });
            }

            void timerCallback() override
            {
                if (steps.empty())
                {
                    stopTimer();
                    auto d = done;
                    auto summary = report.joinIntoString ("\n");
                    delete this;
                    if (d) d (summary);
                    return;
                }
                auto step = std::move (steps.front());
                steps.pop_front();
                step();
            }
        };
    }

    void runImport (SessionController& s, PluginCatalog& c, std::vector<FileInfo> files, Options o,
                    std::function<void (const String&)> progress, std::function<void (const String&)> done)
    {
        auto* job = new ImportJob (s, c, std::move (files), o, std::move (progress), std::move (done));
        job->build();
        job->startTimer (15);
    }
}
