#include "Reel.h"
#include "KordLogo.h"
#include "VideoWriter.h"

namespace mixchive::reel
{
    using namespace juce;

    //== The song ==================================================================
    std::shared_ptr<const Peaks> readPeaks (const File& f)
    {
        AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> r (fm.createReaderFor (f));
        auto out = std::make_shared<Peaks>();
        if (r == nullptr || r->sampleRate <= 0) return out;
        constexpr int block = 1 << 16;
        AudioBuffer<float> b ((int) jlimit (1u, 2u, r->numChannels), block);
        out->resize ((size_t) ((double) r->lengthInSamples / r->sampleRate * peaksPerSecond) + 1, 0.0f);
        for (int64 at = 0; at < r->lengthInSamples; at += block)
        {
            auto n = (int) jmin ((int64) block, r->lengthInSamples - at);
            r->read (&b, 0, n, at, true, true);
            for (int c = 0; c < b.getNumChannels(); ++c)
            {
                auto* s = b.getReadPointer (c);
                for (int i = 0; i < n; ++i)
                {
                    auto& p = (*out)[jmin (out->size() - 1, (size_t) ((double) (at + i) / r->sampleRate * peaksPerSecond))];
                    p = jmax (p, std::abs (s[i]));
                }
            }
        }
        return out;
    }

    static float peakBetween (const Peaks& p, double fromSeconds, double toSeconds)
    {
        auto a = (int) std::floor (fromSeconds * peaksPerSecond), b = jmax (a + 1, (int) std::ceil (toSeconds * peaksPerSecond));
        float v = 0;
        for (int i = jmax (0, a); i < jmin (b, (int) p.size()); ++i) v = jmax (v, p[(size_t) i]);
        return v;
    }

    static float fadeGain (const Clip& c, double t)
    {
        auto g = 1.0;
        if (c.fadeIn > 0)  g = jmin (g, (t - c.start) / c.fadeIn);
        if (c.fadeOut > 0) g = jmin (g, (c.end - t) / c.fadeOut);
        return (float) jlimit (0.0, 1.0, g);
    }

    float Clip::levelAt (double t) const
    {
        if (t < start || t >= end || peaks == nullptr) return 0;
        auto at = offset + (t - start) * speed;
        return peakBetween (*peaks, at - 0.01, at + 0.03) * gain * fadeGain (*this, t);
    }

    String Song::positionAt (double t) const
    {
        auto bar = std::upper_bound (bars.begin(), bars.end(), t + 1.0e-4);
        if (bar == bars.begin()) return "1.1";
        --bar;
        auto first = std::lower_bound (beats.begin(), beats.end(), *bar - 1.0e-4);
        auto beat = std::upper_bound (beats.begin(), beats.end(), t + 1.0e-4);
        return String ((int) (bar - bars.begin()) + 1) + "." + String (jmax (1, (int) (beat - first)));
    }

    String Song::lyricAt (double t) const
    {
        String s;
        for (auto& [at, line] : lyrics) { if (at > t + 1.0e-4) break; s = t - at < 12.0 ? line : String(); }
        return s;
    }

    float Song::levelAt (double t) const
    {
        float sum = 0;
        for (auto& l : lanes)
            for (auto& c : l.clips)
                if (auto v = c.levelAt (t) * l.gain; v > 0) sum += v * v;
        return jmin (1.0f, std::sqrt (sum));
    }

