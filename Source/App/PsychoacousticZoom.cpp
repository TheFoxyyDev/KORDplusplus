#include "PsychoacousticZoom.h"
#include "MasterGuard.h"
#include "Psychoacoustics.h"
#include "Theme.h"

namespace mixchive
{
    using namespace juce;
    using psycho::Metric;

    namespace
    {
        struct LaneStyle { Metric metric; Colour colour; float lo, hi; bool logScale; const char* unit; };

        const std::vector<LaneStyle>& lanes()
        {
            static const std::vector<LaneStyle> l {
                { psycho::loudness,   Colour (0xff59b8ff), -50.0f, 0.0f,    false, "LUFS" },
                { psycho::sharpness,  Colour (0xffffb526),  0.0f,  1.0f,    false, "" },
                { psycho::brightness, Colour (0xfff2e35c),  200.0f, 8000.0f, true,  "Hz" },
                { psycho::density,    Colour (0xff9be15d),  0.0f,  1.0f,    false, "" },
                { psycho::distance,   Colour (0xffa77bf3),  0.0f,  1.0f,    false, "" },
                { psycho::width,      Colour (0xff3fc7a8),  0.0f,  1.0f,    false, "" },
                { psycho::prominence, Colour (0xffe866b5),  0.0f,  1.0f,    false, "" },
                { psycho::harshness,  Colour (0xffff5a5a), -30.0f, 10.0f,   false, "dB" },
            };
            return l;
        }

        String formatValue (const LaneStyle& s, float v)
        {
            switch (s.metric)
            {
                case psycho::loudness:   return v < -99.0f ? String ("silence") : String (v, 1) + " LUFS";
                case psycho::brightness: return v >= 1000.0f ? String (v / 1000.0f, 1) + " kHz" : String (roundToInt (v)) + " Hz";
                case psycho::harshness:  return (v >= 0 ? "+" : "") + String (v, 1) + " dB";
                case psycho::distance:   return v < 0.33f ? "close" : v < 0.66f ? "mid" : "far";
                default:                 return String (roundToInt (v * 100.0f)) + "%";
            }
        }

        //======================================================================
        class ZoomComponent : public Component, private Timer, private Thread
        {
        public:
            ZoomComponent (AppContext& c, te::WaveAudioClip& clip)
                : Thread ("Psychoacoustic analysis"), ctx (c), clipRef (&clip),
                  file (clip.getOriginalFile()),
                  offset (clip.getPosition().getOffset().inSeconds()),
                  length (clip.getPosition().getLength().inSeconds()),
                  clipStart (clip.getPosition().getStart().inSeconds())
            {
                setup();
                startThread();
            }

            // The whole song through the master, measured live while it plays (like a plugin on the
            // master): nothing is rendered, so it never stops KORD. Parts not played yet stay grey.
            explicit ZoomComponent (AppContext& c)
                : Thread ("Psychoacoustic analysis"), ctx (c), isMaster (true),
                  offset (0), length (jmax (30.0, c.session.getEdit().getLength().inSeconds() + 5.0)), clipStart (0)
            {
                setup();
                if (auto* g = ctx.session.masterGuard())
                {
                    guard = g;
                    songRate = g->getSampleRate() > 0 ? g->getSampleRate() : 48000.0;
                    auto frames = (int) jmin (songRate * 60.0 * 15.0, songRate * length);
                    song.setSize (2, frames);
                    song.clear();
                    heard.assign ((size_t) (frames / heardHop + 1), 0);
                    g->setTapActive (true);
                }
                reanalyse.setTooltip ("Forget what was measured and start again (after you change the mix)");
                reanalyse.onClick = [this]
                {
                    song.clear();
                    std::fill (heard.begin(), heard.end(), (uint8) 0);
                    analysis.reset();
                    repaint();
                };
                addAndMakeVisible (reanalyse);
            }

