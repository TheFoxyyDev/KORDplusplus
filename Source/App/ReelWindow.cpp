#include "FitWindow.h"
#include "Reel.h"
#include "Views.h"

namespace mixchive
{
    using namespace juce;

    namespace
    {
        constexpr double shortest = 3.0;

        // A row of small keys where one is lit
        struct Chips final : public Component
        {
            Chips (StringArray names, std::function<void (int)> f) : onPick (std::move (f))
            {
                for (int i = 0; i < names.size(); ++i)
                {
                    auto* b = keys.add (new TextButton (names[i]));
                    b->onClick = [this, i] { onPick (i); };
                    addAndMakeVisible (b);
                }
            }
            void set (int lit)   { for (int i = 0; i < keys.size(); ++i) keys[i]->setToggleState (i == lit, dontSendNotification); }
            void resized() override
            {
                auto r = getLocalBounds();
                auto w = (r.getWidth() - 5 * (keys.size() - 1)) / jmax (1, keys.size());
                for (auto* k : keys) { k->setBounds (r.removeFromLeft (w)); r.removeFromLeft (5); }
            }
            OwnedArray<TextButton> keys;
            std::function<void (int)> onPick;
        };

        // The whole song, small, with the part you're making a video of. Drag it, or drag its edges.
        struct PartStrip final : public Component, public SettableTooltipClient
        {
            PartStrip()
            {
                setTooltip ("The whole song. Drag the lit part to another spot, or drag its edges to make it longer or shorter.");
            }
            float toX (double t) const    { return (float) (t / length() * getWidth()); }
            double toTime (float x) const { return jlimit (0.0, length(), (double) x / jmax (1, getWidth()) * length()); }
            double length() const         { return song != nullptr ? jmax (1.0, song->length) : 1.0; }
            double snapped (double t) const
            {
                if (song == nullptr || song->bars.empty()) return t;
                auto it = std::lower_bound (song->bars.begin(), song->bars.end(), t);
                if (it == song->bars.end()) return song->bars.back();
                if (it != song->bars.begin() && t - *(it - 1) < *it - t) --it;
                return *it;
            }

            void paint (Graphics& g) override
            {
                auto r = getLocalBounds().toFloat();
                g.setColour (theme::bg.darker (0.3f));
                g.fillRoundedRectangle (r, 5.0f);
                if (song != nullptr && ! song->lanes.empty())
                {
                    auto h = (r.getHeight() - 10.0f) / (float) song->lanes.size();
                    for (size_t i = 0; i < song->lanes.size(); ++i)
                        for (auto& c : song->lanes[i].clips)
                        {
                            g.setColour (song->lanes[i].colour.withAlpha (0.8f));
                            g.fillRect (toX (c.start), 5.0f + h * (float) i + 0.5f, jmax (1.0f, toX (c.end) - toX (c.start) - 0.5f), jmax (1.0f, h - 1.0f));
                        }
                }
                auto part = Rectangle<float> (toX (start), 0.5f, jmax (4.0f, toX (end) - toX (start)), r.getHeight() - 1.0f);
                g.setColour (theme::bg.withAlpha (0.66f));
                g.fillRect (r.withRight (part.getX()));
                g.fillRect (r.withLeft (part.getRight()));
                g.setColour (theme::accent.withAlpha (0.12f));
                g.fillRoundedRectangle (part, 4.0f);
                g.setColour (theme::accent);
                g.drawRoundedRectangle (part, 4.0f, 2.0f);
                for (auto x : { part.getX() + 4.0f, part.getRight() - 6.0f })
                    if (part.getWidth() > 18) g.fillRoundedRectangle (x, r.getCentreY() - 8.0f, 2.0f, 16.0f, 1.0f);
                if (now >= start && now <= end)
                {
                    g.setColour (theme::playhead);
                    g.fillRect (toX (now) - 0.75f, 0.0f, 1.5f, r.getHeight());
                }
            }

            enum Grab { none, body, left, right };
            Grab grabAt (float x) const
            {
                auto a = toX (start), b = toX (end);
                if (std::abs (x - a) < 7 && x < (a + b) * 0.5f) return left;
                if (std::abs (x - b) < 7) return right;
                return x > a && x < b ? body : none;
            }
            void mouseMove (const MouseEvent& e) override
            {
                auto g = grabAt (e.position.x);
                setMouseCursor (g == body ? MouseCursor::DraggingHandCursor : g == none ? MouseCursor::PointingHandCursor : MouseCursor::LeftRightResizeCursor);
            }
            void mouseDown (const MouseEvent& e) override
            {
                grab = grabAt (e.position.x);
                if (grab == none) { move (toTime (e.position.x) - (end - start) * 0.5); grab = body; }
                from = start; to = end;
            }
            void mouseDrag (const MouseEvent& e) override
            {
                auto by = (double) e.getDistanceFromDragStartX() / jmax (1, getWidth()) * length();
                if (grab == body) move (from + by);
                if (grab == left)  { start = jlimit (0.0, jmax (0.0, end - shortest), snapped (from + by)); tell(); }
                if (grab == right) { end = jlimit (jmin (length(), start + shortest), length(), snapped (to + by)); tell(); }
            }
            void move (double t)
            {
                auto len = end - start;
                start = jlimit (0.0, jmax (0.0, length() - len), snapped (jmax (0.0, t)));
                end = start + len;
                tell();
            }
            void tell()   { repaint(); if (onChange) onChange(); }

            std::shared_ptr<const reel::Song> song;
            double start = 0, end = 30, now = -1, from = 0, to = 0;
            Grab grab = none;
            std::function<void()> onChange;
        };