    Song songFrom (SessionController& s)
    {
        Song song;
        auto& edit = s.getEdit();
        song.name = s.isUntitled() ? String() : s.getFile().getFileNameWithoutExtension();
        song.key = s.getKeyName();
        song.bpm = s.getBpm();
        song.length = s.songEnd();

        auto tracks = s.getTracks();
        auto anySolo = false;
        for (auto* t : tracks) anySolo = anySolo || t->isSolo (true);
        for (auto* t : tracks)
        {
            if (s.isReturn (*t) || t->isMuted (true) || (anySolo && ! t->isSolo (true) && ! t->isSoloIsolate (true))) continue;
            Lane lane { t->getName(), t->getColour(), 1.0f, {} };
            if (lane.colour.isTransparent()) lane.colour = theme::accent;
            if (auto* v = s.volumeFor (t)) lane.gain = Decibels::decibelsToGain (v->getVolumeDb());
            for (auto* c : t->getClips())
            {
                if (c->isMuted()) continue;
                auto pos = c->getPosition();
                Clip clip;
                clip.start = pos.getStart().inSeconds();
                clip.end = pos.getEnd().inSeconds();
                if (auto* a = dynamic_cast<te::AudioClipBase*> (c))
                {
                    clip.file = a->getAudioFile().getFile();
                    if (auto* w = dynamic_cast<te::WaveAudioClip*> (c)) clip.file = w->getOriginalFile();
                    auto original = SessionController::clipOriginalBpm (*c);
                    clip.speed = SessionController::clipFollowsTempo (*c) && original > 20 ? song.bpm / original : a->getSpeedRatio();
                    clip.offset = pos.getOffset().inSeconds() * clip.speed;
                    clip.gain = Decibels::decibelsToGain (a->getGainDB());
                    clip.fadeIn = a->getFadeIn().inSeconds();
                    clip.fadeOut = a->getFadeOut().inSeconds();
                }
                lane.clips.push_back (std::move (clip));
            }
            if (lane.clips.empty()) continue;
            lane.id = t->itemID.getRawID();
            std::sort (lane.clips.begin(), lane.clips.end(), [] (auto& a, auto& b) { return a.start < b.start; });
            song.lanes.push_back (std::move (lane));
        }

        auto& ts = edit.tempoSequence;
        auto end = song.length + 60.0;
        for (int bar = 0; bar < 5000; ++bar)
        {
            auto at = ts.toTime (te::tempo::BarsAndBeats { bar, {} }).inSeconds();
            if (at > end) break;
            song.bars.push_back (at);
        }
        for (int beat = 0; beat < 20000; ++beat)
        {
            auto at = ts.toTime (te::BeatPosition::fromBeats ((double) beat)).inSeconds();
            if (at > end) break;
            song.beats.push_back (at);
        }

        auto lines = s.getLyricLines();
        auto pins = s.getLyricPins();
        for (int i = 0; i < jmin (lines.size(), (int) pins.size()); ++i)
            if (pins[(size_t) i] >= 0 && lines[i].trim().isNotEmpty()) song.lyrics.push_back ({ pins[(size_t) i], lines[i].trim() });
        std::sort (song.lyrics.begin(), song.lyrics.end());
        return song;
    }

    void fitWaves (Song& song)
    {
        for (auto& l : song.lanes)
        {
            float loudest = 0;
            for (auto& c : l.clips)
                if (c.peaks != nullptr) loudest = jmax (loudest, c.gain * peakBetween (*c.peaks, c.offset, c.offset + (c.end - c.start) * c.speed));
            l.zoom = loudest > 0.001f ? jlimit (0.5f, 6.0f, 0.94f / loudest) : 1.0f;
        }
    }

    //== The picture ===============================================================
    Palette Palette::fromTheme()
    {
        return { theme::bg, theme::panel, theme::raised, theme::line, theme::text, theme::dim, theme::accent, theme::good, theme::warn, theme::playhead };
    }

    Scene makeScene (std::shared_ptr<const Song> song, const Options& o)
    {
        Scene s { std::move (song), o, Palette::fromTheme(), {}, theme::counter (40.0f).getTypefacePtr(), {}, {} };
        s.logo = SoftwareImageType().convert (kordWordmark());
        return s;
    }

    static bool playsIn (const Lane& l, const Options& o)
    {
        return std::any_of (l.clips.begin(), l.clips.end(), [&] (auto& c) { return c.end > o.start + 0.01 && c.start < o.end - 0.01; });
    }

    std::vector<const Lane*> Scene::lanes() const
    {
        std::vector<const Lane*> out;
        for (auto& l : song->lanes)
            if (options.hidden.count (l.id) == 0 && playsIn (l, options)) out.push_back (&l);
        return out;
    }

    bool Scene::cropped() const
    {
        return std::any_of (song->lanes.begin(), song->lanes.end(), [this] (auto& l) { return options.hidden.count (l.id) != 0 && playsIn (l, options); });
    }

    constexpr float rulerH = 58.0f;