            // Message thread: take what the master played since last time and put it at its song position.
            void collectLive()
            {
                if (guard == nullptr) return;
                auto* g = dynamic_cast<MasterGuardPlugin*> (guard.get());
                if (g == nullptr) return;
                g->readTap ([this] (double time, const float* l, const float* r, int n)
                {
                    auto start = (int64) std::llround (time * songRate);
                    if (start < 0 || start >= song.getNumSamples()) return;
                    auto count = (int) jmin ((int64) n, (int64) song.getNumSamples() - start);
                    song.copyFrom (0, (int) start, l, count);
                    song.copyFrom (1, (int) start, r, count);
                    for (auto h = start / heardHop; h <= (start + count - 1) / heardHop && h < (int64) heard.size(); ++h)
                        heard[(size_t) h] = 1;
                    newAudio = true;
                });

                // Re-measure about once a second while new audio comes in (on the analysis thread).
                if (newAudio && ! isThreadRunning() && Time::getMillisecondCounter() - lastAnalysisStart > 1000)
                {
                    newAudio = false;
                    lastAnalysisStart = Time::getMillisecondCounter();
                    int lastHeard = 0;
                    for (int h = (int) heard.size(); --h >= 0;)
                        if (heard[(size_t) h]) { lastHeard = (h + 1) * heardHop; break; }
                    snapshot.setSize (2, jmax (heardHop, jmin (lastHeard, song.getNumSamples())), false, false, true);
                    for (int ch = 0; ch < 2; ++ch)
                        snapshot.copyFrom (ch, 0, song, ch, 0, snapshot.getNumSamples());
                    startThread();
                }
            }

            bool isHeard (double t) const
            {
                auto h = (int64) (t * songRate) / heardHop;
                return h >= 0 && h < (int64) heard.size() && heard[(size_t) h] != 0;
            }

            void setup()
            {
                for (auto* b : { &fitButton, &inButton, &outButton })
                    addAndMakeVisible (b);
                fitButton.onClick = [this] { viewStart = 0; viewLength = jmax (0.05, length); repaint(); };
                inButton.onClick  = [this] { zoomAround (0.5, viewStart + viewLength * 0.5); };
                outButton.onClick = [this] { zoomAround (2.0, viewStart + viewLength * 0.5); };
                fitButton.setTooltip ("Show all of it");
                inButton.setTooltip ("Zoom in (Cmd + scroll, or pinch)");
                outButton.setTooltip ("Zoom out");
                viewLength = jmax (0.05, length);
                setSize (1180, 760);
                setWantsKeyboardFocus (true);
                startTimerHz (30);
            }

            ~ZoomComponent() override
            {
                stopTimer();
                stopThread (4000);
                if (auto* g = dynamic_cast<MasterGuardPlugin*> (guard.get()))
                    g->setTapActive (false);
            }

            void paint (Graphics& g) override
            {
                g.fillAll (theme::bg);
                auto header = getLocalBounds().removeFromTop (headerH);
                g.setColour (theme::panel);
                g.fillRect (header);
                g.setColour (theme::line);
                g.drawHorizontalLine (headerH - 1, 0.0f, (float) getWidth());

                g.setColour (theme::text);
                g.setFont (theme::ui (15.0f, true));
                g.drawText ("Psychoacoustic Zoom", 16, 6, 300, 20, Justification::centredLeft);
                g.setColour (theme::dim);
                g.setFont (theme::ui (11.5f));
                auto what = String (isMaster ? "the song" : "this clip");
                auto status = isMaster && guard == nullptr ? String ("The master isn't ready yet. Close this and try again.")
                            : isMaster && analysis == nullptr ? String ("Press play: KORD measures what the master puts out, live, as the song plays.")
                            : analysis == nullptr ? (failed ? String ("Couldn't read this clip's audio file.") : String ("Analysing..."))
                            : "How " + what + " is heard over time" + (isMaster ? String (" through the master") : String())
                              + ". Hover to read values, click to move the playhead there. Red: harsher than usual for " + what + ".";
                g.drawText (status, 16, 26, getWidth() - 260, 18, Justification::centredLeft, true);

                auto ruler = rulerArea();
                paintRuler (g, ruler);
                if (analysis == nullptr)
                    return;

                auto& ls = lanes();
                auto wave = waveArea();
                paintLaneFrame (g, wave, "Waveform", hoverValueText (-1), theme::text.withAlpha (0.8f));
                paintHarshShading (g, wave.withTrimmedLeft (labelW), 0.12f);
                paintWaveform (g, wave.withTrimmedLeft (labelW));

                for (int i = 0; i < (int) ls.size(); ++i)
                {
                    auto r = laneArea (i);
                    paintLaneFrame (g, r, psycho::metricName (ls[(size_t) i].metric), hoverValueText (i), ls[(size_t) i].colour);
                    auto plot = r.withTrimmedLeft (labelW);
                    paintHarshShading (g, plot, ls[(size_t) i].metric == psycho::harshness ? 0.28f : 0.07f);
                    paintCurve (g, plot, ls[(size_t) i]);
                }

                // Playhead and hover line over all lanes
                auto plotTop = wave.getY(), plotBottom = laneArea ((int) ls.size() - 1).getBottom();

                // Master: grey out what hasn't been played (so it isn't mistaken for silence)
                if (isMaster)
                {
                    auto x0 = labelW, x1 = getWidth();
                    int runStart = -1;
                    for (int x = x0; x <= x1; x += 2)
                    {
                        auto unheard = x < x1 && ! isHeard (xToTime ((float) x));
                        if (unheard && runStart < 0) runStart = x;
                        if (! unheard && runStart >= 0)
                        {
                            g.setColour (theme::bg.withAlpha (0.72f));
                            g.fillRect (runStart, plotTop, x - runStart, plotBottom - plotTop);
                            runStart = -1;
                        }
                    }
                    g.setColour (theme::dim);
                    g.setFont (theme::ui (11.0f));
                    g.drawText ("Grey: not played yet. Play those parts to measure them.", labelW + 8, plotBottom + 2, 500, 14, Justification::centredLeft);
                }
                auto ph = timeToX (playheadTime);
                if (ph >= (float) labelW)
                {
                    g.setColour (theme::playhead.withAlpha (0.9f));
                    g.drawVerticalLine ((int) ph, (float) ruler.getY(), (float) plotBottom);
                }
                if (hoverTime >= 0)
                {
                    g.setColour (theme::text.withAlpha (0.35f));
                    g.drawVerticalLine ((int) timeToX (hoverTime), (float) plotTop, (float) plotBottom);
                }
            }

