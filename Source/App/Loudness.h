#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <atomic>
#include <array>

// Loudness and peak measurement as streaming services measure it (ITU-R BS.1770 / EBU R128),
// plus a true-peak safety limiter. All the audio-thread parts are allocation- and lock-free.
namespace mixchive::loudness
{
    constexpr float silenceLufs = -70.0f;

    //==========================================================================
    // Estimates the peak *between* samples (4x oversampling), which is what a DAC or an MP3/AAC
    // encoder produces and what streaming specs mean by "true peak".
    class TruePeak
    {
    public:
        TruePeak();
        void reset();
        float push (float sample);   // returns the largest |value| around this sample (4 points)

    private:
        static constexpr int phases = 4, tapsPerPhase = 12;
        std::array<std::array<float, tapsPerPhase>, phases> coeffs {};
        std::array<float, tapsPerPhase * 2> history {};
        int pos = 0;
    };

    //==========================================================================
    class Meter
    {
    public:
        void prepare (double sampleRate);
        void reset();                                   // message thread or before processing
        void process (const float* left, const float* right, int numSamples);   // right may equal left

        // Read from any thread.
        float momentary() const   { return momentaryLufs.load (std::memory_order_relaxed); }   // 400 ms
        float shortTerm() const   { return shortTermLufs.load (std::memory_order_relaxed); }   // 3 s
        float integrated() const;                                                           // whole song (gated)
        float truePeakDb() const  { return juce::Decibels::gainToDecibels (maxTruePeak.load (std::memory_order_relaxed), -100.0f); }
        float recentTruePeakDb() const { return juce::Decibels::gainToDecibels (recentTruePeak.load (std::memory_order_relaxed), -100.0f); }
        int clipCount() const     { return clips.load (std::memory_order_relaxed); }       // runs of samples at or over 0 dBFS
        double measuredSeconds() const { return (double) blocksSeen.load (std::memory_order_relaxed) * 0.1; }

        // Short-term loudness every 100 ms, oldest first (up to the last 60 s).
        int getHistory (float* dest, int maxValues) const;

        static constexpr int historySize = 600;

    private:
        struct Biquad
        {
            double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
            double process (double x) { auto y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
        };
        void finishBlock();

        double rate = 48000.0;
        int blockLength = 4800, inBlock = 0;
        double blockSum = 0.0;
        std::array<Biquad, 2> shelf, highPass;
        std::array<double, 30> recentBlocks {};
        int recentCount = 0, recentPos = 0;
        TruePeak tpLeft, tpRight;
        bool wasClipping = false;
        float blockTruePeak = 0.0f;

        static constexpr int bins = 800;   // 0.1 LU each, -70 .. +10 LUFS
        std::array<std::atomic<uint32_t>, bins> binCount {};
        std::array<std::atomic<double>, bins> binEnergy {};
        std::array<std::atomic<float>, historySize> history {};
        std::atomic<int> historyWritten { 0 };
        std::atomic<float> momentaryLufs { -100.0f }, shortTermLufs { -100.0f }, maxTruePeak { 0.0f }, recentTruePeak { 0.0f };
        std::atomic<int> clips { 0 };
        std::atomic<int64_t> blocksSeen { 0 };
    };

    //==========================================================================
    // Brickwall limiter on the true peak: never lets the output above the ceiling. Fixed latency
    // (about 1.75 ms), so the timing of the mix never changes when you switch it on or off.
    class Limiter
    {
    public:
        Limiter();
        void prepare (double sampleRate);
        int latencySamples() const   { return delay; }
        void process (float* left, float* right, int numSamples, bool enabled, float ceilingDb);   // right may be null
        float reductionDb() const    { return reduction.load (std::memory_order_relaxed); }

    private:
        static constexpr int maxLookahead = 400, detectorSlack = 12, maxDelay = maxLookahead + detectorSlack + 2;
        int lookahead = 72, delay = 84, window = 85;
        double releaseCoeff = 0.999;
        std::array<float, maxDelay * 2> delayL {}, delayR {};
        std::array<float, maxDelay * 2> required {};
        std::array<float, maxDelay * 2> smoothRing {};
        int writePos = 0, reqPos = 0, boxPos = 0;
        double boxSum = 0.0;
        float released = 1.0f;
        TruePeak tpL, tpR;
        std::atomic<float> reduction { 0.0f };
    };

    //==========================================================================
    struct FileReport
    {
        bool ok = false;
        juce::String error;
        double seconds = 0.0, sampleRate = 0.0;
        float integratedLufs = -100.0f, maxShortTermLufs = -100.0f, truePeakDb = -100.0f, samplePeakDb = -100.0f;
        int clips = 0;
    };

    FileReport analyseFile (const juce::File&);
    FileReport analyseBuffer (const juce::AudioBuffer<float>&, double sampleRate);

    juce::String format (float lufs);   // "-14.2 LUFS" or "-inf"

    //==========================================================================
    // What each platform does with your master (loudness normalisation targets).
    struct Platform
    {
        const char* name;
        float targetLufs;        // what the platform turns songs to
        float maxTruePeakDb;     // what it asks for
        bool turnsQuietUp;       // Spotify raises quiet songs (with its own limiter); Apple and YouTube don't
    };
    const std::array<Platform, 4>& platforms();
    juce::String adviceFor (const Platform&, const FileReport&);
}