    static float laneHeight (const Scene& s, float room)
    {
        // A few tracks stay a sensible size, but what's left after cropping fills the picture.
        auto most = s.options.full ? (s.cropped() ? room : 470.0f) : (s.cropped() ? 470.0f : 210.0f);
        return jmin (most, room / (float) jmax (1, (int) s.lanes().size()));
    }

    Rectangle<float> laneInFull (const Scene& s, int lane)
    {
        auto h = laneHeight (s, (float) height - rulerH);
        return { 0, rulerH + h * (float) lane, (float) width, h };
    }

    float Scene::levelAt (double t) const
    {
        if (mix.empty()) return song->levelAt (t);
        auto at = t - options.start;
        return at < 0 ? 0.0f : jmin (1.0f, peakBetween (mix, at - 0.01, at + 0.03));
    }

    static void drawWave (Graphics& g, const Clip& c, float zoom, Rectangle<float> area, double viewStart, double pps, double from, double to)
    {
        if (c.peaks == nullptr || c.peaks->empty() || to <= from) return;
        // Steps are fixed to the song, not to the screen, so the shape doesn't shimmer while it scrolls.
        auto step = jmax (1.0 / peaksPerSecond, 2.5 / pps);
        auto first = (int) std::floor (from / step), last = (int) std::ceil (to / step);
        auto mid = area.getCentreY(), half = area.getHeight() * 0.5f;
        std::vector<Point<float>> top;
        top.reserve ((size_t) (last - first + 1));
        for (int i = first; i <= last; ++i)
        {
            auto t = jlimit (from, to, i * step);
            auto at = c.offset + (i * step - c.start) * c.speed;
            auto v = jmin (1.0f, peakBetween (*c.peaks, at, at + step * c.speed) * c.gain * zoom) * fadeGain (c, t);
            top.push_back ({ (float) ((t - viewStart) * pps), jmax (0.8f, v * half) });
        }
        Path p;
        p.preallocateSpace ((int) top.size() * 6 + 8);
        p.startNewSubPath (top.front().x, mid - top.front().y);
        for (size_t i = 1; i < top.size(); ++i) p.lineTo (top[i].x, mid - top[i].y);
        for (size_t i = top.size(); i-- > 0;) p.lineTo (top[i].x, mid + top[i].y);
        p.closeSubPath();
        g.fillPath (p);
    }

    // The track list on the left: name, colour, mute and solo keys and a level that moves
    static void drawHeads (Graphics& g, const Scene& s, Rectangle<float> area, float rulerH, float top, float laneH, double now)
    {
        auto& c = s.colours;
        g.setColour (c.panel);
        g.fillRect (area);
        g.setColour (c.raised);
        g.fillRect (area.withHeight (rulerH));
        g.setColour (c.dim);
        g.setFont (theme::ui (20.0f, true));
        g.drawText ("TRACKS", area.withHeight (rulerH).withTrimmedLeft (24), Justification::centredLeft, false);
        auto lanes = s.lanes();
        for (size_t i = 0; i < lanes.size(); ++i)
        {
            auto& lane = *lanes[i];
            auto r = Rectangle<float> (area.getX(), area.getY() + top + laneH * (float) i, area.getWidth(), laneH);
            g.setColour (c.raised.withAlpha (0.55f));
            g.fillRect (r.withTrimmedBottom (2.0f));
            g.setColour (lane.colour);
            g.fillRect (r.removeFromLeft (8.0f).withTrimmedBottom (2.0f));
            float level = 0;
            for (auto& clip : lane.clips)
                if (now >= clip.start && now < clip.end) level = jmax (level, jmin (1.0f, clip.levelAt (now) * lane.zoom));
            auto meter = r.removeFromRight (20.0f).reduced (6.0f, 10.0f);
            g.setColour (c.bg);
            g.fillRoundedRectangle (meter, 4.0f);
            g.setColour (level > 0.92f ? c.warn : c.good);
            g.fillRoundedRectangle (meter.withTrimmedTop (meter.getHeight() * (1.0f - level)), 4.0f);
            auto inside = r.reduced (14.0f, 0);
            auto keys = laneH > 110;
            auto block = inside.withSizeKeepingCentre (inside.getWidth(), jmin (laneH, keys ? 84.0f : 36.0f));
            g.setColour (c.text);
            g.setFont (theme::ui (jmin (27.0f, laneH * 0.6f), true));
            g.drawFittedText (lane.name, block.removeFromTop (jmin (36.0f, laneH)).toNearestInt(), Justification::centredLeft, 1, 0.65f);
            if (! keys) continue;
            block.removeFromTop (12.0f);
            for (auto* k : { "M", "S" })
            {
                auto key = block.removeFromLeft (42.0f).withHeight (34.0f);
                block.removeFromLeft (8.0f);
                g.setColour (c.bg);
                g.fillRoundedRectangle (key, 6.0f);
                g.setColour (c.line);
                g.drawRoundedRectangle (key, 6.0f, 1.5f);
                g.setColour (c.dim);
                g.setFont (theme::ui (20.0f, true));
                g.drawText (k, key, Justification::centred, false);
            }
        }
        g.setColour (c.line);
        g.fillRect (area.getRight() - 2.0f, area.getY(), 2.0f, area.getHeight());
    }