            void resized() override
            {
                auto r = getLocalBounds().removeFromTop (headerH).reduced (12, 12);
                fitButton.setBounds (r.removeFromRight (52));
                r.removeFromRight (6);
                outButton.setBounds (r.removeFromRight (32));
                r.removeFromRight (4);
                inButton.setBounds (r.removeFromRight (32));
                r.removeFromRight (10);
                reanalyse.setBounds (r.removeFromRight (100));
                reanalyse.setVisible (isMaster);
            }

            void mouseMove (const MouseEvent& e) override
            {
                hoverTime = e.x >= labelW ? xToTime ((float) e.x) : -1.0;
                repaint();
            }

            void mouseExit (const MouseEvent&) override { hoverTime = -1.0; repaint(); }

            void mouseDown (const MouseEvent& e) override
            {
                dragStartView = viewStart;
                if (e.x >= labelW && e.y > headerH)
                {
                    auto t = jlimit (0.0, length, xToTime ((float) e.x));
                    ctx.session.getEdit().getTransport().setPosition (te::TimePosition::fromSeconds (clipStart + t));
                }
            }

            void mouseDrag (const MouseEvent& e) override
            {
                // Drag on the ruler to scroll
                if (e.getMouseDownY() < rulerArea().getBottom())
                {
                    viewStart = clampStart (dragStartView - (double) e.getDistanceFromDragStartX() / pixelsPerSecond());
                    repaint();
                }
            }

            void mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w) override
            {
                if (e.mods.isCommandDown())
                    zoomAround (w.deltaY > 0 ? 0.8 : 1.25, xToTime ((float) jmax (labelW, e.x)));
                else
                {
                    auto d = std::abs (w.deltaX) > std::abs (w.deltaY) ? w.deltaX : w.deltaY;
                    viewStart = clampStart (viewStart - d * viewLength * 0.25);
                    repaint();
                }
            }

            void mouseMagnify (const MouseEvent& e, float scale) override
            {
                zoomAround (1.0 / jmax (0.1f, scale), xToTime ((float) jmax (labelW, e.x)));
            }

            bool keyPressed (const KeyPress& k) override
            {
                if (k.getTextCharacter() == '+' || k.getTextCharacter() == '=') { inButton.triggerClick(); return true; }
                if (k.getTextCharacter() == '-')                                  { outButton.triggerClick(); return true; }
                return false;
            }

        private:
            static constexpr int headerH = 52, rulerH = 22, labelW = 168;

