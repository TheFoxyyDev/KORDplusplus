#include "PitchEngine.h"
#include <algorithm>
#include <cmath>

namespace mixchive::pitch
{
    using namespace juce;

    static constexpr double analysisRate = 16000.0;
    static constexpr int window = 384;                 // 24 ms at 16 kHz
    static constexpr double minF0 = 70.0, maxF0 = 1000.0;

    String noteName (int m)
    {
        static const char* names[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
        return String (names[((m % 12) + 12) % 12]) + String (m / 12 - 1);
    }

    static float hzToMidi (float hz)   { return 69.0f + 12.0f * std::log2 (hz / 440.0f); }

    //==========================================================================
    Analysis analyse (const AudioBuffer<float>& audio, double sampleRate)
    {
        Analysis a;
        a.sampleRate = sampleRate;

        // Mono, low-passed and resampled to 16 kHz (linear interpolation after a simple low-pass).
        const int n = audio.getNumSamples();
        std::vector<float> mono ((size_t) n);
        for (int i = 0; i < n; ++i)
        {
            float v = 0;
            for (int ch = 0; ch < audio.getNumChannels(); ++ch)
                v += audio.getSample (ch, i);
            mono[(size_t) i] = v / (float) jmax (1, audio.getNumChannels());
        }

        IIRFilter lp;
        lp.setCoefficients (IIRCoefficients::makeLowPass (sampleRate, 3500.0));
        lp.processSamples (mono.data(), n);

        const double step = sampleRate / analysisRate;
        const int m = (int) (n / step);
        std::vector<float> x ((size_t) m);
        for (int i = 0; i < m; ++i)
        {
            auto pos = i * step;
            auto i0 = (int) pos;
            auto frac = (float) (pos - i0);
            auto s0 = mono[(size_t) jmin (i0, n - 1)], s1 = mono[(size_t) jmin (i0 + 1, n - 1)];
            x[(size_t) i] = s0 + frac * (s1 - s0);
        }

        const int hop = (int) (a.frameSeconds * analysisRate);
        const int tauMin = (int) (analysisRate / maxF0), tauMax = (int) (analysisRate / minF0);
        const int frames = jmax (0, (m - window - tauMax) / hop);
        a.f0.assign ((size_t) frames, 0.0f);
        a.midi.assign ((size_t) frames, 0.0f);

        std::vector<float> d ((size_t) tauMax + 2);

        for (int f = 0; f < frames; ++f)
        {
            const float* s = x.data() + (size_t) f * (size_t) hop;

            // Energy gate: skip silence and breaths
            float energy = 0;
            for (int i = 0; i < window; ++i) energy += s[i] * s[i];
            if (energy / window < 1.0e-6f)   // about -60 dBFS RMS
                continue;

            // YIN difference function + cumulative mean normalisation
            d[0] = 1.0f;
            float running = 0;
            for (int tau = 1; tau <= tauMax; ++tau)
            {
                float sum = 0;
                for (int i = 0; i < window; ++i)
                {
                    auto diff = s[i] - s[i + tau];
                    sum += diff * diff;
                }
                running += sum;
                d[(size_t) tau] = running > 0 ? sum * (float) tau / running : 1.0f;
            }

            int best = -1;
            for (int tau = tauMin; tau < tauMax; ++tau)
                if (d[(size_t) tau] < 0.15f)
                {
                    while (tau + 1 < tauMax && d[(size_t) tau + 1] < d[(size_t) tau]) ++tau;
                    best = tau;
                    break;
                }
            if (best < 0)
                continue;

            // Parabolic interpolation for sub-sample accuracy
            auto y0 = d[(size_t) best - 1], y1 = d[(size_t) best], y2 = d[(size_t) best + 1];
            auto denom = y0 - 2 * y1 + y2;
            auto refined = (float) best + (std::abs (denom) > 1.0e-9f ? 0.5f * (y0 - y2) / denom : 0.0f);

            auto hz = (float) (analysisRate / refined);
            a.f0[(size_t) f] = hz;
            a.midi[(size_t) f] = hzToMidi (hz);
        }

        // Remove single-frame octave glitches with a 3-frame median on voiced runs
        auto copy = a.midi;
        for (int f = 1; f + 1 < frames; ++f)
            if (copy[(size_t) f] > 0 && copy[(size_t) f - 1] > 0 && copy[(size_t) f + 1] > 0)
            {
                float v[] = { copy[(size_t) f - 1], copy[(size_t) f], copy[(size_t) f + 1] };
                std::sort (v, v + 3);
                if (std::abs (copy[(size_t) f] - v[1]) > 5.0f)
                {
                    a.midi[(size_t) f] = v[1];
                    a.f0[(size_t) f] = 440.0f * std::pow (2.0f, (v[1] - 69.0f) / 12.0f);
                }
            }

        return a;
    }

    //==========================================================================
    std::vector<Note> segment (const Analysis& a)
    {
        std::vector<Note> notes;
        const int frames = a.numFrames();
        const int minFrames = 6;   // ~50 ms

        auto median = [] (std::vector<float> v)
        {
            if (v.empty()) return 0.0f;
            std::nth_element (v.begin(), v.begin() + (long) v.size() / 2, v.end());
            return v[v.size() / 2];
        };

        int f = 0;
        while (f < frames)
        {
            if (a.midi[(size_t) f] <= 0) { ++f; continue; }

            int start = f;
            std::vector<float> run;
            // A note continues until silence, or until the pitch has moved > 0.75 st from the
            // running median for 4+ frames (a new note, not vibrato).
            int away = 0;
            while (f < frames && a.midi[(size_t) f] > 0)
            {
                auto centre = run.empty() ? a.midi[(size_t) f] : median (run);
                if (std::abs (a.midi[(size_t) f] - centre) > 0.75f) ++away; else away = 0;
                if (away >= 4 && (int) run.size() >= minFrames) { f -= 3; break; }
                run.push_back (a.midi[(size_t) f]);
                ++f;
            }

            if ((int) run.size() >= minFrames)
            {
                Note n;
                n.startFrame = start;
                n.endFrame = start + (int) run.size();
                n.pitch = median (run);
                notes.push_back (n);
            }
            f = jmax (f, start + 1);
        }

        return notes;
    }

    void applyNoteGains (AudioBuffer<float>& buffer, const Analysis& a, const std::vector<Note>& notes)
    {
        const int n = buffer.getNumSamples();
        const auto sr = a.sampleRate;
        const auto ramp = jmax (1, (int) (0.01 * sr));

        for (auto& note : notes)
        {
            if (std::abs (note.gainDb) < 0.01f) continue;
            auto gain = Decibels::decibelsToGain (note.gainDb);
            auto s0 = jlimit (0, n, (int) (a.frameTime (note.startFrame) * sr));
            auto s1 = jlimit (0, n, (int) (a.frameTime (note.endFrame) * sr));

            for (int i = jmax (0, s0 - ramp); i < jmin (n, s1 + ramp); ++i)
            {
                // fade the gain in before the note and out after it
                float amount = 1.0f;
                if (i < s0)       amount = 1.0f - (float) (s0 - i) / (float) ramp;
                else if (i >= s1) amount = 1.0f - (float) (i - s1 + 1) / (float) ramp;
                auto g = 1.0f + (gain - 1.0f) * jlimit (0.0f, 1.0f, amount);
                for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                    buffer.setSample (ch, i, buffer.getSample (ch, i) * g);
            }
        }
    }

    std::vector<float> targetCurve (const Analysis& a, const std::vector<Note>& notes)
    {
        std::vector<float> target ((size_t) a.numFrames(), 0.0f);

        for (size_t k = 0; k < notes.size(); ++k)
        {
            auto& n = notes[k];
            if (! n.pitchEdited())
                continue;   // untouched

            auto centre = n.targetCentre();
            for (int f = n.startFrame; f < jmin (n.endFrame, a.numFrames()); ++f)
                if (a.midi[(size_t) f] > 0)
                    target[(size_t) f] = centre + (a.midi[(size_t) f] - n.pitch) * (1.0f - jlimit (-1.0f, 1.0f, n.variation));

            // Glide: ease in from where the previous (touching) note ends.
            if (n.glide > 1.0e-4f && k > 0)
            {
                auto& prev = notes[k - 1];
                if (n.startFrame - prev.endFrame <= 4 && prev.endFrame > prev.startFrame)
                {
                    auto lastPrev = jlimit (0, a.numFrames() - 1, prev.endFrame - 1);
                    auto from = target[(size_t) lastPrev] > 0 ? target[(size_t) lastPrev] : a.midi[(size_t) lastPrev];
                    auto frames = jmin (n.endFrame - n.startFrame, (int) (n.glide * 0.150 / a.frameSeconds));
                    for (int j = 0; j < frames; ++j)
                    {
                        auto f = n.startFrame + j;
                        if (f >= a.numFrames() || a.midi[(size_t) f] <= 0 || from <= 0) continue;
                        auto t = (float) (j + 1) / (float) (frames + 1);
                        auto ease = t * t * (3.0f - 2.0f * t);
                        target[(size_t) f] = from + (target[(size_t) f] - from) * ease;
                    }
                }
            }
        }

        return target;
    }

    //==========================================================================
    AudioBuffer<float> render (const AudioBuffer<float>& audio, const Analysis& a, const std::vector<float>& target)
    {
        const int n = audio.getNumSamples();
        const double sr = a.sampleRate;
        AudioBuffer<float> out (audio.getNumChannels(), n);
        out.makeCopyOf (audio);

        if (a.numFrames() == 0)
            return out;

        // Per-sample period (in samples) and pitch ratio, from the frame data
        auto frameOf = [&] (double sample) { return jlimit (0, a.numFrames() - 1, (int) (sample / sr / a.frameSeconds)); };
        auto periodAt = [&] (double sample) -> double
        {
            auto hz = a.f0[(size_t) frameOf (sample)];
            return hz > 0 ? sr / hz : sr * 0.005;   // unvoiced: 5 ms grains
        };
        auto ratioAt = [&] (double sample) -> double
        {
            auto f = frameOf (sample);
            if (target[(size_t) f] <= 0 || a.midi[(size_t) f] <= 0) return 1.0;
            return std::pow (2.0, (target[(size_t) f] - a.midi[(size_t) f]) / 12.0);
        };

        // Which samples are edited (with a 20 ms margin); everything else stays bit-identical.
        std::vector<float> mask ((size_t) n, 0.0f);
        {
            auto margin = (int) (0.02 * sr);
            for (int f = 0; f < a.numFrames(); ++f)
                if (target[(size_t) f] > 0)
                {
                    auto s0 = jmax (0, (int) (a.frameTime (f) * sr) - margin);
                    auto s1 = jmin (n, (int) (a.frameTime (f + 1) * sr) + margin);
                    std::fill (mask.begin() + s0, mask.begin() + s1, 1.0f);
                }

            // 10 ms ramps at the edges of edited regions
            auto ramp = (int) (0.01 * sr);
            std::vector<float> smooth ((size_t) n, 0.0f);
            float level = 0;
            for (int i = 0; i < n; ++i)
            {
                level = mask[(size_t) i] > 0 ? jmin (1.0f, level + 1.0f / (float) ramp)
                                             : jmax (0.0f, level - 1.0f / (float) ramp);
                smooth[(size_t) i] = level;
            }
            mask.swap (smooth);
        }

        bool anyEdit = false;
        for (auto v : mask) if (v > 0) { anyEdit = true; break; }
        if (! anyEdit)
            return out;

        // Analysis pitch marks: one per period in voiced parts (snapped to the waveform peak), 5 ms elsewhere.
        std::vector<double> marks;
        {
            std::vector<float> mono ((size_t) n);
            for (int i = 0; i < n; ++i)
            {
                float v = 0;
                for (int ch = 0; ch < audio.getNumChannels(); ++ch) v += audio.getSample (ch, i);
                mono[(size_t) i] = v;
            }

            double p = 0;
            while (p < n)
            {
                auto period = periodAt (p);
                auto voiced = a.f0[(size_t) frameOf (p)] > 0;
                auto pos = p;
                if (voiced)
                {
                    auto lo = (int) jmax (0.0, p - period * 0.25), hi = (int) jmin ((double) n - 1, p + period * 0.25);
                    float best = -1;
                    for (int i = lo; i <= hi; ++i)
                        if (std::abs (mono[(size_t) i]) > best) { best = std::abs (mono[(size_t) i]); pos = i; }
                }
                marks.push_back (pos);
                p = jmax (p + 1.0, pos + period);
            }
        }

        // TD-PSOLA synthesis (duration preserved): output grains at the new period, each taken from the
        // nearest analysis mark and overlap-added with a Hann window two periods long.
        AudioBuffer<float> synth (audio.getNumChannels(), n);
        synth.clear();
        std::vector<float> weight ((size_t) n, 0.0f);

        // The local period is the spacing of the analysis marks themselves, so with no pitch
        // change the synthesis marks land exactly on the analysis marks (perfect reconstruction).
        auto markSpacing = [&] (size_t idx) -> double
        {
            if (marks.size() < 2) return periodAt (marks.empty() ? 0.0 : marks[0]);
            if (idx + 1 < marks.size()) return marks[idx + 1] - marks[idx];
            return marks[idx] - marks[idx - 1];
        };

        size_t k = 0;
        double t = marks.empty() ? 0.0 : marks.front();
        while (t < n)
        {
            while (k + 1 < marks.size() && std::abs (marks[k + 1] - t) <= std::abs (marks[k] - t)) ++k;
            auto centre = marks[k];
            auto period = jmax (8.0, markSpacing (k));
            auto half = (int) std::ceil (period);

            for (int i = -half; i <= half; ++i)
            {
                auto src = (int) centre + i, dst = (int) t + i;
                if (src < 0 || src >= n || dst < 0 || dst >= n) continue;
                auto w = 0.5f + 0.5f * std::cos (MathConstants<float>::pi * (float) i / (float) half);
                for (int ch = 0; ch < audio.getNumChannels(); ++ch)
                    synth.addSample (ch, dst, w * audio.getSample (ch, src));
                weight[(size_t) dst] += w;
            }

            t += period / ratioAt (t);
        }

        for (int i = 0; i < n; ++i)
        {
            auto m = mask[(size_t) i];
            if (m <= 0) continue;
            auto w = weight[(size_t) i];
            for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            {
                auto processed = w > 1.0e-3f ? synth.getSample (ch, i) / w : audio.getSample (ch, i);
                out.setSample (ch, i, m * processed + (1.0f - m) * audio.getSample (ch, i));
            }
        }

        return out;
    }
}

namespace mixchive::pitch
{
    static float medianPitch (const Analysis& a, int from, int to)
    {
        std::vector<float> v;
        for (int f = juce::jmax (0, from); f < juce::jmin (to, a.numFrames()); ++f)
            if (a.midi[(size_t) f] > 0) v.push_back (a.midi[(size_t) f]);
        if (v.empty()) return 0.0f;
        std::sort (v.begin(), v.end());
        return v[v.size() / 2];
    }