        struct Preview final : public Component, public SettableTooltipClient
        {
            Preview()   { setOpaque (true); setTooltip (usualTip()); setMouseCursor (MouseCursor::PointingHandCursor); }
            static String usualTip()   { return "What the video will look like. Click to play or stop. Drag the camera to move it, drag its bottom right corner to resize it."; }
            void paint (Graphics& g) override
            {
                g.fillAll (theme::bg);
                if (scene.song == nullptr) return;
                g.addTransform (AffineTransform::scale ((float) getWidth() / (float) reel::width, (float) getHeight() / (float) reel::height));
                drawFrame (g);
                if (cropping) drawCrop (g);
            }
            void drawFrame (Graphics& g) const   // in the video's own size
            {
                reel::draw (g, scene, now, camera);
                if (count > 0)
                {
                    auto r = Rectangle<float> (0, 0, 300, 300).withCentre ({ (float) reel::width * 0.5f, (float) reel::height * 0.5f });
                    g.setColour (Colours::black.withAlpha (0.65f));
                    g.fillEllipse (r);
                    g.setColour (Colours::white);
                    g.setFont (theme::ui (190.0f, true));
                    g.drawText (String (count), r, Justification::centred, false);
                }
                if (filming)
                {
                    g.setColour (Colour (0xffe5484d));
                    g.fillEllipse (50.0f, 50.0f, 44.0f, 44.0f);
                }
            }
            //== Cropping: every track is shown, and what's left out is dark ==
            // Click a track to leave it out or bring it back (keep dragging to do more), or drag the top and bottom edge.
            bool isHidden (int lane) const
            {
                auto l = scene.lanes();
                return isPositiveAndBelow (lane, (int) l.size()) && hidden.count (l[(size_t) lane]->id) != 0;
            }
            std::pair<int, int> shownRange() const   // the first and last track that stay
            {
                int a = -1, b = -1;
                for (int i = 0; i < (int) scene.lanes().size(); ++i) if (! isHidden (i)) { if (a < 0) a = i; b = i; }
                return { a, b };
            }
            void drawCrop (Graphics& g) const
            {
                auto lanes = scene.lanes();
                for (int i = 0; i < (int) lanes.size(); ++i)
                {
                    if (! isHidden (i)) continue;
                    auto r = reel::laneInFull (scene, i);
                    g.setColour (theme::bg.withAlpha (0.82f));
                    g.fillRect (r);
                    if (r.getHeight() < 40.0f) continue;
                    g.setColour (theme::text.withAlpha (0.8f));
                    g.setFont (theme::ui (jmin (38.0f, r.getHeight() * 0.6f), true));
                    g.drawText (lanes[(size_t) i]->name + "  (left out)", r.withTrimmedLeft (reel::headsWidth), Justification::centred, true);
                }
                auto [a, b] = shownRange();
                if (a < 0) return;
                auto box = reel::laneInFull (scene, a).getUnion (reel::laneInFull (scene, b));
                g.setColour (theme::accent);
                g.drawRect (box, 6.0f);
                for (auto y : { box.getY(), box.getBottom() })
                {
                    auto grip = Rectangle<float> (190.0f, 34.0f).withCentre ({ box.getCentreX(), jlimit (17.0f, (float) reel::height - 17.0f, y) });
                    g.setColour (theme::accent);
                    g.fillRoundedRectangle (grip, 17.0f);
                    g.setColour (theme::bg);
                    for (auto dy : { -5.0f, 5.0f }) g.fillRect (Rectangle<float> (70.0f, 4.0f).withCentre ({ grip.getCentreX(), grip.getCentreY() + dy }));
                }
            }
            enum CropGrab { nothing, topEdge, bottomEdge, paintTracks };
            CropGrab cropGrabAt (Point<float> p) const
            {
                auto n = (int) scene.lanes().size();
                auto [a, b] = shownRange();
                if (a < 0) return nothing;
                auto first = reel::laneInFull (scene, a), last = reel::laneInFull (scene, b);
                auto onGrip = std::abs (p.x - (float) reel::width * 0.5f) < 110.0f;
                auto reach = onGrip ? 34.0f : jmin (24.0f, first.getHeight() * 0.25f);
                auto toTop = std::abs (p.y - first.getY()), toBottom = std::abs (p.y - last.getBottom());
                if (jmin (toTop, toBottom) < reach) return toTop < toBottom ? topEdge : bottomEdge;
                return p.y >= reel::laneInFull (scene, 0).getY() && p.y < reel::laneInFull (scene, n - 1).getBottom() ? paintTracks : nothing;
            }
            int laneAt (float y) const
            {
                auto first = reel::laneInFull (scene, 0);
                return jlimit (0, jmax (0, (int) scene.lanes().size() - 1), (int) std::floor ((y - first.getY()) / first.getHeight()));
            }
            void useCrop (const std::set<uint64>& wanted)
            {
                auto was = hidden;
                hidden = wanted;
                if (shownRange().first < 0) hidden = was;   // one track always stays
                if (hidden == was) return;
                repaint();
                if (onCropped) onCropped();
            }
            void paintLanes (int from, int to)
            {
                auto lanes = scene.lanes();
                auto wanted = hidden;
                for (int i = jmin (from, to); i <= jmax (from, to); ++i)
                    if (hiding) wanted.insert (lanes[(size_t) i]->id); else wanted.erase (lanes[(size_t) i]->id);
                useCrop (wanted);
            }
            void cropDown (Point<float> p)
            {
                cropGrab = scene.lanes().empty() ? nothing : cropGrabAt (p);
                hiddenBefore = hidden;
                if (cropGrab != paintTracks) return;
                lastLane = laneAt (p.y);
                hiding = ! isHidden (lastLane);
                paintLanes (lastLane, lastLane);
            }
            void cropDrag (Point<float> p)
            {
                if (cropGrab == nothing) return;
                if (cropGrab == paintTracks)
                {
                    auto i = laneAt (p.y);
                    if (i != lastLane) paintLanes (lastLane, i);
                    lastLane = i;
                    return;
                }
                // An edge goes to the nearest line between two tracks. What it passes is left out, or comes back.
                hidden.swap (hiddenBefore);
                auto [a, b] = shownRange();
                hidden.swap (hiddenBefore);
                auto lanes = scene.lanes();
                auto first = reel::laneInFull (scene, 0);
                auto line = roundToInt ((p.y - first.getY()) / first.getHeight());
                auto wanted = hiddenBefore;
                if (cropGrab == topEdge)
                {
                    line = jlimit (0, b, line);
                    for (int i = 0; i <= b; ++i) if (i < line) wanted.insert (lanes[(size_t) i]->id); else if (i < a || i == line) wanted.erase (lanes[(size_t) i]->id);
                }
                else
                {
                    line = jlimit (a + 1, (int) lanes.size(), line);
                    for (int i = a; i < (int) lanes.size(); ++i) if (i >= line) wanted.insert (lanes[(size_t) i]->id); else if (i > b || i == line - 1) wanted.erase (lanes[(size_t) i]->id);
                }
                useCrop (wanted);
            }
            bool cropping = false, hiding = true;
            std::set<uint64> hidden, hiddenBefore;
            int lastLane = 0;
            CropGrab cropGrab = nothing;
            std::function<void()> onCropped;

            // The camera: drag it anywhere, or drag its bottom right corner to make it bigger or smaller.
            // Beside the playlist, drag it to the other half.
            enum Grab { none, move, size, swap };
            Point<float> inVideo (Point<float> p) const   { return p * ((float) reel::width / (float) jmax (1, getWidth())); }
            Grab grabAt (Point<float> at) const
            {
                auto& o = scene.options;
                auto p = inVideo (at);
                if (o.camera == reel::CameraPlace::onTop)
                {
                    auto r = reel::cameraOnTop (o);
                    if (p.getDistanceFrom (r.getBottomRight()) < 60.0f) return size;
                    if (r.contains (p)) return move;
                }
                if (o.camera == reel::CameraPlace::beside && (p.y > (float) reel::height * 0.5f) == o.camBelow) return swap;
                return none;
            }
            void mouseMove (const MouseEvent& e) override
            {
                if (cropping)
                {
                    auto c = scene.lanes().empty() ? nothing : cropGrabAt (inVideo (e.position));
                    setMouseCursor (c == topEdge || c == bottomEdge ? MouseCursor::UpDownResizeCursor : c == paintTracks ? MouseCursor::PointingHandCursor : MouseCursor::NormalCursor);
                    return;
                }
                auto what = grabAt (e.position);
                setMouseCursor (what == size ? MouseCursor::BottomRightCornerResizeCursor : what == none ? MouseCursor::PointingHandCursor : MouseCursor::DraggingHandCursor);
            }
            void mouseDown (const MouseEvent& e) override
            {
                cropGrab = nothing;
                if (cropping) { grab = none; cropDown (inVideo (e.position)); return; }
                grab = grabAt (e.position); began = scene.options;
            }
            void mouseDrag (const MouseEvent& e) override
            {
                if (cropping) { if (e.mouseWasDraggedSinceMouseDown()) cropDrag (inVideo (e.position)); return; }
                if (grab == none || ! e.mouseWasDraggedSinceMouseDown()) return;
                auto& o = scene.options;
                auto by = inVideo (e.position) - inVideo (e.mouseDownPosition);
                auto r = reel::cameraOnTop (began);
                if (grab == swap) o.camBelow = inVideo (e.position).y > (float) reel::height * 0.5f;
                if (grab == size)
                {
                    // The top left corner stays where it is
                    auto w = jlimit (200.0f, jmin ((float) reel::width - r.getX(), ((float) reel::height - r.getY()) * 0.75f), r.getWidth() + (by.x + by.y * 0.75f) * 0.5f);
                    o.camSize = w;
                    o.camX = (r.getX() + w * 0.5f) / (float) reel::width;
                    o.camY = (r.getY() + w * 2.0f / 3.0f) / (float) reel::height;
                }
                if (grab == move)
                {
                    // Sticks a little to the middle and to an even margin
                    auto stick = [] (float at, float len, float whole)
                    {
                        for (auto s : { 32.0f, (whole - len) * 0.5f, whole - len - 32.0f }) if (std::abs (at - s) < 18.0f) return s;
                        return jlimit (0.0f, whole - len, at);
                    };
                    auto x = stick (r.getX() + by.x, r.getWidth(), (float) reel::width), y = stick (r.getY() + by.y, r.getHeight(), (float) reel::height);
                    o.camX = (x + r.getWidth() * 0.5f) / (float) reel::width;
                    o.camY = (y + r.getHeight() * 0.5f) / (float) reel::height;
                }
                repaint();
                if (onCameraMoved) onCameraMoved();
            }
            void mouseUp (const MouseEvent& e) override   { grab = none; if (! cropping && ! e.mouseWasDraggedSinceMouseDown() && onClick) onClick(); }
            Grab grab = none;
            reel::Options began;
            std::function<void()> onCameraMoved;
            reel::Scene scene;
            Image camera;
            int count = 0;          // 3, 2, 1 before filming
            bool filming = false;   // a red dot: only here, never in the video
            double now = 0;
            std::function<void()> onClick;
        };