    static void drawPlaylist (Graphics& g, const Scene& s, Rectangle<float> panel, double now)
    {
        auto& c = s.colours; auto& o = s.options; auto& song = *s.song;
        const auto corner = o.full ? 0.0f : 26.0f;
        const auto laneCount = (float) jmax (1, (int) s.lanes().size());
        const auto room = panel.getHeight() - rulerH;
        const auto laneH = laneHeight (s, room);
        const auto top = rulerH + (o.full ? 0.0f : (room - laneH * laneCount) * 0.5f);   // on its own, a few tracks sit in the middle
        if (o.full && o.names) drawHeads (g, s, panel.removeFromLeft (headsWidth), rulerH, top, laneH, now);

        for (int i = o.full ? 0 : 4; --i >= 0;)   // a soft shadow under it
        {
            g.setColour (Colours::black.withAlpha (0.10f));
            g.fillRoundedRectangle (panel.expanded ((float) i * 5.0f).translated (0, 8), corner + (float) i * 5.0f);
        }
        g.setColour (c.panel);
        g.fillRoundedRectangle (panel, corner);

        Graphics::ScopedSaveState outer (g);
        Path clipTo;
        clipTo.addRoundedRectangle (panel, corner);
        g.reduceClipRegion (clipTo);
        g.addTransform (AffineTransform::translation (panel.getX(), panel.getY()));
        auto w = panel.getWidth(), h = panel.getHeight();

        auto barLength = 240.0 / jmax (20.0, song.bpm);
        auto span = o.follow ? jmax (0.5, barLength * o.barsInView) : jmax (0.5, o.seconds());
        auto pps = (double) w / span;
        auto viewStart = o.follow ? now - span * 0.38 : o.start;
        auto viewEnd = viewStart + span;
        auto toX = [&] (double t) { return (float) ((t - viewStart) * pps); };

        // Ruler and grid
        g.setColour (c.raised);
        g.fillRect (0.0f, 0.0f, w, rulerH);
        auto beatPx = pps * barLength / 4.0;
        if (beatPx > 26)
        {
            g.setColour (c.line.withAlpha (0.45f));
            for (auto b : song.beats)
                if (b >= viewStart && b <= viewEnd) g.fillRect (toX (b) - 0.75f, rulerH, 1.5f, h - rulerH);
        }
        auto every = 1;
        while (pps * barLength * every < 74.0) every *= 2;
        g.setFont (theme::ui (25.0f, true));
        for (size_t i = 0; i < song.bars.size(); ++i)
        {
            auto x = toX (song.bars[i]);
            if (x < -90 || x > w || (int) i % every != 0) continue;
            g.setColour (c.line);
            g.fillRect (x - 1.0f, 0.0f, 2.0f, h);
            g.setColour (c.dim);
            g.drawText (String ((int) i + 1), Rectangle<float> (x + 10.0f, 0, 80, rulerH), Justification::centredLeft, false);
        }
        g.setColour (c.line);
        g.fillRect (0.0f, rulerH - 1.0f, w, 2.0f);

        // Lanes
        auto lanes = s.lanes();
        auto playX = toX (now);
        for (size_t i = 0; i < lanes.size(); ++i)
        {
            auto& lane = *lanes[i];
            auto y = top + laneH * (float) i;
            g.setColour (c.line.withAlpha (0.7f));
            g.fillRect (0.0f, y + laneH - 1.0f, w, 1.0f);
            if (i == 0) g.fillRect (0.0f, y, w, 1.0f);

            auto titleH = o.names && laneH > 58 ? jlimit (22.0f, 36.0f, laneH * 0.24f) : 0.0f;
            for (auto& clip : lane.clips)
            {
                if (clip.end <= viewStart || clip.start >= viewEnd) continue;
                auto x1 = toX (clip.start), x2 = toX (clip.end);
                auto body = Rectangle<float> (x1, y + 4.0f, jmax (3.0f, x2 - x1), laneH - 9.0f);
                auto playing = now >= clip.start && now < clip.end;
                auto lift = playing ? jmin (1.0f, clip.levelAt (now) * lane.zoom) : 0.0f;
                auto colour = lane.colour;

                Graphics::ScopedSaveState save (g);
                Path shape;
                shape.addRoundedRectangle (body, 9.0f);
                g.reduceClipRegion (shape);
                g.setColour (colour.withMultipliedSaturation (0.85f).withAlpha (0.30f + 0.20f * lift));
                g.fillRect (body);
                auto content = body;
                if (titleH > 0)
                {
                    auto bar = content.removeFromTop (titleH);
                    g.setGradientFill (ColourGradient (colour.brighter (0.10f + 0.25f * lift), 0, bar.getY(), colour.darker (0.12f), 0, bar.getBottom(), false));
                    g.fillRect (bar);
                    // The name stays in view while a long clip scrolls by
                    auto label = bar.withLeft (jmax (bar.getX(), 0.0f)).reduced (13.0f, 0);
                    if (label.getWidth() > 46)
                    {
                        g.setColour (colour.getPerceivedBrightness() > 0.55f ? Colour (0xff111316) : Colours::white);
                        g.setFont (theme::ui (titleH * 0.72f, true));
                        g.drawText (lane.name, label, Justification::centredLeft, true);
                    }
                }
                content = content.reduced (0, jmin (8.0f, content.getHeight() * 0.08f));
                auto from = jmax (clip.start, viewStart), to = jmin (clip.end, viewEnd);
                auto cut = jlimit (from, to, now);
                auto wave = colour.interpolatedWith (Colours::white, 0.55f);
                g.setColour (wave.withAlpha (0.98f));                 // what you've heard
                drawWave (g, clip, lane.zoom, content, viewStart, pps, from, cut);
                g.setColour (wave.withAlpha (0.50f));                 // what's coming
                drawWave (g, clip, lane.zoom, content, viewStart, pps, cut, to);
                g.setColour (colour.brighter (0.2f).withAlpha (playing ? 0.95f : 0.55f));
                g.drawRoundedRectangle (body.reduced (1.0f), 8.0f, 2.0f);
            }
        }

        // Playhead: a glow that breathes with the music
        auto glow = 26.0f + 46.0f * s.levelAt (now);
        for (auto side : { -1.0f, 1.0f })
        {
            g.setGradientFill (ColourGradient (c.accent.withAlpha (0.34f), playX, 0, c.accent.withAlpha (0.0f), playX + side * glow, 0, false));
            g.fillRect (side < 0 ? Rectangle<float> (playX - glow, 0, glow, h) : Rectangle<float> (playX, 0, glow, h));
        }
        g.setColour (c.playhead);
        g.fillRect (playX - 2.0f, 0.0f, 4.0f, h);
        Path mark;
        mark.addTriangle (playX - 15.0f, 0, playX + 15.0f, 0, playX, 22.0f);
        g.fillPath (mark);
    }

