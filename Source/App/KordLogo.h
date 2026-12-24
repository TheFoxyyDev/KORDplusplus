#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "KordAssets.h"

namespace mixchive
{
    // The KORD wordmark (Resources/KORD-icon.png), cropped to its visible pixels. Made once.
    inline juce::Image kordWordmark()
    {
        static juce::Image cached = []
        {
            auto img = juce::ImageCache::getFromMemory (KordAssets::KORDicon_png, KordAssets::KORDicon_pngSize);
            if (! img.isValid()) return juce::Image();
            juce::Rectangle<int> box;
            {
                juce::Image::BitmapData bits (img, juce::Image::BitmapData::readOnly);
                for (int y = 0; y < img.getHeight(); ++y)
                    for (int x = 0; x < img.getWidth(); ++x)
                        if (bits.getPixelColour (x, y).getAlpha() > 8)
                            box = box.isEmpty() ? juce::Rectangle<int> (x, y, 1, 1) : box.getUnion ({ x, y, 1, 1 });
            }
            return box.isEmpty() ? img : img.getClippedImage (box).createCopy();
        }();
        return cached;
    }
}