            Rectangle<int> rulerArea() const   { return { 0, headerH, getWidth(), rulerH }; }
            int laneHeight() const              { return jmax (36, (getHeight() - headerH - rulerH - 8) / ((int) lanes().size() + 1)); }
            Rectangle<int> waveArea() const     { return { 0, headerH + rulerH, getWidth(), laneHeight() }; }
            Rectangle<int> laneArea (int i) const { return { 0, headerH + rulerH + laneHeight() * (i + 1), getWidth(), laneHeight() }; }

            double pixelsPerSecond() const      { return (double) (getWidth() - labelW) / jmax (0.001, viewLength); }
            float timeToX (double t) const      { return (float) labelW + (float) ((t - viewStart) * pixelsPerSecond()); }
            double xToTime (float x) const      { return viewStart + (double) (x - (float) labelW) / pixelsPerSecond(); }
            double clampStart (double s) const  { return jlimit (0.0, jmax (0.0, length - viewLength), s); }

            void zoomAround (double factor, double t)
            {
                auto newLength = jlimit (0.05, jmax (0.05, length), viewLength * factor);
                auto frac = (t - viewStart) / viewLength;
                viewLength = newLength;
                viewStart = clampStart (t - frac * viewLength);
                repaint();
            }

            void paintRuler (Graphics& g, Rectangle<int> r)
            {
                g.setColour (theme::panel.darker (0.2f));
                g.fillRect (r);
                g.setColour (theme::line);
                g.drawHorizontalLine (r.getBottom() - 1, 0.0f, (float) getWidth());
                // Pick a tick step that gives ~90 px between labels
                double steps[] = { 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1, 2, 5, 10, 15, 30, 60 };
                double step = 60;
                for (auto s : steps) if (s * pixelsPerSecond() >= 90.0) { step = s; break; }
                g.setFont (theme::mono (10.0f));
                for (double t = std::floor (viewStart / step) * step; t <= viewStart + viewLength; t += step)
                {
                    auto x = timeToX (t);
                    if (x < (float) labelW) continue;
                    g.setColour (theme::line.brighter (0.3f));
                    g.drawVerticalLine ((int) x, (float) r.getY() + 12.0f, (float) r.getBottom());
                    g.setColour (theme::dim);
                    auto mins = (int) (t / 60.0);
                    auto label = step < 1.0 ? String (t, step < 0.1 ? 2 : 1) + "s" : String (mins) + ":" + String ((int) std::fmod (t, 60.0)).paddedLeft ('0', 2);
                    g.drawText (label, (int) x + 3, r.getY(), 60, 13, Justification::centredLeft);
                }
                g.setColour (theme::dim);
                g.setFont (theme::ui (9.5f, true));
                g.drawText ("Drag here to scroll", 12, r.getY(), labelW - 16, r.getHeight(), Justification::centredLeft);
            }

            void paintLaneFrame (Graphics& g, Rectangle<int> r, const String& name, const String& value, Colour c)
            {
                g.setColour (theme::panel);
                g.fillRect (r.withWidth (labelW));
                g.setColour (theme::line.withAlpha (0.6f));
                g.drawHorizontalLine (r.getBottom() - 1, 0.0f, (float) getWidth());
                g.drawVerticalLine (labelW - 1, (float) r.getY(), (float) r.getBottom());
                g.setColour (c);
                g.fillRect (r.getX(), r.getY() + 6, 3, r.getHeight() - 12);
                g.setColour (theme::text);
                g.setFont (theme::ui (12.0f, true));
                g.drawText (name, r.getX() + 12, r.getY() + 4, labelW - 18, 16, Justification::centredLeft, true);
                g.setColour (c);
                g.setFont (theme::mono (11.5f));
                g.drawText (value, r.getX() + 12, r.getY() + 20, labelW - 18, 16, Justification::centredLeft, true);
            }

            String hoverValueText (int laneIndex) const
            {
                if (analysis == nullptr) return {};
                auto t = hoverTime >= 0 ? hoverTime : playheadTime;
                auto fr = (int) (t / analysis->secondsPerFrame());
                if (! isPositiveAndBelow (fr, (int) analysis->frames.size())) return {};
                if (laneIndex < 0)
                    return String (Decibels::gainToDecibels (analysis->peak[(size_t) fr], -100.0f), 1) + " dB peak";
                auto& s = lanes()[(size_t) laneIndex];
                return formatValue (s, analysis->frames[(size_t) fr][s.metric]);
            }

