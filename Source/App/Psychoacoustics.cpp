#include "Psychoacoustics.h"

namespace mixchive::psycho
{
    using namespace juce;

    const char* metricName (Metric m)
    {
        static const char* names[] = { "Loudness", "Transient sharpness", "Brightness", "Density",
                                       "Apparent distance", "Stereo width", "Vocal prominence", "Harshness" };
        return names[(int) m];
    }

    const char* metricHelp (Metric m)
    {
        static const char* help[] = {
            "Perceived loudness: K-weighted level over 400 ms, like a LUFS meter (momentary).",
            "How hard the attacks hit: how fast the spectrum jumps up from one moment to the next.",
            "Where the energy sits: the spectrum's centre of gravity. Higher = brighter.",
            "How full the spectrum is: the share of frequency bands that are busy at once.",
            "Little top end and soft attacks make a sound seem further away; bright, punchy sound seems close.",
            "How wide it sounds: 0 is mono, higher means left and right differ more.",
            "How much of the energy sits where a voice cuts through (300 Hz-4 kHz, mostly 1-4 kHz).",
            "Upper mids (2-5 kHz) against the body (200 Hz-2 kHz). Red areas are harsher than usual for this clip." };
        return help[(int) m];
    }

    namespace
    {
        // K-weighting approximation on a magnitude spectrum: low cut below ~100 Hz, +4 dB shelf above ~1.5 kHz.
        float kWeight (float hz)
        {
            auto hp = hz / 100.0f;
            auto low = (hp * hp * hp * hp) / (1.0f + hp * hp * hp * hp);
            auto shelf = 1.0f + 0.585f / (1.0f + std::pow (1500.0f / jmax (1.0f, hz), 2.0f));   // amplitude up to x1.585 (+4 dB)
            return low * shelf * shelf;
        }

        float percentile (std::vector<float> v, float fraction)
        {
            if (v.empty()) return 0.0f;
            auto mid = v.begin() + (long) ((float) (v.size() - 1) * fraction);
            std::nth_element (v.begin(), mid, v.end());
            return *mid;
        }
    }

