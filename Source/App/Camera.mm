#include "Camera.h"
#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>

// No ARC in this project: what's made with alloc is released by hand.
@interface KordCameraFeed : NSObject <AVCaptureVideoDataOutputSampleBufferDelegate>
{
@public
    std::function<void (CMSampleBufferRef)> onFrame;
}
@end
@implementation KordCameraFeed
- (void) captureOutput: (AVCaptureOutput*) output didOutputSampleBuffer: (CMSampleBufferRef) buffer fromConnection: (AVCaptureConnection*) connection
{
    juce::ignoreUnused (output, connection);
    @autoreleasepool { if (onFrame) onFrame (buffer); }
}
@end

namespace mixchive
{
    using namespace juce;

    static NSURL* urlOf (const File& f)   { return [NSURL fileURLWithPath: [NSString stringWithUTF8String: f.getFullPathName().toRawUTF8()]]; }

    static Image imageFrom (CVPixelBufferRef p)
    {
        if (p == nullptr || CVPixelBufferGetPixelFormatType (p) != kCVPixelFormatType_32BGRA) return {};
        CVPixelBufferLockBaseAddress (p, kCVPixelBufferLock_ReadOnly);
        auto w = (int) CVPixelBufferGetWidth (p), h = (int) CVPixelBufferGetHeight (p);
        auto* src = static_cast<const uint8*> (CVPixelBufferGetBaseAddress (p));
        auto stride = CVPixelBufferGetBytesPerRow (p);
        Image out (Image::ARGB, w, h, false, SoftwareImageType());
        {
            Image::BitmapData bits (out, Image::BitmapData::writeOnly);
            for (int y = 0; y < h; ++y)
            {
                auto* s = reinterpret_cast<const uint32*> (src + stride * (size_t) y);
                auto* d = reinterpret_cast<uint32*> (bits.getLinePointer (y));
                for (int x = 0; x < w; ++x) d[x] = s[x] | 0xff000000u;
            }
        }
        CVPixelBufferUnlockBaseAddress (p, kCVPixelBufferLock_ReadOnly);
        return out;
    }

    //== Writing ==================================================================
    struct MacTakeWriter final : public TakeWriter
    {
        MacTakeWriter (const File& f, int w, int h) : file (f), width (w), height (h) {}
        ~MacTakeWriter() override
        {
            if (writer != nil && ! done) { [writer cancelWriting]; file.deleteFile(); }
            [adaptor release]; [input release]; [writer release];
        }

        bool open()
        {
            @autoreleasepool
            {
                file.deleteFile();
                writer = [[AVAssetWriter alloc] initWithURL: urlOf (file) fileType: AVFileTypeMPEG4 error: nil];
                if (writer == nil) return false;
                NSDictionary* picture = @{ AVVideoCodecKey: AVVideoCodecTypeH264, AVVideoWidthKey: @(width), AVVideoHeightKey: @(height),
                    AVVideoColorPropertiesKey: @{ AVVideoColorPrimariesKey: AVVideoColorPrimaries_ITU_R_709_2,
                                                  AVVideoTransferFunctionKey: AVVideoTransferFunction_ITU_R_709_2,
                                                  AVVideoYCbCrMatrixKey: AVVideoYCbCrMatrix_ITU_R_709_2 },
                    AVVideoCompressionPropertiesKey: @{ AVVideoAverageBitRateKey: @(12000000), AVVideoMaxKeyFrameIntervalKey: @(30) } };
                if (! [writer canApplyOutputSettings: picture forMediaType: AVMediaTypeVideo]) return false;
                input = [[AVAssetWriterInput alloc] initWithMediaType: AVMediaTypeVideo outputSettings: picture];
                input.expectsMediaDataInRealTime = YES;
                adaptor = [[AVAssetWriterInputPixelBufferAdaptor alloc] initWithAssetWriterInput: input sourcePixelBufferAttributes:
                    @{ (id) kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA), (id) kCVPixelBufferWidthKey: @(width), (id) kCVPixelBufferHeightKey: @(height) }];
                [writer addInput: input];
                if (! [writer startWriting]) return false;
                [writer startSessionAtSourceTime: kCMTimeZero];
                return true;
            }
        }

        void add (const Image& img, double time) override
        {
            if (img.getWidth() != width || img.getHeight() != height || done) return;
            if (! footage) footage = Camera::Footage { time, time };
            else if (time <= footage->last) return;
            @autoreleasepool
            {
                // The disk can't keep up: leave this one out, the times of the others stay right.
                if (! input.readyForMoreMediaData || adaptor.pixelBufferPool == nil) { if (written == 0) footage.reset(); return; }
                CVPixelBufferRef p = nullptr;
                if (CVPixelBufferPoolCreatePixelBuffer (nullptr, adaptor.pixelBufferPool, &p) != kCVReturnSuccess) return;
                CVPixelBufferLockBaseAddress (p, 0);
                {
                    const Image::BitmapData bits (img, Image::BitmapData::readOnly);
                    auto* d = static_cast<uint8*> (CVPixelBufferGetBaseAddress (p));
                    for (int y = 0; y < height; ++y) memcpy (d + CVPixelBufferGetBytesPerRow (p) * (size_t) y, bits.getLinePointer (y), (size_t) width * 4);
                }
                CVPixelBufferUnlockBaseAddress (p, 0);
                if ([adaptor appendPixelBuffer: p withPresentationTime: CMTimeMakeWithSeconds (time - footage->first, 90000)]) { footage->last = time; ++written; }
                CVPixelBufferRelease (p);
            }
        }