    static void drawCamera (Graphics& g, const Scene& s, const Image& img, Rectangle<float> r, float corner, bool framed)
    {
        Path shape;
        shape.addRoundedRectangle (r, corner);
        {
            Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (shape);
            g.setColour (s.colours.raised);
            g.fillRect (r);
            if (img.isValid())
            {
                // Fills the space; what sticks out is cut off evenly
                auto w = (float) img.getWidth(), h = (float) img.getHeight();
                auto scale = jmax (r.getWidth() / w, r.getHeight() / h);
                g.setImageResamplingQuality (Graphics::mediumResamplingQuality);
                g.drawImageTransformed (img, AffineTransform::translation (-w * 0.5f, -h * 0.5f)
                                                 .scaled (s.options.mirror ? -scale : scale, scale).translated (r.getCentreX(), r.getCentreY()));
            }
        }
        if (framed) { g.setColour (Colours::white.withAlpha (0.85f)); g.strokePath (shape, PathStrokeType (4.0f)); }
    }

    // The playlist, and the camera with it
    static void drawStage (Graphics& g, const Scene& s, Rectangle<float> area, double now, const Image& camera)
    {
        auto& o = s.options;
        if (o.camera == CameraPlace::beside)
        {
            auto tall = std::floor (area.getHeight() * 0.48f);
            auto cam = o.camBelow ? area.removeFromBottom (tall) : area.removeFromTop (tall);
            if (! o.full) { if (o.camBelow) area.removeFromBottom (18.0f); else area.removeFromTop (18.0f); }
            drawCamera (g, s, camera, cam, o.full ? 0.0f : 26.0f, false);
        }
        drawPlaylist (g, s, area, now);
    }