        // The reel over your whole screen
        struct FullView final : public Component
        {
            explicit FullView (Preview& p) : preview (p)
            {
                setOpaque (true);
                setWantsKeyboardFocus (true);
                setTitle ("Capture, full screen");
            }
            ~FullView() override
            {
                auto& d = Desktop::getInstance();
                if (d.getKioskModeComponent() == this) d.setKioskModeComponent (nullptr);
            }
            void open (Rectangle<int> screen)
            {
                setBounds (screen);
                addToDesktop (0);
                setVisible (true);
                Desktop::getInstance().setKioskModeComponent (this, false);
                toFront (true);
                grabKeyboardFocus();
            }
            void paint (Graphics& g) override
            {
                g.fillAll (Colours::black);
                if (preview.scene.song == nullptr) return;
                auto scale = jmin ((float) getWidth() / (float) reel::width, (float) getHeight() / (float) reel::height);
                g.addTransform (AffineTransform::scale (scale).translated (((float) getWidth() - scale * (float) reel::width) * 0.5f,
                                                                          ((float) getHeight() - scale * (float) reel::height) * 0.5f));
                g.reduceClipRegion (0, 0, reel::width, reel::height);
                preview.drawFrame (g);
            }
            void mouseUp (const MouseEvent&) override   { if (onClose) onClose(); }
            bool keyPressed (const KeyPress& k) override
            {
                if (k == KeyPress::escapeKey) { if (onClose) onClose(); return true; }
                if (k == KeyPress::spaceKey)  { if (onSpace) onSpace(); return true; }
                return false;
            }
            Preview& preview;
            std::function<void()> onClose, onSpace;
        };

        class ReelPanel final : public Component, private ChangeListener, private Timer
        {
        public:
            explicit ReelPanel (AppContext& c, bool remember) : ctx (c), remembers (remember)
            {
                load();
                for (auto* e : { &title, &artist })
                {
                    e->setFont (theme::ui (14.0f));
                    e->setIndents (8, 6);
                    e->onTextChange = [this] { titleTyped = titleTyped || title.getText() != songTitle; changed(); };
                    addAndMakeVisible (e);
                }
                title.setTextToShowWhenEmpty ("Song title", theme::dim);
                artist.setTextToShowWhenEmpty ("Artist", theme::dim);
                artist.setText (options.artist, false);

                auto toggle = [this] (ToggleButton& b, const String& text, bool& value, const String& tip)
                {
                    b.setButtonText (text);
                    b.setTooltip (tip);
                    b.setToggleState (value, dontSendNotification);
                    b.onClick = [this, &b, &value] { value = b.getToggleState(); changed(); };
                    addAndMakeVisible (b);
                };
                toggle (showHeader, "Title and artist", options.header, "Shows them at the top of the video");
                toggle (showNames, "Track names", options.names, "Shows each track's name on its clips, and the track list on the left in full screen");
                toggle (showLyrics, "Lyrics", options.lyrics, "Shows the line being sung (lines you pinned in Lyrics)");
                toggle (showWave, "Moving sound bars", options.wave, "Bars that move with the level of the song");
                toggle (showLogo, "KORD logo", options.logo, "The KORD logo, top left");
                toggle (showTint, "Colored background", options.tint, "A glow of your theme's color behind everything. Off: plain dark.");
                toggle (fadeOut, "Fade out at the end", options.fadeOut, "The last second fades out. Leave it off for a video that loops.");

                toggle (mirror, "Mirror", options.mirror, "Like a mirror, the way you see yourself. Off: the way others see you.");
                film.setTooltip ("Counts to 3, plays the part from its start and films you. Or press record in KORD while the camera is on: that's filmed too.");
                film.onClick = [this] { filmPressed(); };
                sync.setRange (-300.0, 300.0, 5.0);
                sync.setValue (options.sync * 1000.0, dontSendNotification);
                sync.setSliderStyle (Slider::LinearHorizontal);
                sync.setTextBoxStyle (Slider::TextBoxRight, true, 62, 22);
                sync.textFromValueFunction = [] (double v) { return String (v > 0 ? "+" : "") + String (roundToInt (v)) + " ms"; };
                sync.updateText();
                sync.setDoubleClickReturnValue (true, 0.0);
                sync.setTooltip ("Moves the camera earlier or later if your lips don't match the sound. Double-click: back to 0.");
                theme::dragOnly (sync);
                sync.onValueChange = [this] { options.sync = sync.getValue() / 1000.0; changed(); };
                takeList.onChange = [this] { takePicked(); };
                for (auto* comp : std::initializer_list<Component*> { &places, &film, &takeList, &sync })
                    addChildComponent (comp);
                for (auto* comp : std::initializer_list<Component*> { &places, &film, &takeList, &sync, &mirror })
                    comp->setVisible (Camera::supported());

                zoom.setRange (1.0, 16.0, 0.5);
                zoom.setSkewFactorFromMidPoint (5.0);
                zoom.setValue (options.barsInView, dontSendNotification);
                zoom.setSliderStyle (Slider::LinearHorizontal);
                zoom.setTextBoxStyle (Slider::TextBoxRight, true, 62, 22);
                zoom.textFromValueFunction = [] (double v) { return String (v, v == std::floor (v) ? 0 : 1) + (v == 1.0 ? " bar" : " bars"); };
                zoom.updateText();
                theme::dragOnly (zoom);
                zoom.onValueChange = [this] { options.barsInView = zoom.getValue(); changed(); };

                strip.onChange = [this] { options.start = strip.start; options.end = strip.end; if (! playing) preview.now = options.start; changed(); };
                preview.onClick = [this] { togglePlay(); };
                preview.onCameraMoved = [this]
                {
                    auto& o = preview.scene.options;
                    options.camX = o.camX; options.camY = o.camY; options.camSize = o.camSize; options.camBelow = o.camBelow;
                };
                preview.onCropped = [this] { options.hidden = preview.hidden; keepCrop(); changed(); };
                crop.setTooltip ("Choose which tracks are in the video. The ones you leave out are still heard.");
                crop.onClick = [this] { setCropping (! preview.cropping); };
                allTracks.setTooltip ("Brings back every track you left out");
                allTracks.onClick = [this] { options.hidden.clear(); keepCrop(); changed(); };
                play.onClick = [this] { togglePlay(); };
                watch.setTooltip ("Watch it over your whole screen. Space plays and stops, Esc or a click closes it.");
                watch.onClick = [this] { openFull(); };
                make.onClick = [this] { if (busy) stopJob = true; else makeVideo(); };
                show.onClick = [this] { if (made.existsAsFile()) made.revealToUser(); };
                make.setColour (TextButton::buttonColourId, theme::accent);
                make.setColour (TextButton::textColourOffId, theme::accent.getPerceivedBrightness() > 0.6f ? Colour (0xff101214) : Colours::white);
                for (auto* comp : std::initializer_list<Component*> { &preview, &strip, &lengths, &layouts, &moves, &rates, &zoom, &play, &watch, &make, &crop, &allTracks })
                    addAndMakeVisible (comp);
                addChildComponent (show);
                setWantsKeyboardFocus (true);

                ctx.session.addChangeListener (this);
                refresh();
                setSize (1000, 822);
                startTimerHz (30);
            }