        std::optional<Camera::Footage> finish() override
        {
            if (written < 2) return {};
            @autoreleasepool
            {
                [input markAsFinished];
                auto ready = dispatch_semaphore_create (0);
                [writer finishWritingWithCompletionHandler: ^{ dispatch_semaphore_signal (ready); }];
                auto late = dispatch_semaphore_wait (ready, dispatch_time (DISPATCH_TIME_NOW, 10 * (int64_t) NSEC_PER_SEC)) != 0;
                done = ! late && writer.status == AVAssetWriterStatusCompleted;
            }
            return done ? footage : std::nullopt;
        }

        File file;
        const int width, height;
        AVAssetWriter* writer = nil;
        AVAssetWriterInput* input = nil;
        AVAssetWriterInputPixelBufferAdaptor* adaptor = nil;
        std::optional<Camera::Footage> footage;
        int written = 0;
        bool done = false;
    };

    std::unique_ptr<TakeWriter> TakeWriter::create (const File& f, int w, int h)
    {
        auto t = std::make_unique<MacTakeWriter> (f, w, h);
        if (! t->open()) return {};
        return t;
    }

    //== Reading ==================================================================
    struct MacTakeReader final : public TakeReader
    {
        ~MacTakeReader() override   { close(); [asset release]; }
        void close()                { [reader cancelReading]; [output release]; [reader release]; output = nil; reader = nil; }

        bool start (double from)
        {
            close();
            current = next = {};
            ended = false;
            JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE ("-Wdeprecated-declarations")
            AVAssetTrack* track = [[asset tracksWithMediaType: AVMediaTypeVideo] firstObject];
            JUCE_END_IGNORE_WARNINGS_GCC_LIKE
            if (track == nil) return false;
            length = CMTimeGetSeconds (track.timeRange.duration);
            reader = [[AVAssetReader alloc] initWithAsset: asset error: nil];
            output = [[AVAssetReaderTrackOutput alloc] initWithTrack: track outputSettings: @{ (id) kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA) }];
            output.alwaysCopiesSampleData = NO;
            if (reader == nil || ! [reader canAddOutput: output]) return false;
            [reader addOutput: output];
            // A little earlier, so there's a picture that already shows at `from`
            reader.timeRange = CMTimeRangeMake (CMTimeMakeWithSeconds (jmax (0.0, from - 0.25), 90000), kCMTimePositiveInfinity);
            return [reader startReading];
        }

        void read()
        {
            next = {};
            while (! ended)
            {
                auto s = [output copyNextSampleBuffer];
                if (s == nullptr) { ended = true; return; }
                auto t = CMTimeGetSeconds (CMSampleBufferGetPresentationTimeStamp (s));
                next.image = imageFrom (CMSampleBufferGetImageBuffer (s));
                next.time = t;
                CFRelease (s);
                if (next.image.isValid()) return;
            }
        }

        Image at (double t) override
        {
            @autoreleasepool
            {
                t = jlimit (0.0, jmax (0.0, length - 0.001), t);
                if (reader == nil || (current.image.isValid() && t < current.time - 0.001) || (current.image.isValid() && t > current.time + 1.5 && ! ended))
                {
                    if (! start (t)) return {};
                    read();
                }
                while (next.image.isValid() && (next.time <= t + 0.0005 || ! current.image.isValid())) { current = next; read(); }
                return current.image;
            }
        }

        struct Picture { Image image; double time = 0; };
        AVURLAsset* asset = nil;
        AVAssetReader* reader = nil;
        AVAssetReaderTrackOutput* output = nil;
        Picture current, next;
        double length = 0;
        bool ended = false;
    };

    std::unique_ptr<TakeReader> TakeReader::open (const File& f)
    {
        if (! f.existsAsFile()) return {};
        @autoreleasepool
        {
            auto r = std::make_unique<MacTakeReader>();
            r->asset = [[AVURLAsset alloc] initWithURL: urlOf (f) options: nil];
            if (! r->start (0)) return {};
            r->read();
            return r;
        }
    }

    //== The camera ===============================================================
    bool Camera::supported()   { return true; }
    double Camera::hostNow()   { return CMTimeGetSeconds (CMClockGetTime (CMClockGetHostTimeClock())); }

    void Camera::askPermission (std::function<void (bool)> answer)
    {
        auto status = [AVCaptureDevice authorizationStatusForMediaType: AVMediaTypeVideo];
        if (status != AVAuthorizationStatusNotDetermined) { answer (status == AVAuthorizationStatusAuthorized); return; }
        [AVCaptureDevice requestAccessForMediaType: AVMediaTypeVideo completionHandler: ^(BOOL yes)
        {
            MessageManager::callAsync ([answer, yes] { answer (yes == YES); });
        }];
    }

    struct MacCamera final : public Camera
    {
        ~MacCamera() override
        {
            @autoreleasepool
            {
                [output setSampleBufferDelegate: nil queue: nullptr];
                if (frames != nullptr) dispatch_sync (frames, ^{});            // the last picture is dealt with
                if (control != nullptr) { AVCaptureSession* s = session; dispatch_sync (control, ^{ [s stopRunning]; }); }
                [output release]; [session release]; [feed release];
                if (frames != nullptr) dispatch_release (frames);
                if (control != nullptr) dispatch_release (control);
            }
        }

        bool open (String& error)
        {
            @autoreleasepool
            {
                // The one built into the laptop first, not an iPhone that happens to be near
                AVCaptureDevice* device = [[[AVCaptureDeviceDiscoverySession discoverySessionWithDeviceTypes: @[ AVCaptureDeviceTypeBuiltInWideAngleCamera ]
                                                mediaType: AVMediaTypeVideo position: AVCaptureDevicePositionUnspecified] devices] firstObject];
                if (device == nil) device = [AVCaptureDevice defaultDeviceWithMediaType: AVMediaTypeVideo];
                if (device == nil) { error = "No camera found."; return false; }
                NSError* err = nil;
                AVCaptureDeviceInput* in = [AVCaptureDeviceInput deviceInputWithDevice: device error: &err];
                session = [[AVCaptureSession alloc] init];
                if (in == nil || ! [session canAddInput: in]) { error = "The camera is busy or can't be used."; return false; }
                [session beginConfiguration];
                [session addInput: in];
                if ([session canSetSessionPreset: AVCaptureSessionPreset1280x720]) session.sessionPreset = AVCaptureSessionPreset1280x720;
                output = [[AVCaptureVideoDataOutput alloc] init];
                output.videoSettings = @{ (id) kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA) };
                output.alwaysDiscardsLateVideoFrames = YES;
                frames = dispatch_queue_create ("KORD camera", DISPATCH_QUEUE_SERIAL);
                control = dispatch_queue_create ("KORD camera on/off", DISPATCH_QUEUE_SERIAL);
                feed = [[KordCameraFeed alloc] init];
                feed->onFrame = [this] (CMSampleBufferRef s) { arrived (s); };
                [output setSampleBufferDelegate: feed queue: frames];
                if (! [session canAddOutput: output]) { [session commitConfiguration]; error = "The camera can't be used."; return false; }
                [session addOutput: output];
                [session commitConfiguration];
                AVCaptureSession* s = session;
                dispatch_async (control, ^{ [s startRunning]; });   // takes a second: not on the window's thread
                return true;
            }
        }

        void arrived (CMSampleBufferRef s)
        {
            auto img = imageFrom (CMSampleBufferGetImageBuffer (s));
            if (! img.isValid()) return;
            auto t = CMSampleBufferGetPresentationTimeStamp (s);
            JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE ("-Wdeprecated-declarations")
            if (auto clock = session.masterClock) t = CMSyncConvertTime (t, clock, CMClockGetHostTimeClock());
            JUCE_END_IGNORE_WARNINGS_GCC_LIKE
            const ScopedLock sl (lock);
            newest = img;
            ++number;
            if (takeFile != File() && writer == nullptr) { writer = TakeWriter::create (takeFile, img.getWidth(), img.getHeight()); takeFile = File(); }
            if (writer != nullptr) writer->add (img, CMTimeGetSeconds (t));
        }

        Image latest (int& count) override          { const ScopedLock sl (lock); count = number; return newest; }
        void startTake (const File& f) override     { const ScopedLock sl (lock); writer.reset(); takeFile = f; }
        std::optional<Footage> finishTake() override
        {
            std::unique_ptr<TakeWriter> w;
            { const ScopedLock sl (lock); w = std::move (writer); takeFile = File(); }
            return w != nullptr ? w->finish() : std::nullopt;
        }

        AVCaptureSession* session = nil;
        AVCaptureVideoDataOutput* output = nil;
        KordCameraFeed* feed = nil;
        dispatch_queue_t frames = nullptr, control = nullptr;
        CriticalSection lock;
        Image newest;
        int number = 0;
        File takeFile;
        std::unique_ptr<TakeWriter> writer;
    };

    std::unique_ptr<Camera> Camera::open (String& error)
    {
        auto c = std::make_unique<MacCamera>();
        if (! c->open (error)) return {};
        return c;
    }
}