    Rectangle<float> cameraOnTop (const Options& o)
    {
        auto w = jlimit (200.0f, (float) width, o.camSize), h = w * 4.0f / 3.0f;
        auto r = Rectangle<float> (w, h).withCentre ({ o.camX * (float) width, o.camY * (float) height });
        return r.withPosition (jlimit (0.0f, (float) width - w, r.getX()), jlimit (0.0f, (float) height - h, r.getY()));
    }

    // KORD's own transport keys, with play lit
    static void drawTransport (Graphics& g, const Palette& c, Rectangle<float> r)
    {
        for (int i = 0; i < 3; ++i)
        {
            auto key = r.removeFromLeft (76.0f);
            r.removeFromLeft (10.0f);
            g.setGradientFill (ColourGradient (c.raised.brighter (0.08f), 0, key.getY(), c.raised.darker (0.15f), 0, key.getBottom(), false));
            g.fillRoundedRectangle (key, 11.0f);
            g.setColour (i == 0 ? c.accent : c.line);
            g.drawRoundedRectangle (key.reduced (1.0f), 10.0f, 2.0f);
            auto icon = key.withSizeKeepingCentre (26.0f, 26.0f);
            if (i == 0)
            {
                Path p;
                p.addTriangle (icon.getX() + 2, icon.getY(), icon.getRight() + 2, icon.getCentreY(), icon.getX() + 2, icon.getBottom());
                g.fillPath (p);
            }
            else if (i == 1) { g.setColour (c.text); g.fillRoundedRectangle (icon.reduced (1.0f), 3.0f); }
            else             { g.setColour (Colour (0xffe5484d)); g.fillEllipse (icon); }
        }
    }