            ~ReelPanel() override
            {
                fullView.reset();
                stopJob = true;
                stopPlaying();
                endTake();
                camera.reset();
                ctx.session.removeChangeListener (this);
                videoPool.removeAllJobs (true, 20000);
                pool.removeAllJobs (true, 20000);
                save();
            }

            // The song as it is now
            void refresh()
            {
                auto file = ctx.session.getFile();
                auto s = reel::songFrom (ctx.session);
                std::set<String> missing;
                for (auto& l : s.lanes)
                    for (auto& c : l.clips)
                    {
                        auto key = c.file.getFullPathName();
                        if (auto it = peaks.find (key); it != peaks.end()) c.peaks = it->second;
                        else if (c.file.existsAsFile()) missing.insert (key);
                    }
                for (auto& key : missing)
                    if (reading.insert (key).second)
                        pool.addJob ([safe = SafePointer<ReelPanel> (this), key]
                        {
                            auto p = reel::readPeaks (File (key));
                            MessageManager::callAsync ([safe, key, p]
                            {
                                if (safe == nullptr) return;
                                safe->reading.erase (key);
                                safe->peaks[key] = p;
                                if (safe->reading.empty()) safe->refresh();
                            });
                        });

                auto newSong = file != songFile;
                auto savedElsewhere = newSong && songEdit.get() == &ctx.session.getEdit();   // the same song under a new name
                songEdit = &ctx.session.getEdit();
                songFile = file;
                reel::fitWaves (s);
                song = std::make_shared<const reel::Song> (std::move (s));
                strip.song = song;
                if (newSong)
                {
                    loadTakes();
                    if (savedElsewhere) keepCrop();
                    else { setCropping (false); options.hidden = keptCrop(); }
                    songTitle = song->name;
                    titleTyped = false;
                    title.setText (songTitle, false);
                    auto selected = ctx.session.getEdit().getTransport().getLoopRange();
                    if (selected.getLength().inSeconds() >= shortest) setPart (selected.getStart().inSeconds(), selected.getEnd().inSeconds());
                    else setPart (0, 30);
                }
                else if (! titleTyped && songTitle != song->name)   // renamed or saved for the first time
                {
                    songTitle = song->name;
                    title.setText (songTitle, false);
                }
                if (options.end > strip.length()) setPart (options.start, options.end);
                showLyrics.setButtonText (song->lyrics.empty() ? "Lyrics (pin lines first)" : "Lyrics");
                changed();
            }

            void setPart (double from, double to)
            {
                auto len = jlimit (jmin (shortest, strip.length()), strip.length(), to - from);
                options.start = jlimit (0.0, jmax (0.0, strip.length() - len), from);
                options.end = options.start + len;
                strip.start = options.start; strip.end = options.end;
                strip.repaint();
                if (! playing) preview.now = options.start;
            }

            void changed()
            {
                options.title = title.getText().trim();
                options.artist = artist.getText().trim();
                auto shown = options;
                if (preview.cropping) { shown.hidden.clear(); shown.full = shown.names = true; shown.camera = reel::CameraPlace::off; }
                preview.hidden = options.hidden;
                preview.scene = reel::makeScene (song, shown);
                tellCrop();
                if (auto* t = take()) preview.scene.take = *t;
                places.set ((int) options.camera);
                auto cam = options.camera != reel::CameraPlace::off;
                film.setEnabled (cam && ! busy && ! song->lanes.empty());
                film.setButtonText (countUntil != 0 || filmWaiting || (writing && playing) ? "Stop" : "Film");
                takeList.setEnabled (cam && ! busy && ! writing);
                sync.setEnabled (cam); mirror.setEnabled (cam);
                updateCamera();
                showCamera();
                auto len = options.seconds();
                const double fixed[] = { 15, 30, 60, 90 };
                auto lit = -1;
                for (int i = 0; i < 4; ++i) if (std::abs (len - fixed[i]) < 0.02) lit = i;
                if (std::abs (len - strip.length()) < 0.02) lit = 4;
                lengths.set (lit);
                layouts.set (options.full ? 0 : 1);
                // Full screen is the bare playlist: these belong to the other layout.
                for (auto* t : { &showHeader, &showWave, &showLogo, &showTint }) t->setEnabled (! options.full);
                showLyrics.setEnabled (! options.full && ! song->lyrics.empty());
                watch.setEnabled (! busy && ! song->lanes.empty());
                if (fullView != nullptr) fullView->repaint();
                moves.set (options.follow ? 0 : 1);
                rates.set (options.fps == 60 ? 1 : 0);
                zoom.setEnabled (options.follow);
                make.setEnabled (busy || ! song->lanes.empty());
                play.setEnabled (! busy && ! song->lanes.empty());
                repaint();
            }

            //== Which tracks are in it ===============================================
            void setCropping (bool on)
            {
                if (on == preview.cropping) return;
                preview.cropping = on;
                preview.setTooltip (on ? String ("Click a track to leave it out or bring it back. Drag the top or bottom edge to crop.") : Preview::usualTip());
                say (on ? "Click a track to leave it out, or drag the top and bottom edge. You still hear every track." : "");
                changed();
            }
            void tellCrop()
            {
                auto o = options;
                auto left = (int) reel::makeScene (song, o).lanes().size();
                o.hidden.clear();
                auto all = (int) reel::makeScene (song, o).lanes().size();
                crop.setButtonText (preview.cropping ? "Done cropping" : "Crop");
                crop.setToggleState (preview.cropping, dontSendNotification);
                crop.setEnabled (! busy && all > 0);
                allTracks.setButtonText (left == all ? "All tracks are shown" : "Show all (now " + String (left) + " of " + String (all) + ")");
                allTracks.setEnabled (! busy && left != all);
            }
            // Remembered for each session. One that was never saved has no name to remember it by.
            void keepCrop()
            {
                if (ctx.session.isUntitled()) return;
                StringArray ids;
                for (auto id : options.hidden) ids.add (String (id));
                crops.erase (std::remove_if (crops.begin(), crops.end(), [this] (auto& c) { return c.first == songFile.getFullPathName(); }), crops.end());
                if (! ids.isEmpty()) crops.push_back ({ songFile.getFullPathName(), ids.joinIntoString (",") });
                if (crops.size() > 100) crops.erase (crops.begin());
            }
            std::set<uint64> keptCrop() const
            {
                std::set<uint64> out;
                for (auto& [path, ids] : crops)
                    if (! ctx.session.isUntitled() && path == songFile.getFullPathName())
                        for (auto& id : StringArray::fromTokens (ids, ",", {})) out.insert ((uint64) id.getLargeIntValue());
                return out;
            }

