#include "QrCode.h"
#import <CoreImage/CoreImage.h>
#import <Foundation/Foundation.h>

namespace mixchive
{
    juce::Image makeQrCode (const juce::String& text)
    {
        @autoreleasepool
        {
            auto* filter = [CIFilter filterWithName: @"CIQRCodeGenerator"];
            if (filter == nil)
                return {};
            auto utf8 = text.toRawUTF8();
            [filter setValue: [NSData dataWithBytes: utf8 length: strlen (utf8)] forKey: @"inputMessage"];
            [filter setValue: @"M" forKey: @"inputCorrectionLevel"];
            CIImage* out = filter.outputImage;
            if (out == nil)
                return {};

            auto extent = out.extent;   // includes Core Image's own 1-module quiet zone
            auto w = (int) extent.size.width, h = (int) extent.size.height;
            if (w <= 0 || h <= 0)
                return {};

            auto* context = [CIContext contextWithOptions: nil];
            CGImageRef cg = [context createCGImage: out fromRect: extent];
            if (cg == nullptr)
                return {};

            juce::Image img (juce::Image::ARGB, w, h, true);
            {
                juce::Image::BitmapData bits (img, juce::Image::BitmapData::readWrite);
                auto space = CGColorSpaceCreateDeviceGray();
                std::vector<uint8_t> gray ((size_t) (w * h));
                auto ctx = CGBitmapContextCreate (gray.data(), (size_t) w, (size_t) h, 8, (size_t) w, space, kCGImageAlphaNone);
                CGContextDrawImage (ctx, CGRectMake (0, 0, w, h), cg);
                CGContextRelease (ctx);
                CGColorSpaceRelease (space);
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x)
                        bits.setPixelColour (x, y, gray[(size_t) (y * w + x)] < 128 ? juce::Colours::black : juce::Colours::white);
            }
            CGImageRelease (cg);
            return img;
        }
    }
}