    bool splitNote (const Analysis& a, std::vector<Note>& notes, int index, int atFrame)
    {
        if (! juce::isPositiveAndBelow (index, (int) notes.size())) return false;
        auto n = notes[(size_t) index];
        if (atFrame - n.startFrame < 3 || n.endFrame - atFrame < 3) return false;   // keep both halves usable
        auto left = n, right = n;
        left.endFrame = atFrame;
        right.startFrame = atFrame;
        right.glide = 0;
        // Each half keeps where it was moved to: same target centre, its own sung pitch.
        auto keepTarget = [&] (Note& h)
        {
            auto target = n.pitch + n.shift;
            h.pitch = medianPitch (a, h.startFrame, h.endFrame);
            if (h.pitch <= 0) h.pitch = n.pitch;
            h.shift = target - h.pitch;
        };
        keepTarget (left);
        keepTarget (right);
        notes[(size_t) index] = left;
        notes.insert (notes.begin() + index + 1, right);
        return true;
    }

    int mergeNotes (const Analysis& a, std::vector<Note>& notes, std::vector<int> idx)
    {
        std::sort (idx.begin(), idx.end());
        idx.erase (std::unique (idx.begin(), idx.end()), idx.end());
        if (idx.size() < 2) return idx.empty() ? -1 : idx.front();
        auto first = notes[(size_t) idx.front()];
        Note m = first;
        m.startFrame = first.startFrame;
        m.endFrame = notes[(size_t) idx.back()].endFrame;
        m.pitch = medianPitch (a, m.startFrame, m.endFrame);
        if (m.pitch <= 0) m.pitch = first.pitch;
        m.shift = (first.pitch + first.shift) - m.pitch;   // lands where the first note was put
        for (auto it = idx.rbegin(); it != idx.rend() - 1; ++it) notes.erase (notes.begin() + *it);
        notes[(size_t) idx.front()] = m;
        return idx.front();
    }
}