    static void drawPage (Graphics& g, const Scene& s, double now, const Image& camera)
    {
        auto& c = s.colours; auto& o = s.options; auto& song = *s.song;
        constexpr float side = 48.0f;
        auto full = Rectangle<float> (0, 0, (float) width, (float) height);
        g.setColour (c.bg);
        if (o.tint) g.setGradientFill (ColourGradient (c.bg.interpolatedWith (c.accent, 0.16f), 0, 0, c.bg, 0, 900, false));
        g.fillRect (full);
        if (o.full) { drawStage (g, s, full, now, camera); return; }   // nothing but the playlist

        // Instagram's own buttons cover the top 200 and (about) the bottom 380 pixels: what matters stays between.
        auto y = 130.0f;
        if (o.logo && s.logo.isValid())
            g.drawImage (s.logo, Rectangle<float> (side, y, 196, 40), RectanglePlacement (RectanglePlacement::xLeft | RectanglePlacement::yMid));

        // The counter, like the one in KORD's toolbar
        auto lcd = Rectangle<float> ((float) width - side - 250, y - 22, 250, 84);
        if (o.logo || o.header)
        {
            drawTransport (g, c, { lcd.getX() - 272, y - 12, 262, 64 });
            g.setColour (c.bg.darker (0.4f).withAlpha (0.8f));
            g.fillRoundedRectangle (lcd, 14.0f);
            g.setColour (c.line);
            g.drawRoundedRectangle (lcd.reduced (1.0f), 13.0f, 2.0f);
            auto line = lcd.reduced (18, 8);
            auto tempo = String (song.bpm, std::abs (song.bpm - std::round (song.bpm)) < 0.05 ? 0 : 1) + " BPM";
            g.setColour (c.text);
            g.setFont (s.counterFace != nullptr ? Font (FontOptions (s.counterFace).withHeight (48.0f)) : theme::mono (44.0f));
            g.drawText (song.positionAt (now), line.withTrimmedBottom (24), Justification::centred, false);
            g.setColour (c.accent);
            g.setFont (theme::ui (20.0f, true));
            g.drawText (tempo + (song.key.isNotEmpty() ? "   " + song.key : String()), line.removeFromBottom (22), Justification::centred, false);
        }
        y = 218;

        if (o.header && (o.title.isNotEmpty() || o.artist.isNotEmpty()))
        {
            if (o.title.isNotEmpty())
            {
                g.setColour (c.text);
                g.setFont (theme::ui (86.0f, true));
                g.drawFittedText (o.title, Rectangle<float> (side, y, (float) width - side * 2, 100).toNearestInt(), Justification::centredLeft, 1, 0.55f);
                y += 100;
            }
            if (o.artist.isNotEmpty())
            {
                g.setColour (c.dim);
                g.setFont (theme::ui (42.0f));
                g.drawText (o.artist, Rectangle<float> (side + 3, y, (float) width - side * 2, 52), Justification::centredLeft, true);
                y += 56;
            }
            y += 22;
        }

        auto hasLyrics = o.lyrics && ! song.lyrics.empty();
        auto bottom = o.wave ? (hasLyrics ? 1370.0f : 1520.0f) : (hasLyrics ? 1500.0f : 1650.0f);
        drawStage (g, s, { 28, y, (float) width - 56, bottom - y }, now, camera);

        if (hasLyrics)
            if (auto line = song.lyricAt (now); line.isNotEmpty())
            {
                g.setColour (c.text);
                g.setFont (theme::ui (58.0f, true));
                g.drawFittedText (line, Rectangle<float> (side, bottom + 20, (float) width - side * 2, 140).toNearestInt(), Justification::centred, 2, 0.6f);
            }

        if (o.wave)
        {
            // The level of the song, running out from the middle
            constexpr int n = 27;
            constexpr float barW = 11, step = 18.5f, tall = 170;
            auto mid = Point<float> ((float) width * 0.5f, hasLyrics ? 1650.0f : 1640.0f);
            for (int i = -n; i <= n; ++i)
            {
                auto away = (float) std::abs (i) / (float) n;
                auto v = std::pow (s.levelAt (now - std::abs (i) * 0.035), 1.3f) * (1.0f - 0.65f * away * away);
                auto h = jmax (barW, v * tall);
                g.setColour (c.accent.interpolatedWith (c.text, 0.35f * (1.0f - away)).withAlpha (1.0f - 0.75f * away));
                g.fillRoundedRectangle (Rectangle<float> (barW, h).withCentre ({ mid.x + (float) i * step, mid.y }), barW * 0.5f);
            }
        }
    }

    void draw (Graphics& g, const Scene& s, double now, const Image& camera)
    {
        drawPage (g, s, now, camera);
        if (s.options.camera == CameraPlace::onTop) drawCamera (g, s, camera, cameraOnTop (s.options), 28.0f, true);
    }

