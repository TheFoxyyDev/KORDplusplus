#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_graphics/juce_graphics.h>

namespace mixchive
{
    // Writes an MP4 (H.264 + AAC) with the system's own encoders: AVFoundation on macOS
    // (VideoWriter.mm), Media Foundation on Windows (VideoWriterWindows.cpp).
    // Use one from a single thread. Nothing is left behind if it isn't finished.
    class VideoWriter
    {
    public:
        static constexpr double audioRate = 48000.0;

        struct Settings
        {
            juce::File file;
            int width = 1080, height = 1920, fps = 30, bitrate = 14000000;
            const juce::AudioBuffer<float>* audio = nullptr;   // stereo, 48 kHz, alive until finish()
        };

        // Null (and why, in error) when this computer can't make videos.
        static std::unique_ptr<VideoWriter> create (const Settings&, juce::String& error);
        virtual ~VideoWriter() = default;

        virtual bool addFrame (const juce::Image&) = 0;   // software ARGB, exactly width x height
        virtual bool finish() = 0;
        juce::String error;
    };

    // What's in a video file (the tests check finished videos with this).
    struct VideoInfo
    {
        int width = 0, height = 0;
        double fps = 0, seconds = 0, audioSeconds = 0;
        juce::Image frame;   // the picture at `frameAt` (macOS only)
    };
    VideoInfo readVideoInfo (const juce::File&, double frameAt = 0);
}
