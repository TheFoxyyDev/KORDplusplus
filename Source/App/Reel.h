#pragma once

#include "Camera.h"
#include "SessionController.h"
#include "Theme.h"

namespace mixchive
{
    struct AppContext;

    // A vertical video (1080 x 1920, for Instagram reels, TikTok and Shorts) of the playlist playing a part
    // of the song. KORD draws every frame itself, so nothing stutters and the sound is the real mix.
    namespace reel
    {
        constexpr int width = 1080, height = 1920;
        constexpr float headsWidth = 196.0f;     // the track list, when KORD fills the picture

        using Peaks = std::vector<float>;   // the loudest sample of every 1/100 s of a file
        constexpr double peaksPerSecond = 100.0;

        struct Clip
        {
            double start = 0, end = 0;               // in the song
            double offset = 0, speed = 1;            // into the file, and file seconds per song second
            double fadeIn = 0, fadeOut = 0;
            float gain = 1;
            juce::File file;
            std::shared_ptr<const Peaks> peaks;      // null until read

            float levelAt (double songTime) const;
        };

        struct Lane
        {
            juce::String name;
            juce::Colour colour;
            float gain = 1;                          // the fader: how much it counts in the level
            float zoom = 1;                          // makes a quiet recording's waveform easy to see
            std::vector<Clip> clips;
            juce::uint64 id = 0;                     // the track it came from
        };

        // Everything a frame needs, copied out of the session, so a video can be drawn on another thread
        // while you go on working.
        struct Song
        {
            std::vector<Lane> lanes;                 // only what you hear (no muted tracks or clips)
            double length = 0, bpm = 120;
            juce::String name, key;
            std::vector<double> bars, beats;         // where they start
            std::vector<std::pair<double, juce::String>> lyrics;   // pinned lines, by time

            juce::String positionAt (double t) const;   // "17.3"
            juce::String lyricAt (double t) const;
            float levelAt (double t) const;             // a guess from the clips; the video uses the real mix
        };
        Song songFrom (SessionController&);
        void fitWaves (Song&);                       // once the peaks are read
        std::shared_ptr<const Peaks> readPeaks (const juce::File&);

        struct Palette
        {
            juce::Colour bg, panel, raised, line, text, dim, accent, good, warn, playhead;
            static Palette fromTheme();
        };

        enum class CameraPlace { off, onTop, beside };

        // Something you filmed. Its first picture belongs at `anchor` in the song.
        struct Take
        {
            juce::File file;
            double anchor = 0, length = 0;
        };

        struct Options
        {
            double start = 0, end = 30;
            bool follow = true;                      // the playlist scrolls; else the whole part stands still
            double barsInView = 4;                   // when it scrolls
            bool header = true, lyrics = true, wave = true, names = true, logo = true, fadeOut = false;
            bool tint = false;                       // a glow of the theme's colour behind everything; else plain
            bool full = true;                       // only the playlist, filling the whole picture
            CameraPlace camera = CameraPlace::off;
            float camX = 0.78f, camY = 0.39f, camSize = 400.0f;   // on top: its middle (0..1 of the picture) and width
            bool camBelow = false;                   // beside: under the playlist instead of above it
            bool mirror = true;
            double sync = 0;                         // seconds the camera is moved later
            std::set<juce::uint64> hidden;           // cropped out: these tracks are heard but not shown
            juce::String title, artist;
            int fps = 30;
            double seconds() const   { return end - start; }
        };

        struct Scene
        {
            std::shared_ptr<const Song> song;
            Options options;
            Palette colours;
            juce::Image logo;
            juce::Typeface::Ptr counterFace;
            Take take;                               // what the camera part shows, unless it's off
            Peaks mix;                               // the real mix's level, 1/100 s from the start of the part

            std::vector<const Lane*> lanes() const;  // those with something to show in this part, without the cropped ones
            bool cropped() const;                    // does the crop leave out anything in this part?
            float levelAt (double t) const;
        };
        juce::Rectangle<float> cameraOnTop (const Options&);   // in the video's own size, always all in view
        juce::Rectangle<float> laneInFull (const Scene&, int lane);   // full screen, without a camera beside it
        Scene makeScene (std::shared_ptr<const Song>, const Options&);
        void draw (juce::Graphics&, const Scene&, double songTime, const juce::Image& camera = {});   // in a 1080 x 1920 space

        // The mix at 48 kHz stereo, with a tiny fade at both ends (or a 1 s fade-out).
        bool loadSound (const juce::File& wav, double seconds, bool fadeOut, juce::AudioBuffer<float>& out);
        // Draws and writes the whole video. progress: 0..1, return false to stop.
        bool write (Scene, const juce::File& mixWav, const juce::File& mp4, std::function<bool (float)> progress, juce::String& error);
    }

    void showReel (AppContext&);
    void closeReel();
    // Diagnostics and tests: the window as an image, at a moment in the part.
    juce::Image renderReelWindow (AppContext&, const reel::Options&, const reel::Take& = {}, bool cropping = false);
    reel::Options dragInReelPreview (AppContext&, const reel::Options&, juce::Point<float> from, juce::Point<float> to, bool crop = false);   // in the video's size
    juce::File makeReelNow (AppContext&, const reel::Options&, const reel::Take& = {});   // presses "Make the video" and waits for it
}