            //== Listening ============================================================
            void togglePlay()
            {
                if (countUntil != 0 || filmWaiting) { filmPressed(); return; }   // stops the countdown
                if (playing) { stopPlaying(); return; }
                if (busy || song->lanes.empty()) return;
                if (ctx.session.isRecording()) { say ("Stop recording first."); return; }
                auto& t = ctx.session.getEdit().getTransport();
                ctx.session.stopTransport();
                wasLooping = t.looping.get();
                t.looping = false;
                t.setPosition (te::TimePosition::fromSeconds (options.start));
                t.play (false);
                playing = true;
                playStarted = Time::getMillisecondCounter();
                play.setButtonText ("Stop");
            }
            //== The camera ===========================================================
            const reel::Take* take() const   { return isPositiveAndBelow (chosen, (int) takes.size()) ? &takes[(size_t) chosen] : nullptr; }
            File takesFolder() const         { return songFile.getParentDirectory().getChildFile ("Captures/Camera"); }

            void loadTakes()
            {
                takes.clear();
                if (auto x = parseXML (takesFolder().getChildFile ("Takes.xml")))
                    for (auto* e : x->getChildIterator())
                        if (auto f = takesFolder().getChildFile (File::createLegalFileName (e->getStringAttribute ("file"))); f.existsAsFile())
                            takes.push_back ({ f, e->getDoubleAttribute ("at"), e->getDoubleAttribute ("length") });
                pick ((int) takes.size() - 1);
            }
            void saveTakes()
            {
                XmlElement x ("TAKES");
                for (auto& t : takes)
                {
                    auto* e = x.createNewChildElement ("TAKE");
                    e->setAttribute ("file", t.file.getFileName());
                    e->setAttribute ("at", t.anchor);
                    e->setAttribute ("length", t.length);
                }
                x.writeTo (takesFolder().getChildFile ("Takes.xml"));
            }
            // -1: a new one, with the camera live
            void pick (int index)
            {
                chosen = index;
                reader.reset();
                if (auto* t = take()) reader = TakeReader::open (t->file);
                takeList.clear (dontSendNotification);
                takeList.addItem ("New take (camera on)", 1);
                for (int i = 0; i < (int) takes.size(); ++i)
                {
                    auto from = roundToInt (jmax (0.0, takes[(size_t) i].anchor)), to = roundToInt (takes[(size_t) i].anchor + takes[(size_t) i].length);
                    auto time = [] (int s) { return String (s / 60) + ":" + String (s % 60).paddedLeft ('0', 2); };
                    takeList.addItem (takes[(size_t) i].file.getFileNameWithoutExtension() + "   " + time (from) + " to " + time (to), i + 2);
                }
                if (take() != nullptr) { takeList.addSeparator(); takeList.addItem ("Move this take to the Trash", 10000); }
                takeList.setSelectedId (chosen + 2, dontSendNotification);
            }
            void takePicked()
            {
                auto id = takeList.getSelectedId();
                if (id == 10000)
                {
                    if (auto* t = take())
                    {
                        reader.reset();
                        if (t->file.moveToTrash()) { takes.erase (takes.begin() + chosen); saveTakes(); say ("The take is in the Trash."); }
                        else say ("Couldn't move the take to the Trash.");
                    }
                    pick ((int) takes.size() - 1);
                }
                else if (id > 0) pick (id - 2);
                changed();
            }

            // On only while you look at it live: the light goes off as soon as it isn't needed.
            void updateCamera()
            {
                auto wanted = remembers && Camera::supported() && options.camera != reel::CameraPlace::off && chosen < 0 && ! busy;
                if (! wanted) { if (! writing) camera.reset(); return; }
                if (camera != nullptr || asking || refused) return;
                asking = true;
                Camera::askPermission ([safe = SafePointer<ReelPanel> (this)] (bool yes)
                {
                    if (safe == nullptr) return;
                    safe->asking = false;
                    if (! yes)
                    {
                        safe->refused = true;
                        safe->filmWaiting = false;
                        safe->film.setButtonText ("Film");
                        safe->say ("macOS keeps the camera from KORD. Allow it in System Settings > Privacy & Security > Camera, then open KORD again.");
                        return;
                    }
                    if (safe->options.camera == reel::CameraPlace::off || safe->chosen >= 0) return;
                    String error;
                    safe->camera = Camera::open (error);
                    if (safe->camera == nullptr) { safe->refused = true; safe->filmWaiting = false; safe->film.setButtonText ("Film"); safe->say (error); }
                });
            }

            // The picture that belongs in the preview now. True if it's a new one.
            bool showCamera()
            {
                Image img;
                if (options.camera == reel::CameraPlace::off) {}
                else if (chosen < 0) { if (camera != nullptr) img = camera->latest (pictures); }
                else if (reader != nullptr) img = reader->at (preview.now - take()->anchor - options.sync);
                auto fresh = img != preview.camera;
                preview.camera = img;
                return fresh;
            }

            void filmPressed()
            {
                if (countUntil != 0 || filmWaiting) { countUntil = 0; preview.count = 0; filmWaiting = false; changed(); return; }
                if (playing) { stopPlaying(); return; }
                if (ctx.session.isRecording()) { say ("KORD is recording: with the camera on, that's being filmed already."); return; }
                if (ctx.session.isUntitled()) { say ("Save your session first: takes are kept next to it."); return; }
                setCropping (false);
                refused = false;
                filmWaiting = true;   // until the camera shows something
                if (chosen >= 0) pick (-1);
                say ("Starting the camera...");
                changed();
            }

            // Where the song is, as you hear it now, against the computer's clock
            std::optional<double> clockOffset() const
            {
                auto& t = ctx.session.getEdit().getTransport();
                auto* c = t.getCurrentPlaybackContext();
                if (c == nullptr || ! t.isPlaying()) return {};
                return Camera::hostNow() - c->getAudibleTimelineTime().inSeconds();
            }
            static double middle (std::vector<double> v)
            {
                std::nth_element (v.begin(), v.begin() + (int) v.size() / 2, v.end());
                return v[v.size() / 2];
            }

            void startTake()
            {
                if (camera == nullptr || writing || ctx.session.isUntitled()) return;
                takesFolder().createDirectory();
                for (int n = 1; n == 1 || takeFile.exists(); ++n) takeFile = takesFolder().getChildFile ("Take " + String (n) + ".mp4");
                camera->startTake (takeFile);
                offsets.clear();
                writing = true;
                takeStarted = Time::getMillisecondCounter();
                preview.filming = true;
            }
            void endTake()
            {
                if (! writing) return;
                writing = false;
                preview.filming = false;
                auto footage = camera != nullptr ? camera->finishTake() : std::nullopt;
                if (! footage || offsets.size() < 8) { takeFile.deleteFile(); say ("Too short: nothing was kept."); return; }
                takes.push_back ({ takeFile, footage->first - middle (offsets), footage->last - footage->first });
                saveTakes();
                auto name = takeFile.getFileNameWithoutExtension();
                if (playing || ! ctx.session.isRecording()) { pick ((int) takes.size() - 1); say (name + " is ready. Play it, or film another one."); }
                else { pick (-1); say (name + " is kept."); }
            }