            // Frames under each pixel column: [first, last)
            std::pair<int, int> framesForColumn (int x) const
            {
                auto spf = analysis->secondsPerFrame();
                auto a = (int) std::floor (xToTime ((float) x) / spf);
                auto b = (int) std::floor (xToTime ((float) x + 1.0f) / spf);
                auto n = (int) analysis->frames.size();
                return { jlimit (0, n, a), jlimit (0, n, jmax (a + 1, b)) };
            }

            void paintWaveform (Graphics& g, Rectangle<int> r)
            {
                auto mid = (float) r.getCentreY(), half = (float) r.getHeight() * 0.42f;
                g.setColour (theme::text.withAlpha (0.55f));
                for (int x = r.getX(); x < r.getRight(); ++x)
                {
                    auto [a, b] = framesForColumn (x);
                    if (a >= b) continue;
                    float pk = 0;
                    for (int f = a; f < b; ++f) pk = jmax (pk, analysis->peak[(size_t) f]);
                    auto h = jmin (1.0f, pk) * half;
                    g.drawVerticalLine (x, mid - h, mid + h + 1.0f);
                }
            }

            void paintHarshShading (Graphics& g, Rectangle<int> r, float alpha)
            {
                g.setColour (theme::bad.withAlpha (alpha));
                int runStart = -1;
                for (int x = r.getX(); x <= r.getRight(); ++x)
                {
                    bool harsh = false;
                    if (x < r.getRight())
                    {
                        auto [a, b] = framesForColumn (x);
                        for (int f = a; f < b && ! harsh; ++f)
                            harsh = analysis->frames[(size_t) f][psycho::harshness] > analysis->harshThreshold
                                     && analysis->frames[(size_t) f][psycho::loudness] > -45.0f;
                    }
                    if (harsh && runStart < 0) runStart = x;
                    if (! harsh && runStart >= 0) { g.fillRect (runStart, r.getY(), x - runStart, r.getHeight() - 1); runStart = -1; }
                }
            }

            void paintCurve (Graphics& g, Rectangle<int> r, const LaneStyle& s)
            {
                auto lo = s.lo, hi = s.hi;
                if (s.metric == psycho::harshness)
                {
                    lo = analysis->harshThreshold - 18.0f;
                    hi = analysis->harshThreshold + 9.0f;
                    auto ty = (float) r.getBottom() - 4.0f - ((analysis->harshThreshold - lo) / (hi - lo)) * ((float) r.getHeight() - 8.0f);
                    g.setColour (theme::bad.withAlpha (0.5f));
                    g.drawHorizontalLine ((int) ty, (float) r.getX(), (float) r.getRight());
                }
                auto norm = [&] (float v)
                {
                    auto n = s.logScale ? (std::log (jmax (lo, v)) - std::log (lo)) / (std::log (hi) - std::log (lo)) : (v - lo) / (hi - lo);
                    return jlimit (0.0f, 1.0f, n);
                };
                auto top = (float) r.getY() + 4.0f, h = (float) r.getHeight() - 8.0f;

                Path line, fill;
                bool started = false;
                for (int x = r.getX(); x < r.getRight(); ++x)
                {
                    auto [a, b] = framesForColumn (x);
                    if (a >= b) continue;
                    float sum = 0;
                    for (int f = a; f < b; ++f) sum += analysis->frames[(size_t) f][s.metric];
                    auto y = top + h * (1.0f - norm (sum / (float) (b - a)));
                    if (! started) { line.startNewSubPath ((float) x, y); fill.startNewSubPath ((float) x, top + h); fill.lineTo ((float) x, y); started = true; }
                    else           { line.lineTo ((float) x, y); fill.lineTo ((float) x, y); }
                    lastX = x;
                }
                if (! started) return;
                fill.lineTo ((float) lastX, top + h);
                fill.closeSubPath();
                g.setGradientFill (ColourGradient (s.colour.withAlpha (0.35f), 0.0f, top, s.colour.withAlpha (0.03f), 0.0f, top + h, false));
                g.fillPath (fill);
                g.setColour (s.colour);
                g.strokePath (line, PathStrokeType (1.5f, PathStrokeType::curved));
            }

