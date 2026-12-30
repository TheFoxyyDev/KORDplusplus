#include "Loudness.h"

namespace mixchive::loudness
{
    using namespace juce;

    namespace
    {
        float lufsOf (double meanSquare)
        {
            return meanSquare <= 1.0e-12 ? -100.0f : (float) (-0.691 + 10.0 * std::log10 (meanSquare));
        }
    }

    //==========================================================================
    TruePeak::TruePeak()
    {
        // Windowed-sinc interpolator (4 phases of 12 taps); each phase sums to 1.
        constexpr int total = phases * tapsPerPhase;
        for (int p = 0; p < phases; ++p)
        {
            double sum = 0.0;
            for (int j = 0; j < tapsPerPhase; ++j)
            {
                auto n = j * phases + p;
                auto x = (n - (total - 1) * 0.5) / (double) phases;
                auto sinc = std::abs (x) < 1.0e-9 ? 1.0 : std::sin (MathConstants<double>::pi * x) / (MathConstants<double>::pi * x);
                auto w = 0.42 - 0.5 * std::cos (2.0 * MathConstants<double>::pi * (n + 0.5) / total)
                              + 0.08 * std::cos (4.0 * MathConstants<double>::pi * (n + 0.5) / total);
                coeffs[(size_t) p][(size_t) j] = (float) (sinc * w);
                sum += sinc * w;
            }
            for (auto& c : coeffs[(size_t) p])
                c = (float) (c / sum);
        }
        reset();
    }

    void TruePeak::reset()
    {
        history.fill (0.0f);
        pos = 0;
    }

    float TruePeak::push (float sample)
    {
        // Each sample is stored twice so the last 12 are always contiguous.
        history[(size_t) pos] = sample;
        history[(size_t) (pos + tapsPerPhase)] = sample;
        pos = (pos + 1) % tapsPerPhase;

        auto* h = history.data() + pos;   // oldest first
        float peak = std::abs (h[tapsPerPhase / 2]);
        for (auto& c : coeffs)
        {
            float y = 0.0f;
            for (int j = 0; j < tapsPerPhase; ++j)
                y += c[(size_t) j] * h[tapsPerPhase - 1 - j];
            peak = jmax (peak, std::abs (y));
        }
        return peak;
    }