            void tickCamera()
            {
                if (filmWaiting && camera != nullptr && camera->latest (pictures).isValid())
                {
                    filmWaiting = false;
                    countUntil = Time::getMillisecondCounter() + 3000;
                    say ("Get ready...");
                }
                if (countUntil != 0)
                {
                    auto left = (int) (countUntil - Time::getMillisecondCounter());
                    preview.count = left > 0 ? left / 1000 + 1 : 0;
                    if (left <= 0)
                    {
                        countUntil = 0;
                        startTake();
                        togglePlay();
                        if (! playing) endTake(); else say ("Filming. It stops at the end of the part, or press Stop.");
                        changed();
                    }
                }

                // Recording a vocal in KORD with the camera on films it too
                auto recording = ctx.session.isRecording() && ctx.session.getEdit().getTransport().isPlaying();
                if (recording && ! playing && ! writing && camera != nullptr) { startTake(); if (writing) say ("Filming while you record."); changed(); }
                if (! writing) return;
                if (! playing && ! recording) { endTake(); changed(); return; }
                if (Time::getMillisecondCounter() - takeStarted < 400) return;   // the song's clock is settling
                if (auto o = clockOffset())
                {
                    if (offsets.size() > 8 && std::abs (*o - middle (offsets)) > 0.2) { endTake(); changed(); return; }   // it looped or jumped: the next one starts by itself
                    offsets.push_back (*o);
                }
            }

            void openFull()
            {
                if (busy || song->lanes.empty()) return;
                auto* display = Desktop::getInstance().getDisplays().getDisplayForRect (getScreenBounds());
                if (display == nullptr) return;
                setCropping (false);
                fullView = std::make_unique<FullView> (preview);
                fullView->onSpace = [this] { togglePlay(); };
                fullView->onClose = [this]
                {
                    MessageManager::callAsync ([safe = SafePointer<ReelPanel> (this)]
                    {
                        if (safe == nullptr || safe->fullView == nullptr) return;
                        safe->stopPlaying();
                        safe->fullView.reset();
                        safe->grabKeyboardFocus();
                    });
                };
                fullView->open (display->totalArea);
                if (! playing) togglePlay();
            }
            void stopPlaying()
            {
                if (! playing) return;
                playing = false;
                auto& t = ctx.session.getEdit().getTransport();
                if (t.isPlaying()) ctx.session.stopTransport();
                t.looping = wasLooping;
                play.setButtonText ("Play");
                endTake();
                preview.now = options.start; strip.now = -1;
                changed();
                strip.repaint();
            }
            bool keyPressed (const KeyPress& k) override
            {
                if (k == KeyPress::spaceKey) { togglePlay(); return true; }
                return false;
            }

            //== The video ============================================================
            void makeVideo()
            {
                if (ctx.session.isRecording()) { say ("Stop recording first."); return; }
                if (options.camera != reel::CameraPlace::off && take() == nullptr) { say ("Film a take first, or set the camera to Off."); return; }
                countUntil = 0; preview.count = 0; filmWaiting = false;
                setCropping (false);
                stopPlaying();
                ctx.session.stopTransport();
                busy = true; stopJob = false; progress = 0;
                show.setVisible (false);
                make.setButtonText ("Cancel");
                say ("Mixing the sound...");
                changed();
                mixIn = 3;   // a moment, so the window shows it's busy first
            }

            void mixThenDraw()
            {
                refresh();
                auto folder = ctx.session.getFile().getParentDirectory().getChildFile ("Captures");
                folder.createDirectory();
                auto name = options.title.isNotEmpty() ? options.title : ctx.session.isUntitled() ? String ("Untitled") : ctx.session.getFile().getFileNameWithoutExtension();
                auto mp4 = folder.getNonexistentChildFile (File::createLegalFileName (name + " - Capture"), ".mp4", true);
                auto wav = File::createTempFile (".wav");
                auto range = te::TimeRange (te::TimePosition::fromSeconds (options.start), te::TimePosition::fromSeconds (options.end));
                const SafePointer<ReelPanel> safe (this);
                auto mixed = ctx.session.renderPart (wav, range);
                if (safe == nullptr) { wav.deleteFile(); return; }   // KORD was closed meanwhile
                if (! mixed)
                {
                    wav.deleteFile();
                    finished ({}, "Couldn't mix the song. Check the drive has space.");
                    return;
                }
                if (stopJob) { wav.deleteFile(); finished ({}, "Stopped."); return; }
                say ("Drawing the video...");
                videoPool.addJob ([safe = SafePointer<ReelPanel> (this), scene = preview.scene, wav, mp4, stop = &stopJob, done = &progress]
                {
                    String error;
                    auto ok = reel::write (scene, wav, mp4, [&] (float p) { *done = p; return ! stop->load(); }, error);
                    wav.deleteFile();
                    MessageManager::callAsync ([safe, ok, mp4, error] { if (safe != nullptr) safe->finished (ok ? mp4 : File(), error); });
                });
            }

            void finished (const File& f, const String& error)
            {
                busy = false;
                made = f;
                make.setButtonText ("Make the video");
                show.setVisible (f != File());
                say (f != File() ? "Done: " + f.getFileName() : error);
                if (f != File())
                {
                    ctx.showMessage ("Your video is ready: " + f.getFileName() + ", in the Captures folder next to your session.");
                    if (remembers) f.revealToUser();
                }
                changed();
                resized();
            }

            void say (const String& s)   { status = s; repaint(); }

            void timerCallback() override
            {
                if (stale && ! busy && Time::getMillisecondCounter() - staleSince > 150) { stale = false; refresh(); }
                if (mixIn > 0 && --mixIn == 0)
                    // Not from inside a timer: mixing keeps messages going, and a timer would start it again and again.
                    MessageManager::callAsync ([safe = SafePointer<ReelPanel> (this)] { if (safe != nullptr) safe->mixThenDraw(); });
                if (busy) { repaint (footer); return; }
                tickCamera();
                if (! playing)
                {
                    if (options.camera != reel::CameraPlace::off && (showCamera() || preview.count > 0)) preview.repaint();
                    return;
                }
                auto& t = ctx.session.getEdit().getTransport();
                auto now = t.getPosition().inSeconds();
                auto starting = Time::getMillisecondCounter() - playStarted < 400;
                if ((! t.isPlaying() && ! starting) || now >= options.end) { stopPlaying(); return; }
                preview.now = jmax (options.start, now); strip.now = preview.now;
                showCamera();
                strip.repaint();
                if (fullView != nullptr) fullView->repaint(); else preview.repaint();
            }

            void changeListenerCallback (ChangeBroadcaster*) override
            {
                if (! stale) staleSince = Time::getMillisecondCounter();
                stale = true;
            }

