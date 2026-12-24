#pragma once

#include <juce_core/juce_core.h>
#include <vector>
#include <cmath>

// Real-time pitch tools for the KORD plugins: a YIN pitch detector and a pitch-synchronous
// (PSOLA) pitch shifter. Both work sample by sample and never allocate after prepare().
namespace kord::pitchrt
{
    // YIN (de Cheveigne & Kawahara 2002) on the most recent samples, run every 'hop' samples.
    class Yin
    {
    public:
        void prepare (double sampleRate, float minHz = 70.0f, float maxHz = 1100.0f)
        {
            sr = sampleRate;
            tauMin = juce::jmax (2, (int) (sr / maxHz));
            tauMax = (int) (sr / minHz);
            window = juce::jmax (384, tauMax);
            buf.assign ((size_t) juce::nextPowerOfTwo (window + tauMax + 8), 0.0f);
            diff.assign ((size_t) tauMax + 2, 0.0f);
            w = 0; count = 0; hz = 0; confidence = 0;
            hop = juce::jmax (128, (int) (sr * 0.008));
        }

        // Push one sample; returns true when a new estimate is ready (see hz / confidence).
        bool push (float x)
        {
            buf[(size_t) w] = x;
            w = (w + 1) & ((int) buf.size() - 1);
            if (++count < hop) return false;
            count = 0;
            analyse();
            return true;
        }

        float hz = 0;           // 0 when unvoiced
        float confidence = 0;   // 0..1
        float level = 0;        // RMS of the window

    private:
        double sr = 48000;
        int tauMin = 40, tauMax = 700, window = 1024, hop = 384, w = 0, count = 0;
        std::vector<float> buf, diff;

        float at (int ago) const   { return buf[(size_t) ((w - 1 - ago) & ((int) buf.size() - 1))]; }

        void analyse()
        {
            // Energy gate: too quiet means no pitch.
            double e = 0;
            for (int i = 0; i < window; ++i) { auto v = at (i); e += v * v; }
            level = (float) std::sqrt (e / window);
            if (level < 0.003f) { hz = 0; confidence = 0; return; }

            // Difference function, then the cumulative mean normalised difference.
            // Compare a whole window (at least one slowest period) with its delayed copy.
            const int span = window;
            diff[0] = 1.0f;
            double running = 0;
            for (int tau = 1; tau <= tauMax; ++tau)
            {
                double d = 0;
                for (int i = 0; i < span; i += 2)   // every other sample: plenty for voice, half the work
                {
                    auto delta = at (i) - at (i + tau);
                    d += delta * delta;
                }
                running += d;
                diff[(size_t) tau] = running > 0 ? (float) (d * tau / running) : 1.0f;
            }
            int best = -1;
            for (int tau = tauMin; tau < tauMax; ++tau)
                if (diff[(size_t) tau] < 0.15f)
                {
                    while (tau + 1 < tauMax && diff[(size_t) tau + 1] < diff[(size_t) tau]) ++tau;
                    best = tau;
                    break;
                }
            if (best < 0) { hz = 0; confidence = 0; return; }
            // Parabolic interpolation for a finer period.
            auto a = diff[(size_t) best - 1], b = diff[(size_t) best], c = diff[(size_t) best + 1];
            auto denom = a + c - 2.0f * b;
            auto t = (float) best + (std::abs (denom) > 1e-9f ? 0.5f * (a - c) / denom : 0.0f);
            hz = (float) (sr / t);
            confidence = juce::jlimit (0.0f, 1.0f, 1.0f - b);
        }
    };

    // Pitch-synchronous overlap-add (TD-PSOLA). The input is cut into grains two periods long,
    // centred on marks exactly one period apart, so consecutive grains are in phase with each other
    // and overlap without combing (no chorus). Re-spacing the grains at period/ratio changes the
    // pitch while each grain keeps the voice's formants. Unvoiced sound (S, T, breaths) passes
    // through untouched: short Hann grains at their own positions sum back to the input exactly.
    //
    // The output is delayed by latency() samples, enough to always have 1.5 periods of input
    // ahead of the grain being placed. Per sample, give the ratio and period (0 = unvoiced) that
    // apply to the input arriving now; they're looked up again at the grain's own input time.
    class Psola
    {
    public:
        // shortGrains: one-period grains taken from the past only, for ~1 period of latency
        // (for recording through it). A little thinner than the full two-period grains.
        void prepare (double sampleRate, int channels, float maxPeriod, int lookAheadSamples, bool shortGrains = false)
        {
            sr = sampleRate;
            shortMode = shortGrains;
            L = shortGrains ? (int) std::ceil (maxPeriod) + 8 : (int) std::ceil (2.5f * maxPeriod) + 8;
            if (shortGrains) lookAheadSamples = 0;
            look = juce::jlimit (0, L - (int) maxPeriod - 4, lookAheadSamples);
            size = juce::nextPowerOfTwo (L * 4 + (int) maxPeriod * 4 + 64);
            mask = size - 1;
            in.assign ((size_t) channels, std::vector<float> ((size_t) size, 0.0f));
            out.assign ((size_t) channels, std::vector<float> ((size_t) size, 0.0f));
            ratioAt.assign ((size_t) size, 1.0f);
            periodAt.assign ((size_t) size, 0.0f);
            unvoicedPeriod = (float) (sampleRate * 0.005);
            n = 0; S = 0; A = 0;
        }
        int latency() const   { return L; }

