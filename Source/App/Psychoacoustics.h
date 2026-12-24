#pragma once

#include "Common.h"

namespace mixchive::psycho
{
    // How a sound is perceived over time, measured frame by frame (about 21 ms apart).
    // These are well-known approximations, not a lab model of hearing:
    //   loudness      K-weighted level over 400 ms (like LUFS momentary), in dB
    //   sharpness     how hard the attacks are: rise of the spectrum between frames (spectral flux), 0..1
    //   brightness    spectral centroid, in Hz
    //   density       how much of the spectrum is busy: share of 1/3-octave bands within 20 dB of the loudest, 0..1
    //   distance      apparent distance: little top end and soft attacks sound further away, 0 (close) .. 1 (far)
    //   width         stereo spaciousness: 1 - left/right correlation, 0 (mono) .. 1 (wide)
    //   prominence    vocal prominence: share of energy in the voice's range (300 Hz-4 kHz, weighted to 1-4 kHz), 0..1
    //   harshness     2-5 kHz against 200 Hz-2 kHz, in dB (higher = harsher)
    enum Metric { loudness, sharpness, brightness, density, distance, width, prominence, harshness, numMetrics };

    const char* metricName (Metric);
    const char* metricHelp (Metric);

    struct Analysis
    {
        double sampleRate = 48000.0;
        int hop = 1024;
        double secondsPerFrame() const { return hop / sampleRate; }
        std::vector<std::array<float, numMetrics>> frames;
        std::vector<float> peak;   // per frame, 0..1, for the waveform
        float harshThreshold = 0;  // above this the sound is harsher than usual for this clip (35th percentile + 4 dB)
        double seconds() const { return (double) frames.size() * secondsPerFrame(); }
    };

    // Stereo or mono buffer in, analysis out. `shouldStop` lets a background job give up early.
    Analysis analyse (const juce::AudioBuffer<float>&, double sampleRate, std::function<bool()> shouldStop = {});

    // Reads `length` seconds of `file` from `offset` (seconds) and analyses it.
    std::optional<Analysis> analyseFile (const juce::File&, double offset, double length, std::function<bool()> shouldStop = {});
}