    //== The video =================================================================
    bool loadSound (const File& wav, double seconds, bool fadeOut, AudioBuffer<float>& out)
    {
        AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> r (fm.createReaderFor (wav));
        if (r == nullptr || r->lengthInSamples <= 0 || r->numChannels < 1) return false;
        auto want = roundToInt (seconds * VideoWriter::audioRate);
        auto ratio = r->sampleRate / VideoWriter::audioRate;
        auto channels = (int) jmin (2u, r->numChannels);
        AudioBuffer<float> in (channels, (int) std::ceil (want * ratio) + 512);
        in.clear();
        r->read (&in, 0, (int) jmin ((int64) in.getNumSamples(), r->lengthInSamples), 0, true, true);

        out.setSize (2, want);
        out.clear();
        for (int c = 0; c < 2; ++c)
        {
            auto* src = in.getReadPointer (jmin (c, channels - 1));
            if (std::abs (ratio - 1.0) < 1.0e-9) { out.copyFrom (c, 0, src, want); continue; }
            // The filter answers a little late: make that much extra, and drop it from the front.
            WindowedSincInterpolator sinc;
            auto late = roundToInt (WindowedSincInterpolator::getBaseLatency() / ratio);
            std::vector<float> made ((size_t) (want + late), 0.0f);
            sinc.process (ratio, src, made.data(), want + late, in.getNumSamples(), 0);
            out.copyFrom (c, 0, made.data() + late, want);
        }
        auto edge = jmin (want / 4, 240);   // 5 ms: no click where the song is cut
        out.applyGainRamp (0, edge, 0.0f, 1.0f);
        auto tail = fadeOut ? jmin (want / 2, (int) VideoWriter::audioRate) : edge;
        out.applyGainRamp (want - tail, tail, 1.0f, 0.0f);
        return true;
    }

    bool write (Scene scene, const File& mixWav, const File& mp4, std::function<bool (float)> progress, String& error)
    {
        auto& o = scene.options;
        AudioBuffer<float> sound;
        auto frames = jmax (1, roundToInt (o.seconds() * o.fps));
        if (! loadSound (mixWav, (double) frames / o.fps, o.fadeOut, sound)) { error = "Couldn't read the mix."; return false; }

        scene.mix.assign ((size_t) (o.seconds() * peaksPerSecond) + 2, 0.0f);
        for (int i = 0; i < sound.getNumSamples(); ++i)
        {
            auto& p = scene.mix[jmin (scene.mix.size() - 1, (size_t) (i / VideoWriter::audioRate * peaksPerSecond))];
            p = jmax (p, std::abs (sound.getSample (0, i)), std::abs (sound.getSample (1, i)));
        }

        VideoWriter::Settings vs;
        vs.file = mp4; vs.width = width; vs.height = height; vs.fps = o.fps;
        vs.bitrate = o.fps > 30 ? 18000000 : 12000000;
        vs.audio = &sound;
        auto writer = VideoWriter::create (vs, error);
        if (writer == nullptr) return false;

        std::unique_ptr<TakeReader> film;
        if (o.camera != CameraPlace::off && (film = TakeReader::open (scene.take.file)) == nullptr) { error = "Couldn't read the camera take."; return false; }

        // A few frames are drawn at the same time; they're written in order.
        auto workers = jlimit (1, 6, SystemStats::getNumPhysicalCpus() - 1);
        std::vector<Image> images;
        for (int i = 0; i < workers; ++i) images.push_back (Image (Image::ARGB, width, height, true, SoftwareImageType()));
        std::vector<Image> filmed ((size_t) workers);
        std::atomic<int> left { 0 };
        WaitableEvent done;
        ThreadPool pool (workers);   // after those two: its threads are gone before they are
        for (int f = 0; f < frames; f += workers)
        {
            auto n = jmin (workers, frames - f);
            left = n;
            if (film != nullptr)
                for (int i = 0; i < n; ++i) filmed[(size_t) i] = film->at (o.start + (double) (f + i) / o.fps - scene.take.anchor - o.sync);
            for (int i = 0; i < n; ++i)
                pool.addJob ([&, i]
                {
                    {
                        Graphics g (images[(size_t) i]);
                        draw (g, scene, o.start + (double) (f + i) / o.fps, filmed[(size_t) i]);
                    }
                    if (--left == 0) done.signal();
                });
            done.wait (-1);
            for (int i = 0; i < n; ++i)
                if (! writer->addFrame (images[(size_t) i])) { error = writer->error; return false; }
            if (progress && ! progress ((float) (f + n) / (float) frames)) { error = "Stopped."; return false; }
        }
        if (! writer->finish()) { error = writer->error; return false; }
        return true;
    }
}