    Analysis analyse (const AudioBuffer<float>& audio, double sampleRate, std::function<bool()> shouldStop)
    {
        Analysis a;
        a.sampleRate = sampleRate;
        a.hop = sampleRate > 60000.0 ? 2048 : 1024;
        const int order = a.hop == 2048 ? 12 : 11, size = 1 << order;
        dsp::FFT fft (order);
        std::vector<float> window ((size_t) size);
        for (int i = 0; i < size; ++i)
            window[(size_t) i] = 0.5f - 0.5f * std::cos (MathConstants<float>::twoPi * (float) i / (float) size);

        const int n = audio.getNumSamples();
        const int chans = jmin (2, audio.getNumChannels());
        if (n <= 0 || chans == 0)
            return a;

        const int numFrames = jmax (1, (n + a.hop - 1) / a.hop);
        const int bins = size / 2;
        const float binHz = (float) sampleRate / (float) size;

        // 1/3-octave band edges from 100 Hz to 10 kHz
        std::vector<std::pair<int, int>> bands;
        for (float f = 100.0f; f < 10000.0f; f *= 1.2599f)
            bands.push_back ({ jlimit (1, bins - 1, (int) (f / binHz)), jlimit (1, bins, (int) (f * 1.2599f / binHz) + 1) });

        std::vector<float> buf ((size_t) size * 2), mag ((size_t) bins), prevLog ((size_t) bins, -100.0f);
        std::vector<float> kPower ((size_t) numFrames), fluxRaw ((size_t) numFrames), hfShare ((size_t) numFrames);
        a.frames.resize ((size_t) numFrames);
        a.peak.resize ((size_t) numFrames);

        for (int fr = 0; fr < numFrames; ++fr)
        {
            if (shouldStop && (fr & 63) == 0 && shouldStop())
                return {};

            const int centre = fr * a.hop;
            const int start = centre - size / 2;
            auto& out = a.frames[(size_t) fr];

            // Mono mix into the FFT buffer; stereo correlation and peak over the hop.
            std::fill (buf.begin(), buf.end(), 0.0f);
            for (int i = 0; i < size; ++i)
            {
                auto s = start + i;
                if (s < 0 || s >= n) continue;
                float v = 0;
                for (int c = 0; c < chans; ++c) v += audio.getSample (c, s);
                buf[(size_t) i] = v / (float) chans * window[(size_t) i];
            }

            double ll = 0, rr = 0, lr = 0;
            float pk = 0;
            for (int s = centre; s < jmin (n, centre + a.hop); ++s)
            {
                auto l = audio.getSample (0, s), r = audio.getSample (chans - 1, s);
                ll += l * l; rr += r * r; lr += l * r;
                pk = jmax (pk, std::abs (l), std::abs (r));
            }
            a.peak[(size_t) fr] = pk;
            out[width] = chans < 2 || ll < 1e-12 || rr < 1e-12 ? 0.0f
                                                                : jlimit (0.0f, 1.0f, (float) (1.0 - lr / std::sqrt (ll * rr)));

            fft.performFrequencyOnlyForwardTransform (buf.data(), true);

            double total = 1e-12, kSum = 0, centroidNum = 0, voice = 0, presence = 0, body = 1e-12, upper = 0, high = 0, flux = 0;
            for (int b = 1; b < bins; ++b)
            {
                auto m = buf[(size_t) b];
                auto p = (double) m * m;
                auto hz = (float) b * binHz;
                mag[(size_t) b] = m;
                total += p;
                kSum += p * kWeight (hz);
                centroidNum += p * hz;
                if (hz >= 300 && hz < 4000)   voice += p * (hz >= 1000 ? 1.0 : 0.5);
                if (hz >= 200 && hz < 2000)   body += p;
                if (hz >= 2000 && hz < 5000)  upper += p;
                if (hz >= 4000)               high += p;
                auto lg = 20.0f * std::log10 (m + 1e-9f);
                flux += jmax (0.0f, lg - prevLog[(size_t) b]) * (hz > 150 ? 1.0f : 0.3f);
                prevLog[(size_t) b] = lg;
            }

            // Parseval: mean square = 2 * sum(|X|^2 over half the bins) / (N^2 * mean(w^2)); channels add, as in BS.1770.
            kPower[(size_t) fr] = (float) (2.0 * kSum / ((double) size * size * 0.375) * chans);
            out[brightness] = (float) (centroidNum / total);
            out[prominence] = jlimit (0.0f, 1.0f, (float) (voice / total));
            out[harshness] = (float) (10.0 * std::log10 ((upper + 1e-12) / body));
            hfShare[(size_t) fr] = (float) (high / total);
            fluxRaw[(size_t) fr] = (float) (flux / bins);

            // Density: bands within 20 dB of the loudest band
            std::vector<float> bandDb;
            float loudest = -200.0f;
            for (auto [lo, hi] : bands)
            {
                double e = 1e-12;
                for (int b = lo; b < hi && b < bins; ++b) e += (double) mag[(size_t) b] * mag[(size_t) b];
                auto db = (float) (10.0 * std::log10 (e / jmax (1, hi - lo)));
                bandDb.push_back (db);
                loudest = jmax (loudest, db);
            }
            int busy = 0;
            for (auto db : bandDb) if (db > loudest - 20.0f) ++busy;
            out[density] = total < 1e-8 ? 0.0f : (float) busy / (float) jmax (1, (int) bandDb.size());
        }

        // Loudness: mean K-weighted power over 400 ms, in dB (LUFS-like; -0.691 dB like BS.1770)
        auto win = jmax (1, roundToInt (0.4 / a.secondsPerFrame()));
        double run = 0;
        for (int fr = 0; fr < numFrames; ++fr)
        {
            run += kPower[(size_t) fr];
            if (fr >= win) run -= kPower[(size_t) (fr - win)];
            auto mean = run / jmin (fr + 1, win);
            a.frames[(size_t) fr][loudness] = mean > 1e-10 ? (float) (-0.691 + 10.0 * std::log10 (mean)) : -100.0f;
        }

        // Sharpness: flux scaled so a hard drum hit lands near 1
        for (int fr = 0; fr < numFrames; ++fr)
            a.frames[(size_t) fr][sharpness] = jlimit (0.0f, 1.0f, fluxRaw[(size_t) fr] / 6.0f);

        // Distance: smoothed (300 ms) lack of top end and lack of attack; silence counts as "far".
        auto dwin = jmax (1, roundToInt (0.3 / a.secondsPerFrame()));
        for (int fr = 0; fr < numFrames; ++fr)
        {
            double hf = 0, sh = 0;
            int count = 0;
            for (int k = jmax (0, fr - dwin); k <= fr; ++k) { hf += hfShare[(size_t) k]; sh += a.frames[(size_t) k][sharpness]; ++count; }
            auto close = 0.6f * jlimit (0.0f, 1.0f, (float) (hf / count) / 0.12f) + 0.4f * jlimit (0.0f, 1.0f, (float) (sh / count) / 0.35f);
            a.frames[(size_t) fr][distance] = a.frames[(size_t) fr][loudness] < -60.0f ? 1.0f : 1.0f - close;
        }

        // Harsh threshold: what's usual for this clip (the 35th percentile of the audible frames, so a clip
        // that's harsh for much of its length still has a calm reference) + 4 dB.
        std::vector<float> audible;
        for (auto& f : a.frames)
            if (f[loudness] > -45.0f) audible.push_back (f[harshness]);
        a.harshThreshold = percentile (audible, 0.35f) + 4.0f;
        return a;
    }

    std::optional<Analysis> analyseFile (const File& file, double offset, double length, std::function<bool()> shouldStop)
    {
        AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> reader (fm.createReaderFor (file));
        if (reader == nullptr || reader->sampleRate <= 0)
            return std::nullopt;

        auto start = jlimit ((int64) 0, reader->lengthInSamples, (int64) (offset * reader->sampleRate));
        auto count = (int) jlimit ((int64) 0, jmin (reader->lengthInSamples - start, (int64) (60.0 * 20.0 * reader->sampleRate)),
                                   (int64) (length * reader->sampleRate));
        AudioBuffer<float> buffer ((int) jmax (1u, jmin (2u, reader->numChannels)), jmax (1, count));
        buffer.clear();
        reader->read (&buffer, 0, count, start, true, buffer.getNumChannels() > 1);
        auto a = analyse (buffer, reader->sampleRate, std::move (shouldStop));
        if (a.frames.empty())
            return std::nullopt;
        return a;
    }
}