        void process (float* frame, int channels, float ratio, float period)
        {
            auto idx = (int) (n & mask);
            for (int c = 0; c < channels; ++c) in[(size_t) c][(size_t) idx] = frame[c];
            ratioAt[(size_t) idx] = ratio;
            periodAt[(size_t) idx] = period;

            const auto o = n - L;   // the output sample due now (in input time)
            for (int guard = 0; guard < 64; ++guard)
            {
                auto at = (juce::int64) S + look;
                if (at > n) at = n;
                auto T = periodAt[(size_t) (at & mask)];
                auto r = ratioAt[(size_t) (at & mask)];
                const bool voiced = T > 8.0f;
                if (! voiced) { T = unvoicedPeriod; r = 1.0f; }
                const int half = juce::jmax (2, (int) std::lround (shortMode ? T * 0.5f : T));
                if (S - (double) half > (double) (o + 1)) break;   // the next grain isn't needed yet

                if (voiced && shortMode)
                {
                    // Only marks at or before this grain's time: its input has already arrived.
                    if (A > S || A < S - 4.0 * T) A = S;
                    while (A + T <= S) A += T;
                }
                else if (voiced)
                {
                    // Analysis marks one period apart: move to the mark nearest this grain's time.
                    if (A > S + T || A < S - 4.0 * T) A = S;
                    while (A + 0.5 * T < S) A += T;
                }
                else
                    A = S;

                // Grain: input around A, Hann window over +-one period, placed at (fractional) S.
                // Short grains overlap half as much (and less when raising): make up their level.
                const auto hop = voiced ? juce::jmax (4.0, (double) T / (double) r) : (double) half;
                const auto g = shortMode && voiced ? (float) juce::jlimit (0.5, 4.0, 2.0 * hop / (double) T) : 1.0f;
                const auto s0 = (juce::int64) std::floor (S);
                const auto frac = S - (double) s0;
                for (int k = -half + 1; k < half; ++k)
                {
                    const auto w = 0.5f + 0.5f * std::cos (juce::MathConstants<float>::pi * (float) k / (float) half);
                    const auto src = A + (double) k - frac;
                    const auto i0 = (juce::int64) std::floor (src);
                    const auto f = (float) (src - (double) i0);
                    const auto dst = (size_t) ((s0 + k) & mask);
                    for (int c = 0; c < channels; ++c)
                    {
                        auto& line = in[(size_t) c];
                        const auto a = line[(size_t) (i0 & mask)], b = line[(size_t) ((i0 + 1) & mask)];
                        out[(size_t) c][dst] += g * w * (a + f * (b - a));
                    }
                }
                S += hop;
            }

            const auto oi = (size_t) (o & mask);
            for (int c = 0; c < channels; ++c)
            {
                frame[c] = o >= 0 ? out[(size_t) c][oi] : 0.0f;
                out[(size_t) c][oi] = 0.0f;
            }
            ++n;
        }

    private:
        double sr = 48000, S = 0, A = 0;
        bool shortMode = false;
        int L = 1024, look = 0, size = 8192, mask = 8191;
        float unvoicedPeriod = 240.0f;
        juce::int64 n = 0;
        std::vector<std::vector<float>> in, out;
        std::vector<float> ratioAt, periodAt;
    };

    // Scales as 12-note masks, root C.
    inline const int* scaleMask (int scale)
    {
        static const int masks[][12] = {
            { 1,1,1,1,1,1,1,1,1,1,1,1 },   // chromatic
            { 1,0,1,0,1,1,0,1,0,1,0,1 },   // major
            { 1,0,1,1,0,1,0,1,1,0,1,0 },   // natural minor
            { 1,0,1,1,0,1,0,1,1,0,0,1 },   // harmonic minor
            { 1,0,1,0,1,0,0,1,0,1,0,0 },   // major pentatonic
            { 1,0,0,1,0,1,0,1,0,0,1,0 },   // minor pentatonic
        };
        return masks[juce::jlimit (0, 5, scale)];
    }

    // The nearest note in key/scale to a (fractional) MIDI note.
    inline float nearestInScale (float midi, int key, int scale)
    {
        auto* mask = scaleMask (scale);
        auto best = std::round (midi);
        float bestDist = 99.0f;
        for (int n = (int) std::floor (midi) - 2; n <= (int) std::ceil (midi) + 2; ++n)
            if (mask[((n - key) % 12 + 12) % 12] && std::abs ((float) n - midi) < bestDist)
            {
                bestDist = std::abs ((float) n - midi);
                best = (float) n;
            }
        return best;
    }
}