            void run() override
            {
                std::optional<psycho::Analysis> result;
                if (isMaster)
                {
                    auto a = psycho::analyse (snapshot, songRate, [this] { return threadShouldExit(); });
                    if (! a.frames.empty()) result = std::move (a);
                }
                else
                {
                    result = psycho::analyseFile (file, offset, length, [this] { return threadShouldExit(); });
                }
                if (threadShouldExit()) return;
                MessageManager::callAsync ([safe = SafePointer<ZoomComponent> (this), result]
                {
                    if (safe == nullptr) return;
                    if (result.has_value()) safe->analysis = std::make_unique<psycho::Analysis> (*result);
                    else                    safe->failed = true;
                    safe->repaint();
                });
            }

            void timerCallback() override
            {
                if (isMaster) collectLive();
                auto t = ctx.session.getEdit().getTransport().getPosition().inSeconds() - clipStart;
                if (std::abs (t - playheadTime) > 1e-4)
                {
                    playheadTime = t;
                    // Keep the playhead in view while playing
                    if (ctx.session.getEdit().getTransport().isPlaying() && (t > viewStart + viewLength || t < viewStart) && t >= 0 && t <= length)
                        viewStart = clampStart (t - viewLength * 0.1);
                    repaint();
                }
            }

            AppContext& ctx;
            te::Clip::Ptr clipRef;
            bool isMaster = false, newAudio = false;
            TextButton reanalyse { "Start over" };
            te::Plugin::Ptr guard;
            double songRate = 48000.0;
            static constexpr int heardHop = 512;
            AudioBuffer<float> song, snapshot;
            std::vector<uint8> heard;
            uint32 lastAnalysisStart = 0;
            File file;
            double offset, length, clipStart;
            std::unique_ptr<psycho::Analysis> analysis;
            bool failed = false;
            double viewStart = 0, viewLength = 1, dragStartView = 0, hoverTime = -1, playheadTime = -1;
            int lastX = 0;
            TextButton fitButton { "Fit" }, inButton { "+" }, outButton { "-" };
        };

        //======================================================================
        struct ZoomWindow : public DocumentWindow
        {
            explicit ZoomWindow (AppContext& ctx)
                : DocumentWindow ("Psychoacoustic Zoom: Master (" + ctx.session.getEdit().getName() + ")", theme::bg,
                                  DocumentWindow::closeButton | DocumentWindow::minimiseButton),
                  isMaster (true)
            {
                setUsingNativeTitleBar (true);
                setContentOwned (new ZoomComponent (ctx), true);
                setResizable (true, false);
                setResizeLimits (760, 520, 5000, 3000);
                centreWithSize (getWidth(), getHeight());
                setVisible (true);
            }

            ZoomWindow (AppContext& ctx, te::WaveAudioClip& clip)
                : DocumentWindow ("Psychoacoustic Zoom: " + clip.getName(), theme::bg, DocumentWindow::closeButton | DocumentWindow::minimiseButton),
                  clipID (clip.itemID)
            {
                setUsingNativeTitleBar (true);
                setContentOwned (new ZoomComponent (ctx, clip), true);
                setResizable (true, false);
                setResizeLimits (760, 520, 5000, 3000);
                centreWithSize (getWidth(), getHeight());
                setVisible (true);
            }

            void closeButtonPressed() override;
            te::EditItemID clipID;
            bool isMaster = false;
        };

        OwnedArray<ZoomWindow>& windows() { static OwnedArray<ZoomWindow> w; return w; }

        void ZoomWindow::closeButtonPressed()
        {
            auto* self = this;
            MessageManager::callAsync ([self] { windows().removeObject (self); });
        }
    }

    void openPsychoacousticZoom (AppContext& ctx, te::Clip& clip)
    {
        auto* wave = dynamic_cast<te::WaveAudioClip*> (&clip);
        if (wave == nullptr)
            return;
        for (auto* w : windows())
            if (w->clipID == clip.itemID) { w->toFront (true); return; }
        windows().add (new ZoomWindow (ctx, *wave));
    }

    void openPsychoacousticZoomForMaster (AppContext& ctx)
    {
        for (auto* w : windows())
            if (w->isMaster) { w->toFront (true); return; }
        windows().add (new ZoomWindow (ctx));
    }

    void closeAllPsychoacousticZooms()
    {
        windows().clear();
    }
}
