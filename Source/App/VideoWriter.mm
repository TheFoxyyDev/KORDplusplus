#include "VideoWriter.h"
#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>

namespace mixchive
{
    using namespace juce;

    static String messageOf (NSError* e)   { return e != nil ? String::fromUTF8 ([[e localizedDescription] UTF8String]) : String ("Unknown error"); }

    class MacVideoWriter final : public VideoWriter
    {
    public:
        explicit MacVideoWriter (const Settings& s) : settings (s) {}

        ~MacVideoWriter() override
        {
            @autoreleasepool
            {
                if (writer != nil && ! finished)
                {
                    [writer cancelWriting];
                    settings.file.deleteFile();
                }
                [adaptor release]; [video release]; [sound release]; [writer release];
                if (soundFormat != nullptr) CFRelease (soundFormat);
            }
        }

        bool open()
        {
            @autoreleasepool
            {
                settings.file.deleteFile();
                NSError* err = nil;
                writer = [[AVAssetWriter alloc] initWithURL: [NSURL fileURLWithPath: [NSString stringWithUTF8String: settings.file.getFullPathName().toRawUTF8()]]
                                                   fileType: AVFileTypeMPEG4 error: &err];
                if (writer == nil) { error = messageOf (err); return false; }
                writer.shouldOptimizeForNetworkUse = YES;

                NSDictionary* picture = @{
                    AVVideoCodecKey: AVVideoCodecTypeH264,
                    AVVideoWidthKey: @(settings.width),
                    AVVideoHeightKey: @(settings.height),
                    AVVideoColorPropertiesKey: @{ AVVideoColorPrimariesKey: AVVideoColorPrimaries_ITU_R_709_2,
                                                  AVVideoTransferFunctionKey: AVVideoTransferFunction_ITU_R_709_2,
                                                  AVVideoYCbCrMatrixKey: AVVideoYCbCrMatrix_ITU_R_709_2 },
                    AVVideoCompressionPropertiesKey: @{ AVVideoAverageBitRateKey: @(settings.bitrate),
                                                        AVVideoMaxKeyFrameIntervalKey: @(settings.fps * 2),
                                                        AVVideoExpectedSourceFrameRateKey: @(settings.fps),
                                                        AVVideoProfileLevelKey: AVVideoProfileLevelH264HighAutoLevel } };
                if (! [writer canApplyOutputSettings: picture forMediaType: AVMediaTypeVideo]) { error = "This Mac can't encode this video size."; return false; }
                video = [[AVAssetWriterInput alloc] initWithMediaType: AVMediaTypeVideo outputSettings: picture];
                video.expectsMediaDataInRealTime = NO;
                adaptor = [[AVAssetWriterInputPixelBufferAdaptor alloc] initWithAssetWriterInput: video sourcePixelBufferAttributes:
                    @{ (id) kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA),
                       (id) kCVPixelBufferWidthKey: @(settings.width),
                       (id) kCVPixelBufferHeightKey: @(settings.height) }];
                [writer addInput: video];

                if (settings.audio != nullptr && settings.audio->getNumSamples() > 0)
                {
                    sound = [[AVAssetWriterInput alloc] initWithMediaType: AVMediaTypeAudio outputSettings:
                        @{ AVFormatIDKey: @(kAudioFormatMPEG4AAC), AVSampleRateKey: @(audioRate), AVNumberOfChannelsKey: @2, AVEncoderBitRateKey: @256000 }];
                    sound.expectsMediaDataInRealTime = NO;
                    [writer addInput: sound];

                    AudioStreamBasicDescription d {};
                    d.mSampleRate = audioRate;
                    d.mFormatID = kAudioFormatLinearPCM;
                    d.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
                    d.mChannelsPerFrame = 2; d.mBitsPerChannel = 32; d.mFramesPerPacket = 1;
                    d.mBytesPerFrame = d.mBytesPerPacket = 8;
                    if (CMAudioFormatDescriptionCreate (kCFAllocatorDefault, &d, 0, nullptr, 0, nullptr, nullptr, &soundFormat) != noErr)
                        { error = "Couldn't set up the sound."; return false; }
                }
                if (! [writer startWriting]) { error = messageOf (writer.error); return false; }
                [writer startSessionAtSourceTime: kCMTimeZero];
                return true;
            }
        }

