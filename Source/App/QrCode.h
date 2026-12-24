#pragma once

#include <juce_graphics/juce_graphics.h>
#include <vector>

namespace mixchive
{
    // A QR code for a link, made by macOS (Core Image), one pixel per module with no border.
    // Draw it scaled up with low-quality resampling so the modules stay sharp. Empty on failure.
    juce::Image makeQrCode (const juce::String& text);

    // The portable encoder behind makeQrCode on Windows (byte mode, level M, up to 213 bytes).
    namespace qr
    {
        std::vector<std::vector<bool>> encode (const juce::String& text);   // [y][x], true = dark; empty if too long
        juce::Image toImage (const std::vector<std::vector<bool>>&);        // 1 pixel per module, 1-module border
    }
}