            //== Layout ===============================================================
            void paint (Graphics& g) override
            {
                g.fillAll (theme::bg);
                g.setColour (theme::text);
                g.setFont (theme::ui (20.0f, true));
                g.drawText ("Capture", heading.withHeight (26), Justification::centredLeft);
                g.setColour (theme::dim);
                g.setFont (theme::ui (12.5f));
                g.drawText ("A vertical video of KORD playing your song, with the mix as you hear it. Ready for Instagram, TikTok and Shorts.",
                            heading.withTrimmedTop (27).withHeight (18), Justification::centredLeft, true);

                for (auto& [area, caption] : cards)
                {
                    g.setColour (theme::panel);
                    g.fillRoundedRectangle (area.toFloat(), 8.0f);
                    g.setColour (theme::line);
                    g.drawRoundedRectangle (area.toFloat().reduced (0.5f), 8.0f, 1.0f);
                    g.setColour (theme::dim);
                    g.setFont (theme::ui (10.5f, true));
                    g.drawText (caption, area.reduced (14, 0).withHeight (30), Justification::centredLeft);
                }
                if (! cards.empty() && song != nullptr)
                {
                    auto time = [] (double t) { auto s = roundToInt (t); return String (s / 60) + ":" + String (s % 60).paddedLeft ('0', 2); };
                    auto len = options.seconds();
                    auto tooLong = len > 180.5;
                    g.setColour (tooLong ? theme::warn : theme::text);
                    g.setFont (theme::ui (12.0f, true));
                    g.drawText (time (options.start) + " to " + time (options.end) + "   " + String (len, 1) + " s" + (tooLong ? "   too long for Instagram (3 min)" : ""),
                                cards[0].first.reduced (14, 0).withHeight (30), Justification::centredRight);
                }
                if (Camera::supported() && options.camera != reel::CameraPlace::off && cards.size() > 2)
                    if (auto* t = take(); t != nullptr && (t->anchor > options.start + 0.5 || t->anchor + t->length < options.end - 0.5))
                    {
                        g.setColour (theme::warn);
                        g.setFont (theme::ui (12.0f, true));
                        g.drawText ("This take doesn't cover the whole part", cards[2].first.reduced (14, 0).withHeight (30), Justification::centredRight);
                    }
                g.setColour (theme::dim);
                g.setFont (theme::ui (12.5f));
                g.drawText ("Layout", labels[3], Justification::centredLeft);
                g.drawText ("Tracks", labels[4], Justification::centredLeft);
                g.drawText ("Movement", labels[0], Justification::centredLeft);
                g.drawText ("Zoom", labels[1], Justification::centredLeft);
                g.drawText ("Smoothness", labels[2], Justification::centredLeft);

                g.setColour (theme::line);
                g.drawRoundedRectangle (preview.getBounds().toFloat().expanded (1.5f), 4.0f, 1.5f);

                // Footer: what's going on
                auto f = footer;
                if (busy)
                {
                    auto bar = f.removeFromBottom (8).toFloat();
                    g.setColour (theme::raised);
                    g.fillRoundedRectangle (bar, 4.0f);
                    g.setColour (theme::accent);
                    g.fillRoundedRectangle (bar.withWidth (jmax (8.0f, bar.getWidth() * progress.load())), 4.0f);
                }
                g.setColour (busy ? theme::text : theme::dim);
                g.setFont (theme::ui (12.5f));
                g.drawFittedText (busy && progress > 0 ? "Drawing the video... " + String (roundToInt (progress.load() * 100)) + "%" : status, f, Justification::centredLeft, 2, 1.0f);
            }

            void resized() override
            {
                auto r = getLocalBounds().reduced (18, 14);
                heading = r.removeFromTop (50);
                r.removeFromTop (8);
                preview.setBounds (r.removeFromLeft (roundToInt (r.getHeight() * 9.0 / 16.0)));
                r.removeFromLeft (18);
                cards.clear();
                auto card = [&] (int h, const String& caption) { auto a = r.removeFromTop (h); r.removeFromTop (12); cards.push_back ({ a, caption }); return a.reduced (14, 0).withTrimmedTop (31).withTrimmedBottom (12); };

                auto a = card (146, "PART OF THE SONG");
                strip.setBounds (a.removeFromTop (60));
                a.removeFromTop (12);
                lengths.setBounds (a.removeFromTop (28));

                a = card (358, "LOOK");
                auto row = a.removeFromTop (30);
                title.setBounds (row.removeFromLeft (row.getWidth() / 2 - 5)); row.removeFromLeft (10);
                artist.setBounds (row);
                a.removeFromTop (10);
                row = a.removeFromTop (28);
                labels[3] = row.removeFromLeft (82); layouts.setBounds (row);
                a.removeFromTop (8);
                row = a.removeFromTop (28);
                labels[4] = row.removeFromLeft (82); crop.setBounds (row.removeFromLeft ((row.getWidth() - 5) / 2)); row.removeFromLeft (5);
                allTracks.setBounds (row);
                a.removeFromTop (8);
                row = a.removeFromTop (28);
                labels[0] = row.removeFromLeft (82); moves.setBounds (row);
                a.removeFromTop (8);
                row = a.removeFromTop (28);
                labels[1] = row.removeFromLeft (82); zoom.setBounds (row);
                a.removeFromTop (8);
                row = a.removeFromTop (28);
                labels[2] = row.removeFromLeft (82); rates.setBounds (row);
                a.removeFromTop (8);
                ToggleButton* toggles[] = { &showHeader, &showNames, &showLyrics, &showWave, &showLogo, &showTint, &fadeOut };
                for (int i = 0; i < 7; ++i)
                {
                    if (i % 3 == 0) row = a.removeFromTop (30);
                    toggles[i]->setBounds (row.removeFromLeft (row.getWidth() / (3 - i % 3)));
                }

                if (Camera::supported())
                {
                    a = card (112, "CAMERA").withTrimmedTop (-2);
                    places.setBounds (a.removeFromTop (28));
                    a.removeFromTop (8);
                    row = a.removeFromTop (28);
                    film.setBounds (row.removeFromLeft (74)); row.removeFromLeft (8);
                    takeList.setBounds (row.removeFromLeft (190)); row.removeFromLeft (8);
                    mirror.setBounds (row.removeFromLeft (76));
                    sync.setBounds (row);
                }

                auto buttons = r.removeFromBottom (42);
                play.setBounds (buttons.removeFromLeft (84)); buttons.removeFromLeft (8);
                watch.setBounds (buttons.removeFromLeft (108)); buttons.removeFromLeft (8);
                make.setBounds (buttons.removeFromRight (170)); buttons.removeFromRight (8);
                show.setBounds (buttons.removeFromRight (jmin (130, buttons.getWidth())));
                r.removeFromBottom (4);
                footer = r.removeFromBottom (32);
            }

            //== Your settings, for next time ==========================================
            static File settingsFile()   { return paths::appSupport().getChildFile ("Reel.xml"); }
            void load()
            {
                if (! remembers) return;
                if (auto x = parseXML (settingsFile()))
                {
                    options.artist = x->getStringAttribute ("artist");
                    options.follow = x->getBoolAttribute ("follow", true);
                    options.barsInView = jlimit (1.0, 16.0, x->getDoubleAttribute ("bars", 4));
                    options.fps = x->getIntAttribute ("fps", 30) == 60 ? 60 : 30;
                    options.header = x->getBoolAttribute ("header", true);
                    options.names = x->getBoolAttribute ("names", true);
                    options.lyrics = x->getBoolAttribute ("lyrics", true);
                    options.wave = x->getBoolAttribute ("wave", true);
                    options.logo = x->getBoolAttribute ("logo", true);
                    options.camX = (float) jlimit (0.0, 1.0, x->getDoubleAttribute ("camX", options.camX));
                    options.camY = (float) jlimit (0.0, 1.0, x->getDoubleAttribute ("camY", options.camY));
                    options.camSize = (float) jlimit (200.0, 1080.0, x->getDoubleAttribute ("camSize", options.camSize));
                    options.camBelow = x->getBoolAttribute ("camBelow", false);
                    options.mirror = x->getBoolAttribute ("mirror", true);
                    options.sync = jlimit (-0.3, 0.3, x->getDoubleAttribute ("sync", 0));
                    options.tint = x->getBoolAttribute ("tint", false);
                    options.full = x->getBoolAttribute ("full", true);
                    options.fadeOut = x->getBoolAttribute ("fadeOut", false);
                    for (auto* e : x->getChildWithTagNameIterator ("CROP")) crops.push_back ({ e->getStringAttribute ("session"), e->getStringAttribute ("hidden") });
                }
            }
            void save()
            {
                if (! remembers) return;
                XmlElement x ("REEL");
                x.setAttribute ("artist", options.artist);
                x.setAttribute ("follow", options.follow);
                x.setAttribute ("bars", options.barsInView);
                x.setAttribute ("fps", options.fps);
                x.setAttribute ("header", options.header);
                x.setAttribute ("names", options.names);
                x.setAttribute ("lyrics", options.lyrics);
                x.setAttribute ("wave", options.wave);
                x.setAttribute ("logo", options.logo);
                x.setAttribute ("camX", options.camX);
                x.setAttribute ("camY", options.camY);
                x.setAttribute ("camSize", options.camSize);
                x.setAttribute ("camBelow", options.camBelow);
                x.setAttribute ("mirror", options.mirror);
                x.setAttribute ("sync", options.sync);
                x.setAttribute ("tint", options.tint);
                x.setAttribute ("full", options.full);
                x.setAttribute ("fadeOut", options.fadeOut);
                for (auto& [path, ids] : crops)
                {
                    auto* e = x.createNewChildElement ("CROP");
                    e->setAttribute ("session", path);
                    e->setAttribute ("hidden", ids);
                }
                x.writeTo (settingsFile());
            }