    //==========================================================================
    void Meter::prepare (double sampleRate)
    {
        rate = sampleRate > 0 ? sampleRate : 48000.0;
        blockLength = jmax (1, roundToInt (rate * 0.1));

        // K-weighting (BS.1770): a high shelf (head) and a high-pass (RLB), for any sample rate.
        {
            const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
            auto K = std::tan (MathConstants<double>::pi * f0 / rate);
            auto Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416);
            auto a0 = 1.0 + K / Q + K * K;
            for (auto& b : shelf)
            {
                b.b0 = (Vh + Vb * K / Q + K * K) / a0;
                b.b1 = 2.0 * (K * K - Vh) / a0;
                b.b2 = (Vh - Vb * K / Q + K * K) / a0;
                b.a1 = 2.0 * (K * K - 1.0) / a0;
                b.a2 = (1.0 - K / Q + K * K) / a0;
            }
        }
        {
            const double f0 = 38.13547087602444, Q = 0.5003270373238773;
            auto K = std::tan (MathConstants<double>::pi * f0 / rate);
            auto a0 = 1.0 + K / Q + K * K;
            for (auto& b : highPass)
            {
                b.b0 = 1.0; b.b1 = -2.0; b.b2 = 1.0;
                b.a1 = 2.0 * (K * K - 1.0) / a0;
                b.a2 = (1.0 - K / Q + K * K) / a0;
            }
        }
        reset();
    }

    void Meter::reset()
    {
        for (auto* b : { &shelf[0], &shelf[1], &highPass[0], &highPass[1] })
            b->z1 = b->z2 = 0.0;
        inBlock = 0;
        blockSum = 0.0;
        recentBlocks.fill (0.0);
        recentCount = recentPos = 0;
        tpLeft.reset();
        tpRight.reset();
        wasClipping = false;
        blockTruePeak = 0.0f;
        for (auto& c : binCount)  c.store (0, std::memory_order_relaxed);
        for (auto& e : binEnergy) e.store (0.0, std::memory_order_relaxed);
        for (auto& h : history)   h.store (-100.0f, std::memory_order_relaxed);
        historyWritten.store (0);
        momentaryLufs.store (-100.0f);
        shortTermLufs.store (-100.0f);
        maxTruePeak.store (0.0f);
        recentTruePeak.store (0.0f);
        clips.store (0);
        blocksSeen.store (0);
    }

    void Meter::process (const float* left, const float* right, int numSamples)
    {
        if (right == nullptr) right = left;
        auto stereo = right != left;

        for (int i = 0; i < numSamples; ++i)
        {
            auto l = left[i], r = right[i];

            auto kl = highPass[0].process (shelf[0].process (l));
            auto kr = stereo ? highPass[1].process (shelf[1].process (r)) : kl;
            blockSum += kl * kl + (stereo ? kr * kr : 0.0);

            auto tp = jmax (tpLeft.push (l), stereo ? tpRight.push (r) : 0.0f);
            blockTruePeak = jmax (blockTruePeak, tp);

            auto clipping = std::abs (l) >= 1.0f || std::abs (r) >= 1.0f;
            if (clipping && ! wasClipping)
                clips.store (clips.load (std::memory_order_relaxed) + 1, std::memory_order_relaxed);
            wasClipping = clipping;

            if (++inBlock >= blockLength)
                finishBlock();
        }
    }

    void Meter::finishBlock()
    {
        recentBlocks[(size_t) recentPos] = blockSum / blockLength;
        recentPos = (recentPos + 1) % (int) recentBlocks.size();
        recentCount = jmin (recentCount + 1, (int) recentBlocks.size());
        blockSum = 0.0;
        inBlock = 0;

        auto meanOf = [this] (int n)
        {
            n = jmin (n, recentCount);
            double sum = 0.0;
            for (int k = 1; k <= n; ++k)
                sum += recentBlocks[(size_t) ((recentPos - k + (int) recentBlocks.size()) % (int) recentBlocks.size())];
            return n > 0 ? sum / n : 0.0;
        };

        auto momentaryEnergy = meanOf (4);
        auto m = lufsOf (momentaryEnergy);
        auto s = lufsOf (meanOf (30));
        momentaryLufs.store (m, std::memory_order_relaxed);
        shortTermLufs.store (s, std::memory_order_relaxed);

        // Gating blocks: 400 ms, every 100 ms (75% overlap), into a 0.1 LU histogram.
        if (recentCount >= 4 && m > silenceLufs)
        {
            auto bin = jlimit (0, bins - 1, (int) ((m - silenceLufs) * 10.0f));
            binCount[(size_t) bin].store (binCount[(size_t) bin].load (std::memory_order_relaxed) + 1, std::memory_order_relaxed);
            binEnergy[(size_t) bin].store (binEnergy[(size_t) bin].load (std::memory_order_relaxed) + momentaryEnergy, std::memory_order_relaxed);
        }

        auto written = historyWritten.load (std::memory_order_relaxed);
        history[(size_t) (written % historySize)].store (s, std::memory_order_relaxed);
        historyWritten.store (written + 1, std::memory_order_release);

        maxTruePeak.store (jmax (maxTruePeak.load (std::memory_order_relaxed), blockTruePeak), std::memory_order_relaxed);
        recentTruePeak.store (blockTruePeak, std::memory_order_relaxed);
        blockTruePeak = 0.0f;
        blocksSeen.store (blocksSeen.load (std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    }

    float Meter::integrated() const
    {
        double energy = 0.0;
        uint64_t count = 0;
        for (int b = 0; b < bins; ++b)
        {
            energy += binEnergy[(size_t) b].load (std::memory_order_relaxed);
            count += binCount[(size_t) b].load (std::memory_order_relaxed);
        }
        if (count == 0)
            return -100.0f;

        auto relativeGate = lufsOf (energy / (double) count) - 10.0f;
        energy = 0.0;
        count = 0;
        for (int b = jmax (0, (int) std::ceil ((relativeGate - silenceLufs) * 10.0f)); b < bins; ++b)
        {
            energy += binEnergy[(size_t) b].load (std::memory_order_relaxed);
            count += binCount[(size_t) b].load (std::memory_order_relaxed);
        }
        return count == 0 ? -100.0f : lufsOf (energy / (double) count);
    }

    int Meter::getHistory (float* dest, int maxValues) const
    {
        auto written = historyWritten.load (std::memory_order_acquire);
        auto n = jmin (maxValues, historySize, written);
        for (int i = 0; i < n; ++i)
            dest[i] = history[(size_t) ((written - n + i) % historySize)].load (std::memory_order_relaxed);
        return n;
    }

    //==========================================================================
    Limiter::Limiter()  { prepare (48000.0); }

    void Limiter::prepare (double sampleRate)
    {
        lookahead = jlimit (8, maxLookahead, roundToInt (sampleRate * 0.0015));
        delay = lookahead + detectorSlack;
        window = lookahead + detectorSlack + 1;
        releaseCoeff = std::exp (-1.0 / (0.08 * sampleRate));   // 80 ms release
        delayL.fill (0.0f);
        delayR.fill (0.0f);
        required.fill (1.0f);
        smoothRing.fill (1.0f);
        writePos = reqPos = boxPos = 0;
        boxSum = lookahead;
        released = 1.0f;
        tpL.reset();
        tpR.reset();
        reduction.store (0.0f);
    }

    void Limiter::process (float* left, float* right, int numSamples, bool enabled, float ceilingDb)
    {
        // Gain needed for each incoming sample (true-peak detection), the smallest over the lookahead
        // window, an 80 ms release, then a moving average over the lookahead so the gain glides down
        // before the peak arrives. Every average only includes gains <= the one the peak needs,
        // so the delayed output can't exceed the ceiling.
        auto ceiling = Decibels::decibelsToGain (ceilingDb);
        auto size = (int) delayL.size();
        float maxReduction = 1.0f;

        for (int i = 0; i < numSamples; ++i)
        {
            auto l = left[i], r = right != nullptr ? right[i] : left[i];

            auto peak = jmax (tpL.push (l), right != nullptr ? tpR.push (r) : 0.0f);
            auto need = enabled && peak > ceiling ? ceiling / peak : 1.0f;

            required[(size_t) reqPos] = need;
            reqPos = (reqPos + 1) % window;
            float h = 1.0f;
            for (int k = 0; k < window; ++k)
                h = jmin (h, required[(size_t) k]);

            released = jmin (h, (float) (1.0 - (1.0 - released) * releaseCoeff));

            boxSum += released - smoothRing[(size_t) boxPos];
            smoothRing[(size_t) boxPos] = released;
            boxPos = (boxPos + 1) % lookahead;
            auto gain = (float) jmin (1.0, boxSum / lookahead);
            if (boxPos == 0)   // stop rounding errors from adding up
            {
                boxSum = 0.0;
                for (int k = 0; k < lookahead; ++k) boxSum += smoothRing[(size_t) k];
            }

            delayL[(size_t) writePos] = l;
            delayR[(size_t) writePos] = r;
            auto readPos = (writePos - delay + size) % size;
            writePos = (writePos + 1) % size;

            left[i] = delayL[(size_t) readPos] * gain;
            if (right != nullptr)
                right[i] = delayR[(size_t) readPos] * gain;
            maxReduction = jmin (maxReduction, gain);
        }

        reduction.store (Decibels::gainToDecibels (maxReduction, -60.0f), std::memory_order_relaxed);
    }

    //==========================================================================
    FileReport analyseBuffer (const AudioBuffer<float>& buffer, double sampleRate)
    {
        FileReport report;
        if (buffer.getNumSamples() == 0 || sampleRate <= 0)
        {
            report.error = "No audio.";
            return report;
        }

        auto meter = std::make_unique<Meter>();
        meter->prepare (sampleRate);
        auto* l = buffer.getReadPointer (0);
        auto* r = buffer.getNumChannels() > 1 ? buffer.getReadPointer (1) : l;
        float maxShort = -100.0f;
        const int chunk = 4096;
        for (int start = 0; start < buffer.getNumSamples(); start += chunk)
        {
            auto n = jmin (chunk, buffer.getNumSamples() - start);
            meter->process (l + start, r + start, n);
            if (meter->measuredSeconds() >= 3.0)
                maxShort = jmax (maxShort, meter->shortTerm());
        }

        report.ok = true;
        report.sampleRate = sampleRate;
        report.seconds = buffer.getNumSamples() / sampleRate;
        report.integratedLufs = meter->integrated();
        report.maxShortTermLufs = maxShort;
        report.truePeakDb = meter->truePeakDb();
        float peak = 0.0f;
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            peak = jmax (peak, buffer.getMagnitude (ch, 0, buffer.getNumSamples()));
        report.samplePeakDb = Decibels::gainToDecibels (peak, -100.0f);
        report.truePeakDb = jmax (report.truePeakDb, report.samplePeakDb);
        report.clips = meter->clipCount();
        return report;
    }

    FileReport analyseFile (const File& file)
    {
        AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr)
        {
            FileReport r;
            r.error = "Couldn't read " + file.getFileName() + ".";
            return r;
        }

        auto length = (int) std::min<int64> (reader->lengthInSamples, (int64) (reader->sampleRate * 60.0 * 20.0));
        AudioBuffer<float> buffer ((int) jlimit (1u, 2u, reader->numChannels), length);
        reader->read (&buffer, 0, length, 0, true, buffer.getNumChannels() > 1);
        return analyseBuffer (buffer, reader->sampleRate);
    }

    String format (float lufs)
    {
        return lufs <= -99.0f ? String ("-inf") : String (lufs, 1);
    }

    //==========================================================================
    const std::array<Platform, 4>& platforms()
    {
        static const std::array<Platform, 4> list { {
            { "Spotify",     -14.0f, -1.0f, true },
            { "Apple Music", -16.0f, -1.0f, true },
            { "YouTube",     -14.0f, -1.0f, false },
            { "SoundCloud",  -11.0f, -1.0f, false },   // doesn't normalise; around -9 to -11 sits with other releases
        } };
        return list;
    }

    String adviceFor (const Platform& p, const FileReport& r)
    {
        if (! r.ok) return r.error;

        StringArray lines;
        auto diff = p.targetLufs - r.integratedLufs;
        auto soundCloud = String (p.name) == "SoundCloud";

        if (soundCloud)
        {
            lines.add ("SoundCloud plays it as it is (no loudness normalisation).");
            if (r.integratedLufs < -14.0f)
                lines.add ("At " + format (r.integratedLufs) + " LUFS it will sound quieter than most uploads; around -9 to -11 LUFS is typical.");
        }
        else if (std::abs (diff) < 0.5f)
        {
            lines.add (String (p.name) + " will play it at about the level you made it.");
        }
        else if (diff < 0.0f)
        {
            lines.add (String (p.name) + " will turn it down " + String (-diff, 1) + " dB (it plays songs at " + String (p.targetLufs, 0) + " LUFS). "
                       "Fine: it keeps your sound, but squashing it louder than this gains you nothing there.");
        }
        else
        {
            auto headroom = p.maxTruePeakDb - r.truePeakDb;
            if (p.turnsQuietUp && headroom > 0.5f)
                lines.add (String (p.name) + " will turn it up about " + String (jmin (diff, headroom), 1) + " dB" + (headroom < diff ? " (as far as its peaks allow), so it will still be a bit quieter than other songs." : "."));
            else
                lines.add ("It will play " + String (diff, 1) + " dB quieter than most songs on " + String (p.name) + ". Push the master limiter a little harder if you want it level with them.");
        }

        if (r.truePeakDb > p.maxTruePeakDb)
            lines.add ("True peak " + String (r.truePeakDb, 1) + " dBTP is above " + String (p.maxTruePeakDb, 0) + " dBTP: the "
                       + String (soundCloud ? "MP3/AAC" : "streaming") + " encoding may distort. Turn on the safety limiter (ceiling -1 dB).");
        else
            lines.add ("True peak " + String (r.truePeakDb, 1) + " dBTP: safe.");

        if (r.clips > 0)
            lines.add (String (r.clips) + " clip" + (r.clips == 1 ? "" : "s") + " (samples at full scale) in the file.");
        return lines.joinIntoString ("\n");
    }
}