        bool addFrame (const Image& img) override
        {
            @autoreleasepool
            {
                if (! waitUntilReady (video)) return false;
                CVPixelBufferRef buffer = nullptr;
                if (adaptor.pixelBufferPool == nil || CVPixelBufferPoolCreatePixelBuffer (nullptr, adaptor.pixelBufferPool, &buffer) != kCVReturnSuccess)
                    { error = writer.error != nil ? messageOf (writer.error) : String ("Out of memory."); return false; }
                CVBufferSetAttachment (buffer, kCVImageBufferColorPrimariesKey, kCVImageBufferColorPrimaries_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
                CVBufferSetAttachment (buffer, kCVImageBufferTransferFunctionKey, kCVImageBufferTransferFunction_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
                CVBufferSetAttachment (buffer, kCVImageBufferYCbCrMatrixKey, kCVImageBufferYCbCrMatrix_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
                CVPixelBufferLockBaseAddress (buffer, 0);
                {
                    const Image::BitmapData bits (img, Image::BitmapData::readOnly);
                    auto* out = (uint8*) CVPixelBufferGetBaseAddress (buffer);
                    auto stride = CVPixelBufferGetBytesPerRow (buffer);
                    for (int y = 0; y < settings.height; ++y)
                        memcpy (out + (size_t) y * stride, bits.getLinePointer (y), (size_t) settings.width * 4);
                }
                CVPixelBufferUnlockBaseAddress (buffer, 0);
                auto ok = [adaptor appendPixelBuffer: buffer withPresentationTime: CMTimeMake (frames, settings.fps)];
                CVPixelBufferRelease (buffer);
                if (! ok) { error = messageOf (writer.error); return false; }
                ++frames;
                return true;
            }
        }

        bool finish() override
        {
            @autoreleasepool
            {
                [video markAsFinished];
                while (sound != nil && ! soundDone)
                    if (! waitUntilReady (sound) || ! pumpSound (std::numeric_limits<double>::max()))
                        return false;
                [writer endSessionAtSourceTime: CMTimeMake (frames, settings.fps)];
                auto done = dispatch_semaphore_create (0);
                [writer finishWritingWithCompletionHandler: ^{ dispatch_semaphore_signal (done); }];
                dispatch_semaphore_wait (done, DISPATCH_TIME_FOREVER);
                dispatch_release (done);
                finished = writer.status == AVAssetWriterStatusCompleted;
                if (! finished) error = messageOf (writer.error);
                return finished;
            }
        }

    private:
        // Sound runs a bit ahead of the picture; the file needs both side by side.
        bool pumpSound (double untilSeconds)
        {
            constexpr int chunk = 4096;
            if (sound == nil || soundDone) return true;
            auto& a = *settings.audio;
            while ( soundPos < a.getNumSamples() && soundPos / audioRate < untilSeconds && sound.readyForMoreMediaData)
            {
                auto n = jmin (chunk, a.getNumSamples() - soundPos);
                CMBlockBufferRef block = nullptr;
                auto bytes = (size_t) n * 8;
                if (CMBlockBufferCreateWithMemoryBlock (nullptr, nullptr, bytes, nullptr, nullptr, 0, bytes, kCMBlockBufferAssureMemoryNowFlag, &block) != noErr) { error = "Out of memory."; return false; }
                HeapBlock<float> data (n * 2);
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < n; ++i)
                        data[i * 2 + c] = jlimit (-1.0f, 1.0f, a.getSample (jmin (c, a.getNumChannels() - 1), soundPos + i));
                CMBlockBufferReplaceDataBytes (data, block, 0, bytes);
                CMSampleBufferRef sample = nullptr;
                CMAudioSampleBufferCreateReadyWithPacketDescriptions (nullptr, block, soundFormat, n, CMTimeMake (soundPos, (int) audioRate), nullptr, &sample);
                CFRelease (block);
                auto ok = sample != nullptr && [sound appendSampleBuffer: sample];
                if (sample != nullptr) CFRelease (sample);
                if (! ok) { error = messageOf (writer.error); return false; }
                soundPos += n;
            }
            // Say so the moment it's all in, or the encoder holds the last pictures back, waiting for more sound.
            if (sound != nil && ! soundDone && soundPos >= a.getNumSamples()) { [sound markAsFinished]; soundDone = true; }
            return true;
        }

        bool waitUntilReady (AVAssetWriterInput* input)
        {
            for (int i = 0; i < 15000; ++i)   // 30 s: something's wrong
            {
                if (writer.status != AVAssetWriterStatusWriting) { error = messageOf (writer.error); return false; }
                if (input != sound && ! pumpSound ((double) frames / settings.fps + 1.0)) return false;
                if (input.readyForMoreMediaData) return true;
                Thread::sleep (2);
            }
            error = "The video encoder stopped answering.";
            return false;
        }

        Settings settings;
        AVAssetWriter* writer = nil;
        AVAssetWriterInput* video = nil;
        AVAssetWriterInput* sound = nil;
        AVAssetWriterInputPixelBufferAdaptor* adaptor = nil;
        CMAudioFormatDescriptionRef soundFormat = nullptr;
        int64 frames = 0;
        int soundPos = 0;
        bool soundDone = false, finished = false;
    };

    std::unique_ptr<VideoWriter> VideoWriter::create (const Settings& s, String& error)
    {
        auto w = std::make_unique<MacVideoWriter> (s);
        if (w->open()) return w;
        error = w->error;
        return {};
    }

    VideoInfo readVideoInfo (const File& f, double frameAt)
    {
        VideoInfo info;
        @autoreleasepool
        {
            AVURLAsset* asset = [AVURLAsset URLAssetWithURL: [NSURL fileURLWithPath: [NSString stringWithUTF8String: f.getFullPathName().toRawUTF8()]] options: nil];
            JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE ("-Wdeprecated-declarations")
            for (AVAssetTrack* t in [asset tracksWithMediaType: AVMediaTypeVideo])
            {
                info.width = roundToInt (t.naturalSize.width); info.height = roundToInt (t.naturalSize.height);
                info.fps = t.nominalFrameRate; info.seconds = CMTimeGetSeconds (t.timeRange.duration);
            }
            for (AVAssetTrack* t in [asset tracksWithMediaType: AVMediaTypeAudio])
                info.audioSeconds = CMTimeGetSeconds (t.timeRange.duration);
            if (info.width <= 0) return info;
            AVAssetImageGenerator* gen = [AVAssetImageGenerator assetImageGeneratorWithAsset: asset];
            gen.requestedTimeToleranceBefore = kCMTimeZero; gen.requestedTimeToleranceAfter = kCMTimeZero;
            CGImageRef cg = [gen copyCGImageAtTime: CMTimeMakeWithSeconds (frameAt, 600) actualTime: nullptr error: nil];
            JUCE_END_IGNORE_WARNINGS_GCC_LIKE
            if (cg != nullptr)
            {
                info.frame = Image (Image::ARGB, info.width, info.height, true, SoftwareImageType());
                Image::BitmapData bits (info.frame, Image::BitmapData::readWrite);
                auto space = CGColorSpaceRetain (CGImageGetColorSpace (cg));   // its own: the values as they are in the file
                if (space == nullptr || CGColorSpaceGetModel (space) != kCGColorSpaceModelRGB) { CGColorSpaceRelease (space); space = CGColorSpaceCreateDeviceRGB(); }
                auto ctx = CGBitmapContextCreate (bits.data, (size_t) info.width, (size_t) info.height, 8, (size_t) bits.lineStride, space,
                                                  (uint32_t) kCGImageAlphaPremultipliedFirst | (uint32_t) kCGBitmapByteOrder32Little);
                CGContextDrawImage (ctx, CGRectMake (0, 0, info.width, info.height), cg);
                CGContextRelease (ctx); CGColorSpaceRelease (space); CGImageRelease (cg);
            }
        }
        return info;
    }
}