            AppContext& ctx;
            const bool remembers;
            reel::Options options;
            std::shared_ptr<const reel::Song> song = std::make_shared<reel::Song>();
            File songFile { File::getSpecialLocation (File::tempDirectory).getChildFile ("no song yet") }, made;
            te::SafeSelectable<te::Edit> songEdit;
            std::vector<std::pair<String, String>> crops;   // session file, the tracks left out
            String songTitle, status;
            bool titleTyped = false, playing = false, wasLooping = false, busy = false, stale = false;
            uint32 playStarted = 0, staleSince = 0;
            int mixIn = 0;
            std::atomic<bool> stopJob { false };
            std::atomic<float> progress { 0 };
            std::map<String, std::shared_ptr<const reel::Peaks>> peaks;
            std::set<String> reading;

            std::unique_ptr<Camera> camera;
            std::unique_ptr<TakeReader> reader;   // of the chosen take
            std::vector<reel::Take> takes;
            std::vector<double> offsets;          // measured while filming; the middle one lines the take up
            File takeFile;
            int chosen = -1, pictures = 0;
            bool asking = false, refused = false, filmWaiting = false, writing = false;
            uint32 countUntil = 0, takeStarted = 0;

            Preview preview;
            PartStrip strip;
            Chips lengths { { "15 s", "30 s", "60 s", "90 s", "Whole song", "Selected part" }, [this] (int i)
            {
                const double fixed[] = { 15, 30, 60, 90 };
                if (i < 4) setPart (options.start, options.start + fixed[i]);
                else if (i == 4) setPart (0, strip.length());
                else
                {
                    auto sel = ctx.session.getEdit().getTransport().getLoopRange();
                    if (sel.getLength().inSeconds() < shortest) say ("Select a part first: right-drag across the bar numbers above the playlist (3 seconds or more).");
                    else setPart (sel.getStart().inSeconds(), sel.getEnd().inSeconds());
                }
                changed();
            } };
            Chips layouts { { "KORD full screen", "Song and playlist" }, [this] (int i) { options.full = i == 0; changed(); } };
            Chips moves { { "Playlist scrolls", "Whole part in view" }, [this] (int i) { options.follow = i == 0; changed(); } };
            Chips rates { { "30 frames a second", "60 frames a second" }, [this] (int i) { options.fps = i == 0 ? 30 : 60; changed(); } };
            Chips places { { "Camera off", "On top of the video", "Next to the playlist" }, [this] (int i)
            {
                refused = false;
                if (i == 0) { countUntil = 0; preview.count = 0; filmWaiting = false; if (writing) stopPlaying(); }
                options.camera = (reel::CameraPlace) i;
                changed();
            } };
            TextButton film { "Film" }, crop { "Crop" }, allTracks;
            ComboBox takeList;
            Slider sync;
            TextEditor title, artist;
            ToggleButton showHeader, showNames, showLyrics, showWave, showLogo, showTint, fadeOut, mirror;
            Slider zoom;
            std::unique_ptr<FullView> fullView;   // after the preview it shows
            TextButton watch { "Full screen" };
            TextButton play { "Play" }, make { "Make the video" }, show { "Show the file" };
            Rectangle<int> heading, footer, labels[5];
            std::vector<std::pair<Rectangle<int>, String>> cards;
            ThreadPool pool { 2 }, videoPool { 1 };   // last: their jobs end before anything above goes
        };

        struct ReelWindow final : public FittedWindow
        {
            explicit ReelWindow (AppContext& c) : FittedWindow ("Capture", theme::bg, DocumentWindow::closeButton)
            {
                setUsingNativeTitleBar (true);
                setContentOwned (new ReelPanel (c, true), true);
                setResizable (false, false);
                fitToScreen ({ getWidth(), getHeight() }, { getWidth(), getHeight() });
            }
            // A video being made goes on; the window comes back when you open it again.
            void closeButtonPressed() override
            {
                auto* p = dynamic_cast<ReelPanel*> (getContentComponent());
                if (p != nullptr && p->busy) { setVisible (false); return; }
                MessageManager::callAsync ([] { closeReel(); });
            }
            static std::unique_ptr<ReelWindow>& instance()   { static std::unique_ptr<ReelWindow> w; return w; }
        };
    }

    void showReel (AppContext& ctx)
    {
        auto& w = ReelWindow::instance();
        if (w == nullptr) w = std::make_unique<ReelWindow> (ctx);
        w->setVisible (true);
        w->toFront (true);
        if (auto* p = w->getContentComponent()) p->grabKeyboardFocus();
    }

    void closeReel()   { ReelWindow::instance().reset(); }

    static void useTake (ReelPanel& p, const reel::Take& t)
    {
        p.takes.clear();
        if (t.file != File()) p.takes.push_back (t);
        p.pick ((int) p.takes.size() - 1);
    }

    File makeReelNow (AppContext& ctx, const reel::Options& o, const reel::Take& t)
    {
        ReelPanel p (ctx, false);
        for (int i = 0; i < 200 && ! p.reading.empty(); ++i) MessageManager::getInstance()->runDispatchLoopUntil (20);
        p.options = o;
        useTake (p, t);
        p.title.setText (o.title, false);
        p.setPart (o.start, o.end);
        p.changed();
        p.make.onClick();
        for (int i = 0; i < 3000 && p.busy; ++i) MessageManager::getInstance()->runDispatchLoopUntil (20);
        return p.made;
    }

    reel::Options dragInReelPreview (AppContext& ctx, const reel::Options& o, Point<float> from, Point<float> to, bool cropping)
    {
        ReelPanel p (ctx, false);
        p.options = o;
        p.changed();
        p.setCropping (cropping);
        auto k = (float) p.preview.getWidth() / (float) reel::width;
        auto event = [&] (Point<float> at, bool dragged)
        {
            return MouseEvent (Desktop::getInstance().getMainMouseSource(), at * k, ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0,
                               &p.preview, &p.preview, Time::getCurrentTime(), from * k, Time::getCurrentTime(), 1, dragged);
        };
        p.preview.mouseDown (event (from, false));
        p.preview.mouseDrag (event (to, true));
        p.preview.mouseUp (event (to, true));
        p.setCropping (false);
        p.changed();   // it has to stay there when anything else changes
        return p.preview.scene.options;
    }

    Image renderReelWindow (AppContext& ctx, const reel::Options& o, const reel::Take& t, bool cropping)
    {
        ReelPanel p (ctx, false);
        for (int i = 0; i < 200 && ! p.reading.empty(); ++i) MessageManager::getInstance()->runDispatchLoopUntil (20);
        p.options = o;
        useTake (p, t);
        p.title.setText (o.title, false);
        p.artist.setText (o.artist, false);
        p.showTint.setToggleState (o.tint, dontSendNotification);
        p.setPart (o.start, o.end);
        p.preview.now = p.strip.now = o.start + o.seconds() * 0.4;
        p.changed();
        p.setCropping (cropping);
        return p.createComponentSnapshot (p.getLocalBounds(), true, 1.5f);
    }
}
