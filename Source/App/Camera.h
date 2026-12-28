#pragma once

#include <juce_events/juce_events.h>
#include <juce_graphics/juce_graphics.h>

namespace mixchive
{
    // The laptop's camera, for Capture. macOS only for now: elsewhere supported() is false.
    // Times are seconds on the computer's own clock (hostNow), so a take can be lined up with the song.
    class Camera
    {
    public:
        struct Footage { double first = 0, last = 0; };   // when its first and last pictures were taken

        static bool supported();
        static double hostNow();
        // Shows macOS's question the first time. Answers on the message thread.
        static void askPermission (std::function<void (bool)>);
        // Null (and why, in error) without a camera. The light goes on now, and off when it's deleted.
        static std::unique_ptr<Camera> open (juce::String& error);

        virtual ~Camera() = default;
        virtual juce::Image latest (int& count) = 0;      // count goes up with every new picture
        virtual void startTake (const juce::File& mp4) = 0;
        virtual std::optional<Footage> finishTake() = 0;  // nothing if no picture came in
    };

    // Writes pictures at the times they were taken.
    class TakeWriter
    {
    public:
        static std::unique_ptr<TakeWriter> create (const juce::File& mp4, int width, int height);
        virtual ~TakeWriter() = default;
        virtual void add (const juce::Image&, double time) = 0;
        virtual std::optional<Camera::Footage> finish() = 0;
    };

    // Reads a take's pictures. Quick when the times go up; use one from a single thread at a time.
    class TakeReader
    {
    public:
        static std::unique_ptr<TakeReader> open (const juce::File& mp4);
        virtual ~TakeReader() = default;
        virtual juce::Image at (double seconds) = 0;      // from the start of the file; the first or last picture outside it
    };

   #if ! JUCE_MAC
    inline bool Camera::supported()   { return false; }
    inline double Camera::hostNow()   { return juce::Time::getMillisecondCounterHiRes() * 0.001; }
    inline void Camera::askPermission (std::function<void (bool)> f)   { f (false); }
    inline std::unique_ptr<Camera> Camera::open (juce::String& e)      { e = "Filming works on a Mac only, for now."; return {}; }
    inline std::unique_ptr<TakeWriter> TakeWriter::create (const juce::File&, int, int)   { return {}; }
    inline std::unique_ptr<TakeReader> TakeReader::open (const juce::File&)               { return {}; }
   #endif
}
