#pragma once

#include <juce_core/juce_core.h>
#include <cmath>
#include <complex>

// RBJ-cookbook biquads in transposed direct form II, shared by the EQ, filters and detectors.
namespace kord::dsp
{
    struct Coeffs
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;

        // Magnitude in dB at hz, for drawing response curves.
        double magnitudeDb (double hz, double sr) const
        {
            auto w = juce::MathConstants<double>::twoPi * hz / sr;
            std::complex<double> z1 = std::polar (1.0, -w), z2 = std::polar (1.0, -2.0 * w);
            auto h = (b0 + b1 * z1 + b2 * z2) / (1.0 + a1 * z1 + a2 * z2);
            return 20.0 * std::log10 (std::max (1.0e-12, std::abs (h)));
        }
    };

    enum class Shape { lowCut, lowShelf, bell, notch, highShelf, highCut, bandPass, allPass };

    inline Coeffs make (Shape s, double hz, double gainDb, double q, double sr)
    {
        hz = juce::jlimit (5.0, sr * 0.49, hz);
        q = juce::jmax (0.025, q);
        auto w0 = juce::MathConstants<double>::twoPi * hz / sr;
        auto cw = std::cos (w0), sw = std::sin (w0);
        auto A = std::pow (10.0, gainDb / 40.0);
        auto alpha = sw / (2.0 * q);
        double b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;

        switch (s)
        {
            case Shape::lowCut:    b0 = (1 + cw) / 2; b1 = -(1 + cw); b2 = (1 + cw) / 2; a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha; break;
            case Shape::highCut:   b0 = (1 - cw) / 2; b1 = 1 - cw;    b2 = (1 - cw) / 2; a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha; break;
            case Shape::bandPass:  b0 = alpha;        b1 = 0;         b2 = -alpha;       a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha; break;
            case Shape::notch:     b0 = 1;            b1 = -2 * cw;   b2 = 1;            a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha; break;
            case Shape::allPass:   b0 = 1 - alpha;    b1 = -2 * cw;   b2 = 1 + alpha;    a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha; break;
            case Shape::bell:
                b0 = 1 + alpha * A; b1 = -2 * cw; b2 = 1 - alpha * A;
                a0 = 1 + alpha / A; a1 = -2 * cw; a2 = 1 - alpha / A;
                break;
            case Shape::lowShelf:
            {
                auto sq = 2.0 * std::sqrt (A) * alpha;
                b0 = A * ((A + 1) - (A - 1) * cw + sq); b1 = 2 * A * ((A - 1) - (A + 1) * cw); b2 = A * ((A + 1) - (A - 1) * cw - sq);
                a0 = (A + 1) + (A - 1) * cw + sq;       a1 = -2 * ((A - 1) + (A + 1) * cw);    a2 = (A + 1) + (A - 1) * cw - sq;
                break;
            }
            case Shape::highShelf:
            {
                auto sq = 2.0 * std::sqrt (A) * alpha;
                b0 = A * ((A + 1) + (A - 1) * cw + sq); b1 = -2 * A * ((A - 1) + (A + 1) * cw); b2 = A * ((A + 1) + (A - 1) * cw - sq);
                a0 = (A + 1) - (A - 1) * cw + sq;       a1 = 2 * ((A - 1) - (A + 1) * cw);      a2 = (A + 1) - (A - 1) * cw - sq;
                break;
            }
        }
        return { b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0 };
    }

    // Butterworth stage Qs for steep cuts: order 2 (12 dB/oct), 4 (24) and 8 (48).
    inline double butterworthQ (int stages, int index)
    {
        static const double q4[] = { 0.54119610, 1.30656296 };
        static const double q8[] = { 0.50979558, 0.60134489, 0.89997622, 2.56291545 };
        if (stages == 2) return q4[juce::jlimit (0, 1, index)];
        if (stages == 4) return q8[juce::jlimit (0, 3, index)];
        return 0.70710678;
    }

    struct Biquad
    {
        Coeffs c;
        double z1 = 0, z2 = 0;
        void reset() noexcept   { z1 = z2 = 0; }
        inline float process (float xf) noexcept
        {
            double x = xf;
            double y = c.b0 * x + z1;
            z1 = c.b1 * x - c.a1 * y + z2;
            z2 = c.b2 * x - c.a2 * y;
            return (float) y;
        }
    };

    // One-pole envelope follower in the linear domain, attack/release in ms.
    struct Envelope
    {
        double att = 0, rel = 0, env = 0;
        void setup (double sr, double attackMs, double releaseMs)
        {
            att = std::exp (-1.0 / (juce::jmax (0.01, attackMs) * 0.001 * sr));
            rel = std::exp (-1.0 / (juce::jmax (0.01, releaseMs) * 0.001 * sr));
        }
        inline double process (double x) noexcept
        {
            x = std::abs (x);
            env = x > env ? att * env + (1 - att) * x : rel * env + (1 - rel) * x;
            return env;
        }
    };
}
