#include "Reel.h"
#include "../Kord/PresetLibrary.h"
#include "LyricsPanel.h"
#include "ChannelStrip.h"
#include "PitchEditor.h"
#include "PsychoacousticZoom.h"
#include "AutomationShapes.h"

namespace mixchive
{
    using namespace juce;

    static const char* colourNames[] = { "Blue", "Teal", "Green", "Yellow", "Orange", "Red", "Pink", "Purple", "Indigo", "Grey" };

    //==========================================================================
    // Automation lanes are stored on the track itself (saved with the session):
    // a list of "pluginItemID|paramID" keys and a show/hide flag.
    namespace lanes
    {
        static const Identifier listProp ("mixchiveLanes"), showProp ("mixchiveShowAutomation");

        StringArray keys (te::Track& t)
        {
            auto k = StringArray::fromTokens (t.state[listProp].toString(), ";", {});
            k.removeEmptyStrings();
            return k;
        }

        void setKeys (te::Track& t, const StringArray& k)   { t.state.setProperty (listProp, k.joinIntoString (";"), nullptr); }
        bool shown (te::Track& t)                           { return (bool) t.state[showProp]; }
        void setShown (te::Track& t, bool s)                { t.state.setProperty (showProp, s, nullptr); }

        String keyFor (te::Plugin& p, te::AutomatableParameter& ap)
        {
            return String ((int64) p.itemID.getRawID()) + "|" + ap.paramID;
        }

        te::AutomatableParameter::Ptr resolve (te::Track& t, const String& key, te::Plugin::Ptr& owner)
        {
            auto id = (uint64_t) key.upToFirstOccurrenceOf ("|", false, false).getLargeIntValue();
            auto paramID = key.fromFirstOccurrenceOf ("|", false, false);
            for (auto p : t.pluginList)
                if (p->itemID.getRawID() == id)
                {
                    owner = p;
                    return p->getAutomatableParameterByID (paramID);
                }
            return {};
        }

        // Shows a lane for this parameter on its track (adding it if needed). False for the master.
        bool ensureLane (te::AutomatableParameter& ap)
        {
            auto* t = ap.getTrack();
            auto* p = ap.getPlugin();
            if (t == nullptr || p == nullptr || ! t->pluginList.contains (p))
                return false;
            auto list = keys (*t);
            list.addIfNotAlreadyThere (keyFor (*p, ap));
            setKeys (*t, list);
            setShown (*t, true);
            return true;
        }

        String volumeKey (te::Track& t)
        {
            for (auto p : t.pluginList)
                if (auto* v = dynamic_cast<te::VolumeAndPanPlugin*> (p))
                    if (auto ap = v->getAutomatableParameterByID ("volume"))
                        return keyFor (*v, *ap);
            return {};
        }

        String pluginLabel (te::Plugin& p, te::Track& t)
        {
            if (dynamic_cast<te::VolumeAndPanPlugin*> (&p) != nullptr) return "Mixer";
            if (auto* s = dynamic_cast<te::AuxSendPlugin*> (&p))     return "Send";
            ignoreUnused (t);
            return p.getName();
        }

        // Every automatable parameter on the channel, grouped by device.
        void buildMenu (te::Track& t, PopupMenu& menu, StringArray& keysOut, SessionController& session)
        {
            PopupMenu mixer;
            for (auto p : t.pluginList)
            {
                if (auto* v = dynamic_cast<te::VolumeAndPanPlugin*> (p))
                    for (auto* ap : v->getAutomatableParameters())
                    {
                        keysOut.add (keyFor (*v, *ap));
                        mixer.addItem (keysOut.size(), ap->getParameterName());
                    }
                if (auto* s = dynamic_cast<te::AuxSendPlugin*> (p))
                    for (auto* ap : s->getAutomatableParameters())
                    {
                        keysOut.add (keyFor (*s, *ap));
                        mixer.addItem (keysOut.size(), "Send to " + session.busName (s->getBusNumber()) + ": " + ap->getParameterName());
                    }
            }
            menu.addSubMenu ("Mixer", mixer);

            for (auto p : session.getInsertsFor (&t))
            {
                PopupMenu sub;
                for (auto* ap : p->getAutomatableParameters())
                {
                    keysOut.add (keyFor (*p, *ap));
                    sub.addItem (keysOut.size(), ap->getParameterName());
                }
                menu.addSubMenu (p->getName(), sub);
            }
        }
    }

    //==========================================================================
    class EditView::Timeline : private Timer
    {
    public:
        explicit Timeline (AppContext& c) : ctx (c) {}
        ~Timeline() override { stopTimer(); }

        static constexpr int colourW = 6, indentW = 14, mainW = 184, insertsW = 150, meterW = 18;
        static constexpr int headerWidth = colourW + indentW + mainW + insertsW + meterW;
        static constexpr int insertsX = colourW + indentW + mainW;
        static constexpr int busHeight = 64, laneHeight = 58, takeHeight = 44;
        int trackHeight = 96;   // small 60 / medium 96 / large 144

        AppContext& ctx;
        double pixelsPerSecond = 28.0;
        double scrollSeconds = 0.0;
        bool snap = true;
        bool showSends = false;
        bool cutTool = false;   // C: click a clip to cut it there. V: back to the pointer.
        std::function<void()> onViewChanged;

        double bpm() const              { return jmax (20.0, ctx.session.getBpm()); }
        double beatSeconds() const      { return 60.0 / bpm(); }
        double barSeconds() const       { return 4.0 * beatSeconds(); }

        float laneX (double seconds) const      { return (float) ((seconds - scrollSeconds) * pixelsPerSecond); }
        double laneTime (float x) const         { return scrollSeconds + x / pixelsPerSecond; }

        double gridUnit() const
        {
            auto unit = pixelsPerSecond * beatSeconds() > 14.0 ? beatSeconds() : barSeconds();
            if (pixelsPerSecond * beatSeconds() > 60.0) unit *= 0.25;   // 1/16 when zoomed in
            return unit;
        }

        double snapped (double t, bool bypass = false) const
        {
            if (! snap || bypass) return jmax (0.0, t);
            auto unit = gridUnit();
            return jmax (0.0, std::round (t / unit) * unit);
        }

        double contentSeconds() const   { return jmax (240.0, ctx.session.getEdit().getLength().inSeconds() + 60.0); }

        // Immediate zoom around a point (trackpad pinch / smooth scrolling: already continuous).
        void zoomAround (double factor, float laneXPos)
        {
            zoomTarget = 0.0;
            auto t = laneTime (laneXPos);
            pixelsPerSecond = jlimit (2.0, 1200.0, pixelsPerSecond * factor);
            scrollSeconds = jmax (0.0, t - laneXPos / pixelsPerSecond);
            scrollTarget = scrollSeconds;
            if (onViewChanged) onViewChanged();
        }

        // Animated zoom (mouse wheel notches, buttons): eases there over ~120 ms, keeping the point
        // under the mouse where it is, like FL Studio.
        void zoomAroundSmooth (double factor, float laneXPos)
        {
            if (zoomTarget <= 0.0) zoomTarget = pixelsPerSecond;
            zoomTarget = jlimit (2.0, 1200.0, zoomTarget * factor);
            anchorX = laneXPos;
            anchorTime = laneTime (laneXPos);
            startTimerHz (60);
        }

        void scrollTo (double seconds)
        {
            scrollSeconds = scrollTarget = jlimit (0.0, contentSeconds(), seconds);
            if (onViewChanged) onViewChanged();
        }

        void scrollBySmooth (double seconds)
        {
            if (! isTimerRunning()) scrollTarget = scrollSeconds;
            scrollTarget = jlimit (0.0, contentSeconds(), scrollTarget + seconds);
            startTimerHz (60);
        }

        // Vertical scrolling of the track list, eased the same way (set by the EditView).
        std::function<int()> getViewY;
        std::function<void (int)> setViewY;
        void scrollVerticalSmooth (int pixels)
        {
            if (getViewY == nullptr) return;
            if (! isTimerRunning() || vTarget < 0) vTarget = getViewY();
            vTarget = jmax (0, vTarget + pixels);
            startTimerHz (60);
        }

        double gridStep() const
        {
            auto step = beatSeconds();
            if (step * pixelsPerSecond > 60.0) step *= 0.25;
            while (step * pixelsPerSecond < 9.0) step *= 2.0;
            return step;
        }

        double labelStepBars() const
        {
            double bars = 1.0;
            while (bars * barSeconds() * pixelsPerSecond < 40.0) bars *= 2.0;
            return bars;
        }

        double playheadSeconds() const  { return ctx.session.getEdit().getTransport().getPosition().inSeconds(); }

    private:
        double zoomTarget = 0.0, anchorTime = 0.0, scrollTarget = 0.0;
        float anchorX = 0.0f;
        int vTarget = -1;

        void timerCallback() override
        {
            bool busy = false;
            constexpr double ease = 0.32;

            if (zoomTarget > 0.0)
            {
                auto logNow = std::log (pixelsPerSecond), logTo = std::log (zoomTarget);
                if (std::abs (logTo - logNow) < 0.002) { pixelsPerSecond = zoomTarget; zoomTarget = 0.0; }
                else { pixelsPerSecond = std::exp (logNow + (logTo - logNow) * ease); busy = true; }
                scrollSeconds = scrollTarget = jmax (0.0, anchorTime - anchorX / pixelsPerSecond);
            }
            else if (std::abs (scrollTarget - scrollSeconds) * pixelsPerSecond > 0.5)
            {
                scrollSeconds += (scrollTarget - scrollSeconds) * ease;
                busy = true;
            }
            else
            {
                scrollSeconds = scrollTarget;
            }

            if (vTarget >= 0 && getViewY != nullptr && setViewY != nullptr)
            {
                auto y = getViewY();
                auto next = std::abs (vTarget - y) <= 1 ? vTarget : y + roundToInt ((vTarget - y) * ease);
                setViewY (next);
                if (getViewY() == y || next == vTarget) vTarget = -1;   // reached it (or hit the end)
                else busy = true;
            }

            if (onViewChanged) onViewChanged();
            if (! busy) stopTimer();
        }

    public:

        struct Row
        {
            enum Kind { kTrack, kBus, kLane, kTake } kind = kTrack;
            int takeIndex = -1;
            ReferenceCountedObjectPtr<te::Track> track;
            int depth = 0, y = 0, h = 0;
            String laneKey;
            te::AutomatableParameter::Ptr param;
            te::Plugin::Ptr laneOwner;
            te::AudioTrack* audio() const { return kind == kTrack ? dynamic_cast<te::AudioTrack*> (this->track.get()) : nullptr; }
        };

        std::vector<Row> layoutRows() const
        {
            std::vector<Row> rows;
            int y = 0;
            for (auto* t : ctx.session.getMixerTracks())
            {
                bool hidden = false;
                for (auto* p = t->getParentFolderTrack(); p != nullptr; p = p->getParentFolderTrack())
                    if (ctx.session.isCollapsed (*p)) hidden = true;
                if (hidden) continue;

                Row r;
                r.track = t;
                r.kind = ctx.session.isBus (*t) ? Row::kBus : Row::kTrack;
                r.depth = t->getTrackDepth();
                r.h = r.kind == Row::kBus ? busHeight : trackHeight;
                r.y = y;
                y += r.h;
                rows.push_back (r);

                // Take lanes under the REC track (one per loop-recording pass)
                if (auto* at = dynamic_cast<te::AudioTrack*> (t); at != nullptr && ctx.session.isRecTrack (*at))
                {
                    int maxTakes = 0;
                    bool laneClips = false;
                    for (auto* c : at->getClips())
                    {
                        maxTakes = jmax (maxTakes, SessionController::takeFiles (*c).size());
                        if (auto lane = SessionController::takeLaneOf (*c); lane >= 0)
                        {
                            laneClips = true;
                            maxTakes = jmax (maxTakes, lane + 1);
                        }
                    }
                    // While loop recording, the pass being sung already has its lane.
                    auto live = ctx.session.liveLoop (*at);
                    if (live.active)
                    {
                        laneClips = true;
                        maxTakes = jmax (maxTakes, live.base + live.passes);
                    }
                    if (! live.active && laneClips && ctx.session.areTakesCollapsed (*at))
                    {
                        Row tr;   // one thin row: "TAKES (n), click to show"
                        tr.kind = Row::kTake;
                        tr.track = t;
                        tr.takeIndex = -2 - maxTakes;
                        tr.h = 24;
                        tr.y = y;
                        y += tr.h;
                        rows.push_back (tr);
                    }
                    else if (maxTakes > 1 || laneClips)
                        for (int k = 0; k < maxTakes; ++k)
                        {
                            Row tr;
                            tr.kind = Row::kTake;
                            tr.track = t;
                            tr.takeIndex = k;
                            tr.h = laneClips ? ctx.session.takeLaneHeight (*at) : takeHeight;
                            tr.y = y;
                            y += tr.h;
                            rows.push_back (tr);
                        }
                }

                if (lanes::shown (*t))
                {
                    for (auto& key : lanes::keys (*t))
                    {
                        Row l;
                        l.kind = Row::kLane;
                        l.track = t;
                        l.depth = r.depth;
                        l.laneKey = key;
                        l.param = lanes::resolve (*t, key, l.laneOwner);
                        if (l.param == nullptr) continue;
                        l.h = laneHeight;
                        l.y = y;
                        y += l.h;
                        rows.push_back (l);
                    }
                }
            }
            return rows;
        }
    };

    //==========================================================================
    // A small text prompt (notes in the ruler)
    static void askText (const String& title, const String& initial, std::function<void (const String&)> onOk)
    {
        auto* aw = new AlertWindow (title, {}, MessageBoxIconType::NoIcon);
        aw->addTextEditor ("text", initial);
        aw->addButton ("OK", 1, KeyPress (KeyPress::returnKey));
        aw->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        aw->enterModalState (true, ModalCallbackFunction::create ([aw, onOk] (int r) { if (r == 1) onOk (aw->getTextEditorContents ("text")); }), true);
    }

    class EditView::Ruler : public Component
    {
    public:
        explicit Ruler (Timeline& t) : tl (t) {}

        void paint (Graphics& g) override
        {
            auto r = getLocalBounds();
            g.setColour (theme::raised);
            g.fillRect (r);
            g.setColour (theme::line);
            g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());

            auto& transport = tl.ctx.session.getEdit().getTransport();
            auto range = transport.getLoopRange();
            if (range.getLength().inSeconds() > 0.0)
            {
                auto x1 = tl.laneX (range.getStart().inSeconds()), x2 = tl.laneX (range.getEnd().inSeconds());
                auto punch = tl.ctx.session.recordOptions.punch;
                auto c = punch ? theme::bad : (transport.looping ? theme::accent : theme::dim);
                // The whole loop stretch is lit, so it's easy to see and to double-click away
                g.setColour (c.withAlpha (transport.looping || punch ? 0.16f : 0.08f));
                g.fillRect (Rectangle<float> (x1, 0.0f, x2 - x1, (float) getHeight()));
                g.setColour (c.withAlpha (transport.looping || punch ? 0.75f : 0.3f));
                g.fillRect (Rectangle<float> (x1, 0.0f, x2 - x1, 6.0f));
                g.fillRect (Rectangle<float> (x1, 0.0f, 1.5f, (float) getHeight()));
                g.fillRect (Rectangle<float> (x2 - 1.5f, 0.0f, 1.5f, (float) getHeight()));
            }

            auto barS = tl.barSeconds();
            auto beatS = tl.beatSeconds();
            auto labelBars = tl.labelStepBars();
            auto first = (int) std::floor (tl.scrollSeconds / barS);
            auto last  = (int) std::ceil (tl.laneTime ((float) getWidth()) / barS);

            g.setFont (theme::mono (11.0f));
            for (int bar = first; bar <= last; ++bar)
            {
                auto x = tl.laneX (bar * barS);
                bool labelled = std::fmod ((double) bar, labelBars) == 0.0;

                g.setColour (labelled ? theme::dim : theme::line.brighter (0.2f));
                g.drawVerticalLine ((int) x, labelled ? 8.0f : (float) getHeight() - 9.0f, (float) getHeight());

                if (labelled)
                {
                    g.setColour (theme::text.withAlpha (0.85f));
                    g.drawText (String (bar + 1), (int) x + 4, 8, 40, 14, Justification::centredLeft);
                }

                if (beatS * tl.pixelsPerSecond > 12.0)
                    for (int b = 1; b < 4; ++b)
                    {
                        g.setColour (theme::line);
                        g.drawVerticalLine ((int) tl.laneX (bar * barS + b * beatS), (float) getHeight() - 5.0f, (float) getHeight());
                    }
            }

            // Session notes: a flag with the text, at the top of the ruler
            noteHits.clear();
            g.setFont (theme::ui (9.5f, true));
            for (auto& n : tl.ctx.session.getNotes())
            {
                auto x = tl.laneX (n.time);
                if (x < -150 || x > (float) getWidth()) { noteHits.add ({}); continue; }
                auto text = n.text.length() > 28 ? n.text.substring (0, 27) + String (CharPointer_UTF8 ("\xe2\x80\xa6")) : n.text;
                auto w = jmin (170.0f, GlyphArrangement::getStringWidth (g.getCurrentFont(), text) + 10.0f);
                Rectangle<float> pill (x + 1.0f, 1.0f, w, 12.0f);
                g.setColour (theme::warn);
                g.fillRect (Rectangle<float> (x - 0.5f, 0.0f, 1.5f, (float) getHeight()));
                g.setColour (theme::warn.withAlpha (0.85f));
                g.fillRoundedRectangle (pill, 3.0f);
                g.setColour (theme::warn.getPerceivedBrightness() > 0.55f ? Colour (0xff111316) : Colours::white);
                g.drawText (text, pill.reduced (4.0f, 0.0f), Justification::centredLeft, true);
                noteHits.add (pill.toNearestInt().expanded (3, 2).withLeft ((int) x - 4));
            }

            auto px = tl.laneX (tl.playheadSeconds());
            Path tri;
            tri.addTriangle (px - 6.0f, (float) getHeight() - 12.0f, px + 6.0f, (float) getHeight() - 12.0f, px, (float) getHeight());
            g.setColour (tl.ctx.session.isRecording() ? theme::bad : theme::playhead);
            g.fillPath (tri);
        }

        // Click: move the playhead. Right-click (or Shift) and drag: make a loop over that stretch.
        // With a loop there already, right-drag moves only the end nearest to the mouse (Shift: a new loop).
        // Double-click inside the loop: remove it.
        void mouseDown (const MouseEvent& e) override
        {
            onNote = -1;
            for (int i = 0; i < noteHits.size(); ++i)
                if (noteHits[i].contains (e.getPosition())) onNote = i;
            if (onNote >= 0 && ! e.mods.isShiftDown())
            {
                showNoteMenu (onNote, tl.laneTime ((float) e.x));
                return;
            }
            dragStart = tl.snapped (tl.laneTime ((float) e.x), e.mods.isAltDown());
            makingLoop = e.mods.isPopupMenu() || e.mods.isShiftDown();
            movingEnd = false;
            if (auto range = tl.ctx.session.getEdit().getTransport().getLoopRange();
                makingLoop && ! e.mods.isShiftDown() && range.getLength().inSeconds() > 0.0)
            {
                // The far end stays where it is and the near one follows the mouse.
                auto t = tl.laneTime ((float) e.x);
                auto a = range.getStart().inSeconds(), b = range.getEnd().inSeconds();
                dragStart = std::abs (t - a) < std::abs (t - b) ? b : a;
                movingEnd = true;
            }
            if (! makingLoop)
                mouseDrag (e);
        }

        void mouseDoubleClick (const MouseEvent& e) override
        {
            auto& transport = tl.ctx.session.getEdit().getTransport();
            auto range = transport.getLoopRange();
            auto t = tl.laneTime ((float) e.x);
            if (range.getLength().inSeconds() > 0.0 && t >= range.getStart().inSeconds() && t <= range.getEnd().inSeconds())
            {
                transport.looping = false;
                transport.setLoopRange ({});
                tl.ctx.showMessage ("Loop removed.");
                repaint();
                if (tl.onViewChanged) tl.onViewChanged();
            }
        }

        void mouseUp (const MouseEvent& e) override
        {
            if (onNote >= 0) { onNote = -1; return; }
            if (makingLoop && e.mods.isPopupMenu() && e.getDistanceFromDragStart() <= 3)
            {
                makingLoop = false;
                showNoteMenu (-1, tl.laneTime ((float) e.x));
                return;
            }
            if (makingLoop && e.getDistanceFromDragStart() > 3)
            {
                auto range = tl.ctx.session.getEdit().getTransport().getLoopRange();
                tl.ctx.showMessage ("Loop " + String (range.getStart().inSeconds() / tl.barSeconds() + 1.0, 2) + " to "
                                    + String (range.getEnd().inSeconds() / tl.barSeconds() + 1.0, 2)
                                    + " (bars). Double-click it in the ruler to remove it.");
            }
            makingLoop = false;
        }

        void mouseDrag (const MouseEvent& e) override
        {
            if (onNote >= 0) return;
            auto t = tl.snapped (tl.laneTime ((float) e.x), e.mods.isAltDown());
            auto& transport = tl.ctx.session.getEdit().getTransport();

            if (makingLoop && e.getDistanceFromDragStart() <= 3)
                return;

            if (makingLoop)
            {
                if (movingEnd && std::abs (t - dragStart) < 0.01)
                    return;   // never down to nothing: that would lose the selection
                transport.setLoopRange ({ te::TimePosition::fromSeconds (jmin (dragStart, t)), te::TimePosition::fromSeconds (jmax (dragStart, t)) });
                if (! tl.ctx.session.recordOptions.punch)
                    transport.looping = true;
            }
            else
            {
                transport.setPosition (te::TimePosition::fromSeconds (t));
            }
            repaint();
        }

        void mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w) override
        {
            if (w.isSmooth) tl.zoomAround (std::exp (w.deltaY * 1.6), (float) e.x);
            else            tl.zoomAroundSmooth (w.deltaY > 0 ? 1.3 : 1.0 / 1.3, (float) e.x);
        }

        void updatePlayhead()
        {
            auto x = (int) tl.laneX (tl.playheadSeconds());
            if (x != lastX)
            {
                repaint (lastX - 8, 0, 16, getHeight());
                repaint (x - 8, 0, 16, getHeight());
                lastX = x;
            }
        }

        // Right-click in the ruler (no drag): add a note here. Click a note: edit, move or delete it.
        void showNoteMenu (int index, double at)
        {
            auto& s = tl.ctx.session;
            PopupMenu m;
            auto notes = s.getNotes();
            if (isPositiveAndBelow (index, (int) notes.size()))
            {
                m.addSectionHeader ("NOTE: " + notes[(size_t) index].text.substring (0, 40));
                m.addItem (2, "Edit the note...");
                m.addItem (3, "Move the playhead here");
                m.addItem (4, "Delete the note");
                m.addSeparator();
            }
            m.addItem (1, "Add a note here...  (e.g. \"redo this line\")");
            m.addItem (5, "Add a note at the playhead...");
            SafePointer<Ruler> safe (this);
            m.showMenuAsync (PopupMenu::Options(), [safe, index, at, notes] (int r)
            {
                if (safe == nullptr || r == 0) return;
                auto& tl = safe->tl;
                auto& s = tl.ctx.session;
                auto refresh = [safe] { if (safe != nullptr) { safe->repaint(); if (safe->tl.onViewChanged) safe->tl.onViewChanged(); } };
                if (r == 1 || r == 5)
                {
                    auto when = r == 1 ? at : tl.playheadSeconds();
                    askText ("Note at " + String (when / tl.barSeconds() + 1.0, 2) + " (bars)", {}, [&s, when, refresh] (const String& t) { s.addNote (when, t); refresh(); });
                }
                if (r == 2) askText ("Edit note", notes[(size_t) index].text, [&s, index, refresh] (const String& t) { s.editNote (index, t); refresh(); });
                if (r == 3) s.getEdit().getTransport().setPosition (te::TimePosition::fromSeconds (notes[(size_t) index].time));
                if (r == 4) { s.removeNote (index); refresh(); }
            });
        }

    private:
        Array<Rectangle<int>> noteHits;
        int onNote = -1;
        bool movingEnd = false;   // right-drag with a loop already there
        bool makingLoop = false;
        Timeline& tl;
        double dragStart = 0;
        int lastX = -100;
    };


    //==========================================================================
    // The arrangement: one coloured block per section (marker to the next marker) under the ruler.
    // Click: jump there. Drag a section's left edge: move its marker. Double-click: rename (or add a
    // marker on empty space). Right-click: loop, copy, move or delete the whole section.
    class EditView::SectionStrip : public Component
    {
    public:
        explicit SectionStrip (Timeline& t) : tl (t) { setRepaintsOnMouseActivity (false); }

        static Colour colourFor (const String& name)
        {
            auto n = name.toLowerCase();
            if (n.contains ("hook") || n.contains ("chorus") || n.contains ("drop")) return theme::accent;
            if (n.contains ("pre"))                                                  return theme::warn;
            if (n.contains ("verse"))                                                return theme::good;
            if (n.contains ("bridge") || n.contains ("break"))                       return theme::bad;
            return theme::dim;
        }

        void paint (Graphics& g) override
        {
            auto& s = tl.ctx.session;
            g.setColour (theme::panel);
            g.fillAll();
            auto markers = s.getMarkers();
            if (markers.empty())
            {
                g.setColour (theme::dim.withAlpha (0.8f));
                g.setFont (theme::ui (11.0f));
                g.drawText ("Sections: press M at the playhead (or double-click here) to mark Intro, Verse, Hook...",
                            getLocalBounds().reduced (8, 0), Justification::centredLeft);
            }
            for (int i = 0; i < (int) markers.size(); ++i)
            {
                auto range = s.sectionRange (i);
                auto x1 = tl.laneX (range.getStart().inSeconds()), x2 = tl.laneX (range.getEnd().inSeconds());
                if (x2 < 0.0f || x1 > (float) getWidth()) continue;
                auto box = Rectangle<float> (x1, 1.0f, x2 - x1, (float) getHeight() - 2.0f);
                auto c = colourFor (markers[(size_t) i].name);
                g.setColour (c.withAlpha (i == hovered ? 0.42f : 0.28f));
                g.fillRect (box.withTrimmedRight (1.0f));
                g.setColour (c);
                g.fillRect (box.withWidth (2.0f));
                g.setColour (theme::text);
                g.setFont (theme::ui (11.5f, true));
                auto textBox = box.withTrimmedLeft (6.0f).toNearestInt();
                if (textBox.getX() < 4) textBox.setLeft (4);   // keep the name readable when scrolled
                g.drawText (markers[(size_t) i].name, textBox, Justification::centredLeft, true);
            }
            g.setColour (theme::line);
            g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());
        }

        int markerEdgeAt (float x)
        {
            auto markers = tl.ctx.session.getMarkers();
            for (int i = (int) markers.size(); --i >= 0;)
                if (std::abs (tl.laneX (markers[(size_t) i].time) - x) < 5.0f) return i;
            return -1;
        }

        void mouseMove (const MouseEvent& e) override
        {
            setMouseCursor (markerEdgeAt ((float) e.x) >= 0 ? MouseCursor::LeftRightResizeCursor : MouseCursor::NormalCursor);
            auto h = tl.ctx.session.sectionAt (tl.laneTime ((float) e.x));
            if (h != hovered) { hovered = h; repaint(); }
        }
        void mouseExit (const MouseEvent&) override   { hovered = -1; repaint(); }

        void mouseDown (const MouseEvent& e) override
        {
            auto& s = tl.ctx.session;
            auto t = tl.laneTime ((float) e.x);
            dragging = -1;
            if (e.mods.isPopupMenu()) { showMenu (s.sectionAt (t), tl.snapped (t)); return; }
            dragging = markerEdgeAt ((float) e.x);
            if (dragging >= 0)
            {
                s.beginAction ("Move marker");
                return;
            }
            auto i = s.sectionAt (t);
            if (i >= 0)
                s.getEdit().getTransport().setPosition (s.sectionRange (i).getStart());
        }

        void mouseDrag (const MouseEvent& e) override
        {
            if (dragging < 0) return;
            auto t = tl.snapped (tl.laneTime ((float) e.x), e.mods.isAltDown());
            auto& s = tl.ctx.session;
            auto markers = s.getMarkers();
            if (! isPositiveAndBelow (dragging, (int) markers.size())) return;
            // Stay between the neighbours, so the order (and the index being dragged) never changes.
            auto lo = dragging > 0 ? markers[(size_t) dragging - 1].time + 0.05 : 0.0;
            auto hi = (size_t) dragging + 1 < markers.size() ? markers[(size_t) dragging + 1].time - 0.05 : 1.0e9;
            s.moveMarker (dragging, jlimit (lo, hi, t));
            repaint();
        }

        void mouseUp (const MouseEvent&) override   { dragging = -1; }

        void mouseDoubleClick (const MouseEvent& e) override
        {
            auto& s = tl.ctx.session;
            auto t = tl.laneTime ((float) e.x);
            auto i = s.sectionAt (t);
            // On a section: rename it. On empty space (before the first or after the last): add a marker.
            if (i >= 0 && markerEdgeAt ((float) e.x) < 0 && t < s.sectionRange (i).getEnd().inSeconds())
            {
                rename (i);
                return;
            }
            s.beginAction ("Add marker");
            auto idx = s.addMarker (tl.snapped (t));
            tl.ctx.showMessage ("Added \"" + s.getMarkers()[(size_t) jmax (0, idx)].name + "\". Double-click it to rename; right-click to copy or move the section.");
        }

        void rename (int index)
        {
            auto& s = tl.ctx.session;
            auto markers = s.getMarkers();
            if (! isPositiveAndBelow (index, (int) markers.size())) return;
            auto* w = new AlertWindow ("Rename section", {}, MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", markers[(size_t) index].name, "Name:");
            w->addButton ("Rename", 1, KeyPress (KeyPress::returnKey));
            w->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
            SafePointer<SectionStrip> safe (this);
            w->enterModalState (true, ModalCallbackFunction::create ([safe, w, index] (int r)
            {
                if (safe == nullptr || r != 1) return;
                safe->tl.ctx.session.beginAction ("Rename section");
                safe->tl.ctx.session.renameMarker (index, w->getTextEditorContents ("name"));
            }), true);
        }

        void showMenu (int index, double clickTime)
        {
            auto& s = tl.ctx.session;
            auto markers = s.getMarkers();
            PopupMenu m;
            m.addItem (1, "Add a marker here (bar " + s.barLabel (clickTime).upToFirstOccurrenceOf (".", false, false) + ")");
            if (index >= 0)
            {
                auto name = markers[(size_t) index].name;
                auto range = s.sectionRange (index);
                m.addSeparator();
                m.addSectionHeader (name);
                m.addItem (2, "Loop this section");
                m.addItem (3, "Rename...");
                PopupMenu names;
                StringArray presets { "Intro", "Verse", "Pre-hook", "Hook", "Bridge", "Breakdown", "Outro" };
                for (int k = 0; k < presets.size(); ++k) names.addItem (300 + k, presets[k]);
                m.addSubMenu ("Name it", names);

                PopupMenu copyTo, moveTo;
                auto bounds = s.sectionBoundaries();
                for (int k = 0; k < bounds.size(); ++k)
                {
                    auto b = bounds[k];
                    String label;
                    for (auto& mk : markers) if (std::abs (mk.time - b) < 0.001) label = "before \"" + mk.name + "\"";
                    if (label.isEmpty()) label = "at the end";
                    label << "  (bar " << s.barLabel (b).upToFirstOccurrenceOf (".", false, false) << ")";
                    copyTo.addItem (1000 + k, label, b <= range.getStart().inSeconds() + 0.001 || b >= range.getEnd().inSeconds() - 0.001);
                    auto isOwnEdge = std::abs (b - range.getStart().inSeconds()) < 0.001 || std::abs (b - range.getEnd().inSeconds()) < 0.001;
                    moveTo.addItem (2000 + k, label, ! isOwnEdge && (b < range.getStart().inSeconds() || b > range.getEnd().inSeconds()));
                }
                m.addSubMenu ("Copy section to", copyTo);
                m.addSubMenu ("Move section to", moveTo);
                m.addItem (4, "Duplicate (copy right after itself)");
                m.addSeparator();
                m.addItem (5, "Delete section (everything after moves up)");
                m.addItem (6, "Remove marker only");
            }

            SafePointer<SectionStrip> safe (this);
            m.showMenuAsync (PopupMenu::Options(), [safe, index, clickTime] (int r)
            {
                if (safe == nullptr || r == 0) return;
                auto& ctx = safe->tl.ctx;
                auto& s = ctx.session;
                String msg;
                auto bounds = s.sectionBoundaries();
                auto range = index >= 0 ? s.sectionRange (index) : te::TimeRange();
                if (r == 1) { s.beginAction ("Add marker"); s.addMarker (clickTime); }
                if (r == 2)
                {
                    auto& transport = s.getEdit().getTransport();
                    transport.setLoopRange (range);
                    transport.looping = true;
                    transport.setPosition (range.getStart());
                    ctx.showMessage ("Looping \"" + s.getMarkers()[(size_t) index].name + "\".");
                }
                if (r == 3) safe->rename (index);
                if (r >= 300 && r < 310)
                {
                    StringArray presets { "Intro", "Verse", "Pre-hook", "Hook", "Bridge", "Breakdown", "Outro" };
                    auto name = presets[r - 300];
                    if (name == "Verse")   // number the verses
                    {
                        int count = 1;
                        auto all = s.getMarkers();
                        for (int k = 0; k < index && k < (int) all.size(); ++k)
                            if (all[(size_t) k].name.startsWithIgnoreCase ("Verse")) ++count;
                        name << " " << count;
                    }
                    s.beginAction ("Rename section");
                    s.renameMarker (index, name);
                }
                if (r == 4) { s.beginAction ("Duplicate section"); s.copySection (index, range.getEnd().inSeconds(), msg); }
                if (r == 5) { s.beginAction ("Delete section"); s.deleteSection (index, msg); }
                if (r == 6) { s.beginAction ("Remove marker"); s.removeMarker (index); }
                if (r >= 1000 && r < 2000 && r - 1000 < bounds.size())
                {
                    s.beginAction ("Copy section");
                    s.copySection (index, bounds[r - 1000], msg);
                }
                if (r >= 2000 && r - 2000 < bounds.size())
                {
                    s.beginAction ("Move section");
                    s.moveSection (index, bounds[r - 2000], msg);
                }
                if (msg.isNotEmpty()) ctx.showMessage (msg + "  (Cmd+Z undoes it.)");
                if (safe != nullptr) safe->repaint();
            });
        }

        static constexpr int height = 20;
        Timeline& tl;
        int hovered = -1, dragging = -1;
    };

    //==========================================================================
    // Take lanes: the menu on every lane header, and the Trash.
    static bool takeCompMode = true;   // click/drag on a take's waveform comps it (off: moves it)

    void confirmEmptyTrash (AppContext& ctx)
    {
        int64 bytes = 0;
        auto n = ctx.session.trashFileCount (&bytes);
        if (n == 0) { ctx.showMessage ("The Trash folder is already empty."); return; }
        AlertWindow::showOkCancelBox (MessageBoxIconType::WarningIcon, "Empty the Trash?",
            "Delete " + String (n) + " file" + (n == 1 ? "" : "s") + " (" + File::descriptionOfSizeInBytes (bytes) + ") in this project's Trash folder for good?\n\n"
            "These are takes you deleted. This can't be undone, and Cmd+Z can't bring those takes back afterwards.",
            "Delete for good", "Cancel", nullptr,
            ModalCallbackFunction::create ([&ctx, n] (int r)
            {
                if (r == 0) return;
                ctx.showMessage (ctx.session.emptyTrash() ? "Trash emptied: " + String (n) + " file" + (n == 1 ? "" : "s") + " deleted."
                                                          : "Couldn't delete everything in the Trash folder.");
            }));
    }

    static void renameTakeLane (AppContext& ctx, te::AudioTrack::Ptr rec, int lane)
    {
        auto* aw = new AlertWindow ("Rename take", "A name for this take lane, e.g. \"good energy\".", MessageBoxIconType::NoIcon);
        aw->addTextEditor ("name", ctx.session.laneName (*rec, lane));
        aw->addButton ("OK", 1, KeyPress (KeyPress::returnKey));
        aw->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        aw->enterModalState (true, ModalCallbackFunction::create ([&ctx, rec, lane, aw] (int r)
        {
            if (r == 1) ctx.session.setLaneName (*rec, lane, aw->getTextEditorContents ("name"));
        }), true);
    }

    static void showTakesMenu (AppContext& ctx, te::AudioTrack::Ptr rec, int lane, Component* anchor)
    {
        auto& s = ctx.session;
        PopupMenu m;
        if (lane >= 0)
        {
            m.addSectionHeader (s.laneName (*rec, lane).toUpperCase());
            m.addItem (1, "Use this take (the others are muted where it is)");
            m.addItem (2, s.isLaneMuted (*rec, lane) ? "Unmute this take" : "Mute this take");
            m.addItem (3, s.soloedLane (*rec) == lane ? "Stop soloing" : "Solo: hear only this take");
            m.addItem (4, "Rename...");
            m.addSeparator();
        }
        m.addSectionHeader ("ALL TAKES");
        m.addItem (10, "Split all takes at phrases (one piece per line)");
        m.addItem (11, "Take shootout on the loop (the next take every pass)");
        m.addItem (12, "Score the takes and suggest the best comp");

        PopupMenu flat, flatClear;
        Array<te::AudioTrack*> targets;
        for (auto* t : s.getTracks())
            if (! s.isRecTrack (*t) && ! s.isReturn (*t))
            {
                targets.add (t);
                flat.addItem (100 + targets.size() - 1, t->getName());
                flatClear.addItem (300 + targets.size() - 1, t->getName());
            }
        m.addSubMenu ("Flatten the comp to (keep the lanes)", flat, ! targets.isEmpty());
        m.addSubMenu ("Flatten the comp to (and clear the lanes)", flatClear, ! targets.isEmpty());
        m.addSeparator();
        m.addItem (20, "Click/drag on a take comps it (off: moves it)", true, takeCompMode);
        m.addItem (21, s.areTakesCollapsed (*rec) ? "Show the take lanes" : "Hide the take lanes");
        PopupMenu heights;
        auto h = s.takeLaneHeight (*rec);
        heights.addItem (30, "Small", true, h == 32);
        heights.addItem (31, "Medium", true, h == 44);
        heights.addItem (32, "Tall", true, h == 70);
        heights.addItem (33, "Extra tall", true, h == 100);
        m.addSubMenu ("Lane height", heights);
        m.addSeparator();
        m.addItem (40, "Delete unused (muted) takes");
        int64 bytes = 0;
        auto n = s.trashFileCount (&bytes);
        m.addItem (41, n > 0 ? "Empty the Trash folder (" + String (n) + " file" + (n == 1 ? "" : "s") + ", " + File::descriptionOfSizeInBytes (bytes) + ")..."
                             : String ("Empty the Trash folder (empty)"), n > 0);

        m.showMenuAsync (PopupMenu::Options().withTargetComponent (anchor), [&ctx, rec, lane, targets] (int r)
        {
            auto& s = ctx.session;
            if (r == 0) return;
            if (r == 1) { s.useLane (*rec, lane); ctx.showMessage (s.laneName (*rec, lane) + " plays; the other takes are muted where it is."); }
            if (r == 2) s.setLaneMuted (*rec, lane, ! s.isLaneMuted (*rec, lane));
            if (r == 3) s.soloLane (*rec, lane);
            if (r == 4) renameTakeLane (ctx, rec, lane);
            if (r == 10)
            {
                auto lines = s.splitTakesAtPhrases (*rec);
                ctx.showMessage (lines > 0 ? "Takes cut into " + String (lines) + " lines at the pauses. Click a line on any take to use it there."
                                           : "No clear pauses found to cut at (they need about 0.2 s of quiet in most takes).");
            }
            if (r == 11) s.startShootout (*rec);
            if (r == 12)
            {
                ctx.showMessage ("Scoring takes...");
                String summary;
                auto lines = s.suggestComp (*rec, summary);
                ctx.showMessage (lines > 0 ? "Suggested comp over " + String (lines) + " lines (" + summary + "). Each piece shows its score. Click any line to change it; Cmd+Z undoes."
                                           : "Nothing to score yet.");
            }
            if ((r >= 100 && r < 300) || r >= 300)
            {
                auto clear = r >= 300;
                auto i = r - (clear ? 300 : 100);
                if (isPositiveAndBelow (i, targets.size()))
                {
                    String error;
                    auto made = s.flattenComp (*rec, *targets[i], clear, error);
                    ctx.showMessage (made != nullptr ? "Comp flattened to one clip on " + targets[i]->getName() + (clear ? "; the lanes there are cleared." : ".")
                                                       + (error.isNotEmpty() ? " " + error : String())
                                                     : error);
                }
            }
            if (r == 20) takeCompMode = ! takeCompMode;
            if (r == 21) s.setTakesCollapsed (*rec, ! s.areTakesCollapsed (*rec));
            if (r >= 30 && r <= 33) s.setTakeLaneHeight (*rec, r == 30 ? 32 : r == 31 ? 44 : r == 32 ? 70 : 100);
            if (r == 40) { String summary; s.deleteUnusedTakes (*rec, summary); ctx.showMessage (summary + " Cmd+Z brings them back (until you empty the Trash)."); }
            if (r == 41) confirmEmptyTrash (ctx);
        });
    }

    //==========================================================================
    class EditView::TrackHeader : public Component, private Timer
    {
    public:
        TrackHeader (AppContext& c, Timeline& t, const Timeline::Row& row, int number)
            : ctx (c), tl (t), track (row.track), kind (row.kind), depth (row.depth), trackNumber (number),
              laneKey (row.laneKey), param (row.param), laneOwner (row.laneOwner)
        {
            if (kind == Timeline::Row::kLane)
            {
                buildLaneHeader();
                return;
            }
            if (kind == Timeline::Row::kTake)
            {
                takeIndex = row.takeIndex;
                buildTakeHeader();
                return;
            }

            isBus = kind == Timeline::Row::kBus;
            isReturn = ! isBus && ctx.session.isReturn (*track);
            auto* audio = dynamic_cast<te::AudioTrack*> (track.get());

            name.setText (isBus ? track->getName().toUpperCase() : track->getName(), dontSendNotification);
            name.setFont (theme::ui (isBus ? 12.5f : 13.5f, true));
            name.setColour (Label::textColourId, theme::text);
            name.setEditable (false, true);
            name.setInterceptsMouseClicks (false, false);
            name.setMinimumHorizontalScale (0.7f);
            name.onTextChange = [this] { ctx.session.beginAction(); track->setName (name.getText()); ctx.session.notifyChanged(); };

            // R: record arm (right-click: choose input). I: input monitoring.
            record.setClickingTogglesState (false);
            record.setColour (TextButton::buttonOnColourId, theme::bad);
            record.setTooltip ("Record arm. Right-click to choose the input.");
            monitor.setColour (TextButton::buttonOnColourId, theme::good);
            monitor.setTooltip ("Hear yourself through this track's plugins. Lit = you hear the input now. "
                                "Auto (default): while the track is armed. Right-click: Auto / Always / Off.");
            if (audio != nullptr && ! isReturn)
            {
                record.setToggleState (ctx.session.isArmed (*audio), dontSendNotification);
                monitor.setToggleState (ctx.session.isMonitoring (*audio), dontSendNotification);
                record.onClick = [this]
                {
                    auto* a = dynamic_cast<te::AudioTrack*> (track.get());
                    if (ModifierKeys::currentModifiers.isPopupMenu()) { showInputMenu (false); return; }
                    if (ctx.session.getInputFor (*a).isEmpty())
                    {
                        showInputMenu (true);   // no input yet: pick one, then arm
                        return;
                    }
                    ctx.session.setArmed (*a, ! ctx.session.isArmed (*a));
                };
                monitor.onClick = [this]
                {
                    auto* a = dynamic_cast<te::AudioTrack*> (track.get());
                    if (ctx.session.getInputFor (*a).isEmpty())
                    {
                        ctx.showMessage ("Choose an input first: right-click R and pick the input your mic is plugged into.");
                        return;
                    }
                    // Click: hear / stop hearing it now. Auto comes back from the right-click menu.
                    auto hearing = ctx.session.isMonitoring (*a);
                    ctx.session.setMonitor (*a, hearing ? SessionController::Monitor::off : SessionController::Monitor::on);
                    ctx.showMessage (hearing ? "Monitoring off for " + a->getName() + ": you won't hear the mic through KORD (right-click I for Auto)."
                                             : "Monitoring on for " + a->getName() + ": you hear the mic through its plugins, armed or not.");
                };
                monitor.addMouseListener (this, false);
                record.addMouseListener (this, false);
            }

            automation.setClickingTogglesState (false);
            automation.setToggleState (lanes::shown (*track), dontSendNotification);
            automation.setColour (TextButton::buttonOnColourId, theme::accent);
            automation.setTooltip ("Show automation lanes (volume, pan, sends, any plugin parameter)");
            automation.onClick = [this]
            {
                auto show = ! lanes::shown (*track);
                if (show && lanes::keys (*track).isEmpty())
                    lanes::setKeys (*track, { lanes::volumeKey (*track) });
                lanes::setShown (*track, show);
                ctx.session.notifyChanged();
            };

            mute.setClickingTogglesState (true);
            solo.setClickingTogglesState (true);
            mute.setToggleState (track->isMuted (false), dontSendNotification);
            solo.setToggleState (track->isSolo (false), dontSendNotification);
            mute.setColour (TextButton::buttonOnColourId, theme::warn);
            solo.setColour (TextButton::buttonOnColourId, theme::good);
            mute.setTooltip ("Mute");
            solo.setTooltip ("Solo");
            mute.onClick = [this] { track->setMute (mute.getToggleState()); };
            solo.onClick = [this] { track->setSolo (solo.getToggleState()); };

            auto* vol = ctx.session.volumeFor (track.get());
            volume.setSliderStyle (Slider::LinearHorizontal);
            theme::dragOnly (volume);
            theme::dragOnly (pan);
            volume.setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
            volume.setRange (0.0, 1.0);
            volume.setColour (Slider::trackColourId, track->getColour());
            volume.setDoubleClickReturnValue (true, te::decibelsToVolumeFaderPosition (0.0f));
            if (vol != nullptr)
                volume.setValue (te::decibelsToVolumeFaderPosition (vol->getVolumeDb()), dontSendNotification);
            volume.onDragStart = [this] { ctx.session.beginAction(); };
            volume.onValueChange = [this]
            {
                if (auto* v = ctx.session.volumeFor (track.get()))
                {
                    v->setVolumeDb (te::volumeFaderPositionToDB ((float) volume.getValue()));
                    repaint();
                }
            };

            pan.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
            pan.setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
            pan.setRange (-1.0, 1.0);
            pan.setDoubleClickReturnValue (true, 0.0);
            pan.setTooltip ("Pan (double-click to centre)");
            if (vol != nullptr)
                pan.setValue (vol->getPan(), dontSendNotification);
            pan.onDragStart = [this] { ctx.session.beginAction(); };
            pan.onValueChange = [this] { if (auto* v = ctx.session.volumeFor (track.get())) v->setPan ((float) pan.getValue()); };

            if (tl.showSends && ! isReturn)
                column = std::make_unique<SendColumn> (ctx, track.get(), 5);
            else
                column = std::make_unique<InsertColumn> (ctx, track.get(), 5);
            meter = std::make_unique<LevelMeter> (ctx.session.meterFor (track.get()));

            // REC track: the meter shows the input (what the mic hears), plus an input chooser
            isRec = audio != nullptr && ctx.session.isRecTrack (*audio);
            if (audio != nullptr && ! isReturn)
            {
                // Input chooser right by the arm button. Inputs open only when chosen (no mic at startup).
                auto in = ctx.session.getInputFor (*audio);
                inputButton.setButtonText ("In: " + (in.isNotEmpty() ? in : String ("none")) + String (CharPointer_UTF8 (" \xe2\x96\xbe")));
                inputButton.setTooltip ("Choose which input of your interface this track records from");
                inputButton.onClick = [this] { showInputMenu (false); };
                addAndMakeVisible (inputButton);
            }
            if (isRec)
            {
                if (ctx.session.inputMeterFor (*audio) != nullptr)
                {
                    meter = std::make_unique<LevelMeter> (ctx.engine, [this]
                    {
                        auto* at = dynamic_cast<te::AudioTrack*> (track.get());
                        return at != nullptr ? ctx.session.inputMeterFor (*at) : nullptr;
                    });
                    meter->setTooltip ("Input level. The red light means the input clipped: turn the gain down on your interface. Click to reset.");
                }
                volume.setVisible (false);
            }

            for (auto* comp : std::initializer_list<Component*> { &name, &mute, &solo, &volume, &pan, &automation, column.get(), meter.get() })
                addAndMakeVisible (comp);
            if (isRec)
                volume.setVisible (false);
            if (! isBus && ! isReturn)
            {
                addAndMakeVisible (record);
                addAndMakeVisible (monitor);
            }
            if (isBus)
                volume.setVisible (false);

            startTimerHz (4);   // arm/monitor state can change from elsewhere (Option+R)
        }

        void timerCallback() override
        {
            if (kind == Timeline::Row::kTake)
            {
                if (laneTake) refreshTakeHeader();
                return;
            }
            if (auto* a = dynamic_cast<te::AudioTrack*> (track.get()))
            {
                record.setToggleState (ctx.session.isArmed (*a), dontSendNotification);
                monitor.setToggleState (ctx.session.isMonitoring (*a), dontSendNotification);
            }
            if (kind == Timeline::Row::kLane)
                repaint();
        }

        //== Automation lane header ==============================================
        void buildLaneHeader()
        {
            paramButton.setButtonText (param != nullptr ? param->getParameterName() + String (CharPointer_UTF8 (" \xe2\x96\xbe")) : String ("?"));
            paramButton.setTooltip ("Choose what this lane automates");
            paramButton.onClick = [this]
            {
                PopupMenu m;
                StringArray keys;
                lanes::buildMenu (*track, m, keys, ctx.session);
                m.showMenuAsync (PopupMenu::Options().withTargetComponent (&paramButton), [this, keys] (int r)
                {
                    if (r <= 0 || r > keys.size()) return;
                    auto list = lanes::keys (*track);
                    auto i = list.indexOf (laneKey);
                    if (list.contains (keys[r - 1])) { ctx.showMessage ("That parameter already has a lane."); return; }
                    if (i >= 0) list.set (i, keys[r - 1]); else list.add (keys[r - 1]);
                    lanes::setKeys (*track, list);
                    ctx.session.notifyChanged();
                });
            };

            addLane.setTooltip ("Add another automation lane");
            addLane.onClick = [this]
            {
                PopupMenu m;
                StringArray keys;
                lanes::buildMenu (*track, m, keys, ctx.session);
                m.showMenuAsync (PopupMenu::Options().withTargetComponent (&addLane), [this, keys] (int r)
                {
                    if (r <= 0 || r > keys.size()) return;
                    auto list = lanes::keys (*track);
                    list.addIfNotAlreadyThere (keys[r - 1]);
                    lanes::setKeys (*track, list);
                    ctx.session.notifyChanged();
                });
            };

            removeLane.setTooltip ("Hide this lane (its automation stays)");
            removeLane.onClick = [this]
            {
                auto list = lanes::keys (*track);
                list.removeString (laneKey);
                lanes::setKeys (*track, list);
                if (list.isEmpty()) lanes::setShown (*track, false);
                ctx.session.notifyChanged();
            };

            presetLane.setTooltip ("Draw a ready-made move on this lane: wobble, ramps, full up & down, gate, pump...");
            presetLane.onClick = [this]
            {
                if (param != nullptr)
                    showAutomationPresets (ctx, param, presetLane);
            };

            clearLane.setTooltip ("Delete every point in this lane");
            clearLane.onClick = [this]
            {
                if (param == nullptr) return;
                ctx.session.beginAction();
                auto& curve = param->getCurve();
                for (int i = curve.getNumPoints(); --i >= 0;)
                    curve.removePoint (i);
                ctx.session.notifyChanged();
            };

            for (auto* b : { &paramButton, &addLane, &removeLane, &clearLane, &presetLane })
                addAndMakeVisible (b);
            startTimerHz (8);
        }

        //== Painting =============================================================
        void paint (Graphics& g) override
        {
            auto r = getLocalBounds();
            auto colour = track->getColour();

            if (kind == Timeline::Row::kTake)
            {
                g.setColour (theme::panel.interpolatedWith (colour, 0.08f));
                g.fillRect (r);
                g.setColour (theme::line);
                g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());
                g.drawVerticalLine (getWidth() - 1, 0.0f, (float) getHeight());
                g.setColour (colour);
                g.fillRect (Timeline::colourW + 6, 0, 2, getHeight());
                if (takeIndex <= -2)
                {
                    g.setColour (theme::text);
                    g.setFont (theme::ui (11.5f, true));
                    g.drawText (String (CharPointer_UTF8 ("\xe2\x96\xb8  ")) + String (-2 - takeIndex) + " TAKES  (click to show)",
                                Timeline::colourW + 18, 0, getWidth() - 30, getHeight(), Justification::centredLeft);
                    return;
                }
                if (! laneTake)
                {
                    g.setColour (theme::text);
                    g.setFont (theme::ui (12.0f, true));
                    g.drawText ("TAKE " + String (takeIndex + 1), Timeline::colourW + 18, 4, 120, 16, Justification::centredLeft);
                    g.setColour (theme::dim);
                    g.setFont (theme::ui (10.5f));
                    auto* liveTrack = dynamic_cast<te::AudioTrack*> (track.get());
                    auto liveRow = liveTrack != nullptr && ctx.session.liveLoop (*liveTrack).active;
                    g.drawText (liveRow ? "recording" : "Click: listen to this take.  Drag down or right-click: send it to a track",
                                Timeline::colourW + 18, 22, Timeline::headerWidth - 30, 14, Justification::centredLeft, true);
                    return;
                }
                if (getHeight() >= 40 && takeStatus.isNotEmpty())
                {
                    g.setColour (theme::dim);
                    g.setFont (theme::ui (10.0f));
                    g.drawText (takeStatus, Timeline::colourW + 18, 24, getWidth() - Timeline::colourW - 30 - (trashButton.isVisible() ? 120 : 0), 14,
                                Justification::centredLeft, true);
                }
                return;
            }

            if (kind == Timeline::Row::kLane)
            {
                g.setColour (theme::panel);
                g.fillRect (r);
                g.setColour (colour.withAlpha (0.6f));
                g.fillRect (depth * 8 + Timeline::colourW + 6, 0, 2, getHeight());
                g.setColour (theme::line);
                g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());
                g.drawVerticalLine (getWidth() - 1, 0.0f, (float) getHeight());

                auto x = depth * 8 + Timeline::colourW + 16;
                g.setColour (theme::dim);
                g.setFont (theme::ui (10.0f));
                if (laneOwner != nullptr)
                    g.drawText (lanes::pluginLabel (*laneOwner, *track), x, 4, 160, 14, Justification::centredLeft, true);

                if (param != nullptr)
                {
                    g.setColour (param->hasAutomationPoints() ? theme::accent : theme::text.withAlpha (0.8f));
                    g.setFont (theme::mono (11.0f));
                    g.drawText (param->getCurrentValueAsStringWithLabel(), Timeline::insertsX, 6, Timeline::insertsW - 4, 16,
                                Justification::centredRight, true);
                }
                return;
            }

            auto selected = ctx.session.isSelected (*track);
            auto base = isBus ? theme::raised.interpolatedWith (colour, 0.16f)
                              : isRec ? theme::raised.interpolatedWith (colour, 0.10f) : theme::raised;
            g.setColour (selected ? base.interpolatedWith (theme::accent, 0.14f) : base);
            g.fillRect (r);

            g.setColour (theme::panel.withAlpha (0.55f));
            g.fillRect (Timeline::insertsX, 0, Timeline::insertsW, getHeight());

            g.setColour (theme::line);
            g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());
            g.drawVerticalLine (Timeline::insertsX, 0.0f, (float) getHeight());
            g.drawVerticalLine (Timeline::insertsX + Timeline::insertsW, 0.0f, (float) getHeight());
            g.drawVerticalLine (getWidth() - 1, 0.0f, (float) getHeight());

            g.setColour (colour);
            g.fillRect (depth * 8, 0, Timeline::colourW, getHeight());

            if (auto* at = dynamic_cast<te::AudioTrack*> (track.get()); at != nullptr && ctx.session.isFrozen (*at))
            {
                g.setColour (Colour (0xff6fb7ff).withAlpha (0.18f));
                g.fillRect (r);
                g.setColour (Colour (0xff6fb7ff));
                g.setFont (theme::ui (9.5f, true));
                g.drawText ("FROZEN", Timeline::insertsX + Timeline::insertsW - 56, getHeight() - 15, 50, 12, Justification::centredRight);
            }

            auto x = mainX();
            if (isBus)
            {
                Path tri;
                auto collapsed = ctx.session.isCollapsed (*track);
                auto c = Rectangle<float> ((float) x, 8.0f, 12.0f, 12.0f);
                if (collapsed) tri.addTriangle (c.getX() + 2, c.getY(), c.getX() + 2, c.getBottom(), c.getRight(), c.getCentreY());
                else           tri.addTriangle (c.getX(), c.getY() + 2, c.getRight(), c.getY() + 2, c.getCentreX(), c.getBottom());
                g.setColour (theme::text.withAlpha (0.8f));
                g.fillPath (tri);
            }
            else
            {
                g.setColour (theme::dim);
                g.setFont (theme::mono (10.5f));
                g.drawText (isReturn ? String ("FX") : String (trackNumber), x, 6, 20, 20, Justification::centredLeft);
            }

            // Routing line: input (when armed) and output
            g.setColour (theme::dim);
            g.setFont (theme::ui (10.5f));
            auto outY = isBus ? getHeight() - 22 : getHeight() - 20;
            auto arrow = String (CharPointer_UTF8 ("\xe2\x86\x92 "));
            String routing;
            if (isRec)          routing = "RECORDING CHAIN  " + arrow + ctx.session.outputNameFor (track.get());
            else if (isBus)     routing = "BUS  " + arrow + ctx.session.outputNameFor (track.get());
            else if (isReturn)  routing = "RETURN  " + arrow + ctx.session.outputNameFor (track.get());
            else
            {
                routing = arrow + ctx.session.outputNameFor (track.get());
            }
            auto routeX = isBus ? x + 112 : (inputButton.isVisible() && ! isRec ? inputButton.getRight() + 8 : x);
            g.drawText (routing, routeX, outY, Timeline::insertsX - routeX - 6, 16, Justification::centredLeft, true);

            if (! isBus && volume.isVisible())   // the dB readout belongs to the volume slider; REC hides both
                if (auto* v = ctx.session.volumeFor (track.get()))
                {
                    g.setColour (theme::text.withAlpha (0.8f));
                    g.setFont (theme::mono (10.0f));
                    g.drawText (String (v->getVolumeDb(), 1) + " dB", volume.getRight() + 2, volume.getY(), 46, volume.getHeight(), Justification::centredLeft);
                }
        }

        int mainX() const { return depth * 8 + Timeline::colourW + 8; }

        void resized() override
        {
            if (kind == Timeline::Row::kTake)
            {
                if (! laneTake) return;
                auto right = getWidth() - 8;
                auto y = jmin (4, (getHeight() - 20) / 2);
                takesMenu.setBounds (right - 24, y, 24, 20);   right -= 28;
                useTake.setBounds (right - 40, y, 40, 20);     right -= 44;
                solo.setBounds (right - 24, y, 24, 20);        right -= 28;
                mute.setBounds (right - 24, y, 24, 20);        right -= 30;
                name.setBounds (Timeline::colourW + 14, y, right - Timeline::colourW - 14, 20);
                trashButton.setBounds (getWidth() - 124, 24, 116, 16);
                trashButton.setVisible (trashButton.isVisible() && getHeight() >= 42);
                return;
            }

            if (kind == Timeline::Row::kLane)
            {
                auto x = depth * 8 + Timeline::colourW + 16;
                paramButton.setBounds (x, 20, Timeline::insertsX - x - 8, 24);
                auto bx = Timeline::insertsX + 6;
                auto y = getHeight() - 26;
                clearLane.setBounds (bx, y, 46, 20);
                addLane.setBounds (bx + 50, y, 24, 20);
                removeLane.setBounds (bx + 78, y, 24, 20);
                presetLane.setBounds (bx, y - 24, Timeline::insertsW - 12, 20);
                presetLane.setVisible (getHeight() >= 50);
                return;
            }

            auto x = mainX();
            auto right = Timeline::insertsX - 8;

            if (isBus)
            {
                name.setBounds (x + 14, 4, right - x - 14, 20);
                auto y = getHeight() - 26;
                solo.setBounds (x + 2, y, 22, 20);
                mute.setBounds (x + 26, y, 22, 20);
                automation.setBounds (x + 50, y, 22, 20);
                pan.setBounds (x + 76, y - 6, 30, 30);
            }
            else
            {
                name.setBounds (x + 18, 4, right - x - 18, 22);
                auto y = getHeight() < 70 ? 30 : 30;
                volume.setVisible (getHeight() >= 80 && ! isRec);   // REC shows its input chooser here instead
                record.setBounds (x, y, 22, 20);
                monitor.setBounds (x + 24, y, 22, 20);
                solo.setBounds (x + 48, y, 22, 20);
                mute.setBounds (x + 72, y, 22, 20);
                automation.setBounds (x + 96, y, 22, 20);
                pan.setBounds (x + 124, y - 4, 28, 28);
                volume.setBounds (x, 56, right - x - 50, 16);
                if (isRec)
                    inputButton.setBounds (x, 54, right - x, 20);
                else
                {
                    inputButton.setBounds (x, getHeight() - 22, 112, 18);
                    inputButton.setVisible (getHeight() >= 80 && ! isReturn && dynamic_cast<te::AudioTrack*> (track.get()) != nullptr);
                }
            }

            column->setBounds (Timeline::insertsX + 4, 4, Timeline::insertsW - 8, getHeight() - 8);
            meter->setBounds (getWidth() - Timeline::meterW + 4, 6, 9, getHeight() - 12);
        }

        void mouseDown (const MouseEvent& e) override
        {
            if (kind == Timeline::Row::kTake)
            {
                auto* at = dynamic_cast<te::AudioTrack*> (track.get());
                if (at == nullptr) return;
                if (takeIndex <= -2) { ctx.session.setTakesCollapsed (*at, false); return; }
                if (laneTake && e.mods.isPopupMenu()) showTakesMenu (ctx, at, takeIndex, this);
                if (laneTake && ! e.mods.isPopupMenu() && e.getNumberOfClicks() >= 2) renameTakeLane (ctx, at, takeIndex);
                return;
            }
            if (e.eventComponent == &record)
            {
                if (e.mods.isPopupMenu()) showInputMenu (false);
                return;
            }
            if (e.eventComponent == &monitor)
            {
                if (e.mods.isPopupMenu()) showMonitorMenu();
                return;
            }

            if (isBus && e.x < mainX() + 16 && e.y < 26)
            {
                ctx.session.setCollapsed (*track, ! ctx.session.isCollapsed (*track));
                return;
            }

            ctx.session.selectTrack (track.get());

            if (e.mods.isPopupMenu() && kind != Timeline::Row::kLane && kind != Timeline::Row::kTake)
                showMenu();
        }

        // Drag a track or bus header up/down to move it; onto a bus to put it in that bus.
        std::function<void (Point<int>)> onReorderDrag;
        std::function<void (Point<int>, bool)> onReorderEnd;
        bool reordering = false;

        void mouseDrag (const MouseEvent& e) override
        {
            if (e.mods.isPopupMenu() || (kind != Timeline::Row::kTrack && kind != Timeline::Row::kBus))
                return;
            if (e.eventComponent != this && e.eventComponent != &name)
                return;
            if (! reordering && e.getDistanceFromDragStart() < 6)
                return;
            reordering = true;
            setMouseCursor (MouseCursor::DraggingHandCursor);
            if (onReorderDrag) onReorderDrag (e.getEventRelativeTo (getParentComponent()).getPosition());
        }

        void mouseUp (const MouseEvent& e) override
        {
            if (! reordering) return;
            reordering = false;
            setMouseCursor (MouseCursor::NormalCursor);
            if (onReorderEnd) onReorderEnd (e.getEventRelativeTo (getParentComponent()).getPosition(), true);
        }

        void mouseDoubleClick (const MouseEvent& e) override
        {
            if (kind != Timeline::Row::kLane && name.getBounds().contains (e.getPosition()))
                name.showEditor();
        }

    private:
        void showMonitorMenu()
        {
            auto* a = dynamic_cast<te::AudioTrack*> (track.get());
            if (a == nullptr) return;
            using M = SessionController::Monitor;
            auto mode = ctx.session.getMonitor (*a);
            PopupMenu m;
            m.addSectionHeader ("Hear yourself on " + a->getName());
            m.addItem (1, "Auto: while the track is armed (R)", true, mode == M::automatic);
            m.addItem (2, "Always on", true, mode == M::on);
            m.addItem (3, "Off (e.g. you use the Scarlett's Direct Monitor)", true, mode == M::off);
            m.showMenuAsync (PopupMenu::Options().withTargetComponent (&monitor), [&context = ctx, t = track] (int r)
            {
                auto* at = dynamic_cast<te::AudioTrack*> (t.get());
                if (at == nullptr || r == 0) return;
                context.session.setMonitor (*at, r == 1 ? M::automatic : r == 2 ? M::on : M::off);
            });
        }

        void showInputMenu (bool armAfter)
        {
            auto* a = dynamic_cast<te::AudioTrack*> (track.get());
            if (a == nullptr) return;

            auto inputs = ctx.session.getInputNames();
            auto current = ctx.session.getInputFor (*a);
            PopupMenu m;
            m.addSectionHeader (armAfter ? "Choose an input to record from" : "Record from");
            m.addItem (1000, "None (input closed)", true, current.isEmpty());
            for (int i = 0; i < inputs.size(); ++i)
                m.addItem (1 + i, inputs[i], true, inputs[i] == current);
            if (inputs.isEmpty())
                m.addItem (999, "No inputs found: check Audio setup", false);

            auto* anchor = inputButton.isVisible() ? (Component*) &inputButton : (Component*) &record;
            m.showMenuAsync (PopupMenu::Options().withTargetComponent (anchor), [&context = ctx, t = track, inputs, armAfter] (int r)
            {
                auto* at = dynamic_cast<te::AudioTrack*> (t.get());
                if (at == nullptr || r == 0) return;
                if (r == 1000)
                {
                    context.session.setArmed (*at, false);
                    context.session.setInputFor (*at, {});
                    return;
                }
                if (r >= 1 && r <= inputs.size())
                {
                    context.session.setInputFor (*at, inputs[r - 1]);
                    if (armAfter)
                        context.session.setArmed (*at, true);
                    context.showMessage (at->getName() + " records from " + inputs[r - 1]
                                         + (armAfter ? " (armed). You hear yourself through its plugins: headphones on, to avoid feedback." : "."));
                }
            });
        }

        void showMenu()
        {
            PopupMenu colours;
            auto& palette = theme::trackPalette();
            for (int i = 0; i < palette.size(); ++i)
                colours.addItem (PopupMenu::Item (colourNames[i]).setID (100 + i).setColour (palette[i])
                                    .setTicked (palette[i] == track->getColour()));

            PopupMenu m;
            m.addSectionHeader (track->getName());
            m.addItem (1, "Rename");
            m.addSubMenu ("Colour", colours);
            if (isBus)
                m.addItem (2, "Add track to this bus");
            if (auto* at = dynamic_cast<te::AudioTrack*> (track.get()); at != nullptr && ! isReturn && ! isRec)
            {
                m.addSeparator();
                auto frozen = ctx.session.isFrozen (*at);
                m.addItem (4, frozen ? "Unfreeze" : "Freeze (render plugins, free up CPU)");
                m.addItem (5, "Commit (print plugins to new audio, remove them)", ! frozen && ! at->getClips().isEmpty());
            }
            {
                PopupMenu out;
                auto* parent = track->getParentTrack();
                out.addItem (PopupMenu::Item ("Master (no bus)").setID (300).setTicked (parent == nullptr));
                auto buses = ctx.session.getBuses();
                for (int i = 0; i < buses.size(); ++i)
                    if (buses[i] != track.get())
                        out.addItem (PopupMenu::Item (buses[i]->getName() + " bus").setID (301 + i).setTicked (parent == buses[i]));
                m.addSubMenu ("Output to", out);
                m.addItem (7, "Move up");
                m.addItem (8, "Move down");
            }
            m.addSeparator();
            addChainPresetItems (m, ctx);
            {
                auto count = ctx.session.getInsertsFor (track.get()).size();
                m.addItem (6, "Remove all plugins" + (count > 0 ? " (" + String (count) + ")" : String()), count > 0);
            }
            m.addSeparator();
            m.addItem (3, isBus ? "Delete bus and its tracks" : isRec ? "Remove the REC track" : "Delete track", ! isRec || ! ctx.session.isRecording());

            auto* bus = dynamic_cast<te::FolderTrack*> (track.get());
            m.showMenuAsync (PopupMenu::Options().withTargetComponent (this),
                             [safe = SafePointer<TrackHeader> (this), &context = ctx, t = track, bus] (int r)
            {
                if (r == 0) return;
                if (r == 1 && safe != nullptr) safe->name.showEditor();
                if (r == 2) context.session.addTrack ({}, bus);
                if (r == 300) MessageManager::callAsync ([&context, t] { if (context.session.routeToMaster (*t)) context.showMessage (t->getName() + " now plays straight into the master."); });
                if (r > 300 && r < 400) MessageManager::callAsync ([&context, t, i = r - 301]
                {
                    auto buses = context.session.getBuses();
                    if (isPositiveAndBelow (i, buses.size()) && context.session.routeToBus (*t, *buses[i]))
                        context.showMessage (t->getName() + " now goes through " + buses[i]->getName() + ".");
                });
                if (r == 7 || r == 8) MessageManager::callAsync ([&context, t, up = r == 7]
                {
                    Array<te::Track*> sibs;
                    for (auto* s : context.session.getMixerTracks())
                        if (s->getParentTrack() == t->getParentTrack())
                            sibs.add (s);
                    auto i = sibs.indexOf (t.get());
                    if (up && i > 0)                      context.session.moveTrack (*t, *sibs[i - 1], SessionController::Placement::before);
                    if (! up && i >= 0 && i + 1 < sibs.size()) context.session.moveTrack (*t, *sibs[i + 1], SessionController::Placement::after);
                });
                if (r == 3) MessageManager::callAsync ([&context, t]
                {
                    auto rec = context.session.isRecTrack (*t);
                    context.session.deleteTrack (t.get());
                    if (rec) context.showMessage ("REC removed. + Track > REC track brings one back, Cmd+Z undoes it.");
                });
                if (r == 6) MessageManager::callAsync ([&context, t]
                {
                    auto n = context.session.removeAllInserts (t.get());
                    context.showMessage ("Removed " + String (n) + " plugin" + (n == 1 ? "" : "s") + " from " + t->getName() + ". Cmd+Z brings them back.");
                });
                if (r >= 100 && r < 200)
                {
                    context.session.beginAction();
                    t->setColour (theme::trackPalette()[r - 100]);
                    context.session.notifyChanged();
                }
                if (r >= 900)
                    handleChainPresetItem (r, context, t.get());
                if (auto* at = dynamic_cast<te::AudioTrack*> (t.get()))
                {
                    if (r == 4)
                    {
                        auto freeze = ! context.session.isFrozen (*at);
                        context.session.setFrozen (*at, freeze);
                        context.showMessage (freeze ? (context.session.isFrozen (*at) ? at->getName() + " frozen: its plugins are off and it plays the rendered audio."
                                                                                       : "Couldn't freeze " + at->getName() + " (no audio on it?).")
                                                    : at->getName() + " unfrozen.");
                    }
                    if (r == 5)
                    {
                        String error;
                        context.showMessage (context.session.commitTrack (*at, error)
                                                 ? at->getName() + " committed: plugins printed to new audio in Audio Files. Cmd+Z restores it."
                                                 : error);
                    }
                }
            });
        }

        AppContext& ctx;
        Timeline& tl;
        ReferenceCountedObjectPtr<te::Track> track;
        Timeline::Row::Kind kind;
        bool isBus = false, isReturn = false, isRec = false;
        int depth, trackNumber, takeIndex = -1;
        String laneKey;
        te::AutomatableParameter::Ptr param;
        te::Plugin::Ptr laneOwner;

        Label name;
        TextButton record { "R" }, monitor { "I" }, mute { "M" }, solo { "S" }, automation { "A" };
        TextButton useTake { "Use" }, takesMenu, trashButton;
        bool laneTake = false;      // a take lane made of real clips (not an old-style take)
        String takeStatus;
        int takeTicks = 0;

        void buildTakeHeader()
        {
            auto* at = dynamic_cast<te::AudioTrack*> (track.get());
            if (at == nullptr) return;
            if (takeIndex <= -2) { setMouseCursor (MouseCursor::PointingHandCursor); return; }
            laneTake = ! ctx.session.laneClips (*at).isEmpty();
            if (! laneTake) return;

            name.setText (ctx.session.laneName (*at, takeIndex), dontSendNotification);
            name.setFont (theme::ui (12.0f, true));
            name.setColour (Label::textColourId, theme::text);
            name.setTooltip ("Double-click to rename this take. Right-click for all take tools.");
            name.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (name);

            mute.setClickingTogglesState (false);
            mute.setColour (TextButton::buttonOnColourId, theme::warn);
            mute.setTooltip ("Mute or unmute this whole take (Cmd+M mutes just the selected pieces)");
            mute.onClick = [this, at] { ctx.session.setLaneMuted (*at, takeIndex, ! ctx.session.isLaneMuted (*at, takeIndex)); refreshTakeHeader(); };
            solo.setClickingTogglesState (false);
            solo.setColour (TextButton::buttonOnColourId, theme::good);
            solo.setTooltip ("Hear only this take for now; your comp stays as it is. Click again to stop.");
            solo.onClick = [this, at] { ctx.session.soloLane (*at, takeIndex); refreshTakeHeader(); };
            useTake.setTooltip ("This take plays; the other takes are muted where it is");
            useTake.onClick = [this, at] { ctx.session.useLane (*at, takeIndex); ctx.showMessage (ctx.session.laneName (*at, takeIndex) + " plays."); };
            takesMenu.setButtonText (String (CharPointer_UTF8 ("\xe2\x96\xbe")));
            takesMenu.setTooltip ("Take tools: split at phrases, shootout, scores, flatten, lane height, Trash");
            takesMenu.onClick = [this, at] { showTakesMenu (ctx, at, takeIndex, &takesMenu); };
            trashButton.setTooltip ("Delete the takes in this project's Trash folder for good (asks first)");
            trashButton.onClick = [this] { confirmEmptyTrash (ctx); };
            for (auto* b : { &mute, &solo, &useTake, &takesMenu })
                addAndMakeVisible (b);
            addChildComponent (trashButton);
            refreshTakeHeader();
            startTimerHz (4);
        }

        void refreshTakeHeader()
        {
            auto* at = dynamic_cast<te::AudioTrack*> (track.get());
            if (at == nullptr) return;
            auto& s = ctx.session;
            mute.setToggleState (s.isLaneMuted (*at, takeIndex), dontSendNotification);
            solo.setToggleState (s.soloedLane (*at) == takeIndex, dontSendNotification);

            int pieces = 0, playing = 0, scoreSum = 0, scored = 0;
            for (auto* c : s.laneClips (*at, takeIndex))
            {
                ++pieces;
                if (! c->isMuted()) ++playing;
                if (auto sc = (int) c->state.getProperty ("mixchiveTakeScore", -1); sc >= 0) { scoreSum += sc; ++scored; }
            }
            auto status = playing == 0 ? String ("muted") : (playing == pieces ? String ("playing") : String (playing) + " of " + String (pieces) + " pieces play");
            if (scored > 0) status << "  -  score " << (scoreSum / scored);
            if (status != takeStatus) { takeStatus = status; repaint(); }

            // The Trash button sits on the first lane, when there's something in it
            if (takeIndex == 0 && (takeTicks++ % 8) == 0)
            {
                auto n = s.trashFileCount();
                auto show = n > 0 && getHeight() >= 42;
                trashButton.setButtonText ("Empty Trash (" + String (n) + ")");
                if (show != trashButton.isVisible()) { trashButton.setVisible (show); repaint(); }
            }
        }
        TextButton paramButton, addLane { "+" }, removeLane { "x" }, clearLane { "Clear" }, inputButton, presetLane { "Presets..." };
        Slider volume, pan;
        std::unique_ptr<Component> column;
        std::unique_ptr<LevelMeter> meter;
    };

    //==========================================================================
    class EditView::Rows : public Component,
                           public FileDragAndDropTarget,
                           private ChangeListener
    {
    public:
        Rows (AppContext& c, Timeline& t) : ctx (c), tl (t), thumbnailCache (64)
        {
            formats.registerBasicFormats();
            setWantsKeyboardFocus (true);
            ctx.session.selectedClip = [safe = SafePointer<Rows> (this)]() -> te::Clip::Ptr
            {
                if (safe == nullptr) return {};
                auto c = safe->selection.isEmpty() ? safe->selectedClip : safe->selection.getFirst();
                return c != nullptr && c->getTrack() != nullptr ? c : te::Clip::Ptr();
            };
        }

        ~Rows() override
        {
            for (auto& [path, thumb] : thumbnails)
                thumb->removeChangeListener (this);
        }

        void rebuild()
        {
            headers.clear();
            rows = tl.layoutRows();
            int number = 0;
            for (auto& row : rows)
            {
                auto* h = headers.add (new TrackHeader (ctx, tl, row, row.kind == Timeline::Row::kTrack ? ++number : 0));
                addAndMakeVisible (h);
                h->onReorderDrag = [this, t = row.track] (Point<int> p) { reorderTarget = findReorderTarget (*t, p.y); repaint(); };
                h->onReorderEnd  = [this, t = row.track] (Point<int> p, bool)
                {
                    auto target = findReorderTarget (*t, p.y);
                    reorderTarget.reset();
                    repaint();
                    if (target.track != nullptr)
                        MessageManager::callAsync ([&c = ctx, t, target] { c.session.moveTrack (*t, *target.track, target.where); });
                };
            }

            updateSize();
            resized();
            repaint();
        }

        int contentHeight() const { return rows.empty() ? 0 : rows.back().y + rows.back().h; }

        struct ReorderTarget
        {
            ReferenceCountedObjectPtr<te::Track> track;
            SessionController::Placement where = SessionController::Placement::before;
            int lineY = 0, indent = 0;
            bool intoBus = false;
            Rectangle<int> busRow;
        };
        std::optional<ReorderTarget> reorderTarget;

        ReorderTarget findReorderTarget (te::Track& moving, int y) const
        {
            using P = SessionController::Placement;
            ReorderTarget t;
            const Timeline::Row* hit = nullptr;
            for (auto& r : rows)
                if (y >= r.y && y < r.y + r.h) { hit = &r; break; }

            if (hit == nullptr)
            {
                // Below everything: after the last top-level channel.
                for (auto it = rows.rbegin(); it != rows.rend(); ++it)
                    if (it->kind == Timeline::Row::kTrack || it->kind == Timeline::Row::kBus)
                    {
                        auto* top = it->track.get();
                        while (top->getParentTrack() != nullptr) top = top->getParentTrack();
                        if (top == &moving) return {};
                        t.track = top;
                        t.where = P::after;
                        t.lineY = contentHeight();
                        return t;
                    }
                return {};
            }

            auto* row = hit;
            if (row->kind == Timeline::Row::kLane || row->kind == Timeline::Row::kTake)
            {
                // Lanes belong to the track above: drop after it.
                t.track = row->track;
                t.where = P::after;
                t.lineY = row->y + row->h;
                t.indent = row->depth * Timeline::indentW;
                return t;
            }

            auto rel = (float) (y - row->y) / (float) jmax (1, row->h);
            t.track = row->track;
            t.indent = row->depth * Timeline::indentW;
            if (row->kind == Timeline::Row::kBus && row->track.get() != &moving && rel > 0.3f)
            {
                t.where = ctx.session.isCollapsed (*row->track) ? P::intoEnd : P::intoStart;
                t.intoBus = true;
                t.busRow = { 0, row->y, getWidth(), row->h };
                t.lineY = row->y + row->h;
                t.indent += Timeline::indentW;
            }
            else
            {
                t.where = rel < 0.5f ? P::before : P::after;
                t.lineY = rel < 0.5f ? row->y : row->y + row->h;
            }

            for (auto* p = t.track.get(); p != nullptr; p = p->getParentTrack())
                if (p == &moving) return {};   // onto itself or inside itself
            return t;
        }

        void updateSize()
        {
            auto* vp = findParentComponentOfClass<Viewport>();
            auto visibleH = vp != nullptr ? vp->getMaximumVisibleHeight() : 0;
            auto w = vp != nullptr ? vp->getMaximumVisibleWidth() : getWidth();
            setSize (w, jmax (visibleH, contentHeight() + tl.trackHeight));
        }

        void resized() override
        {
            for (size_t i = 0; i < rows.size() && (int) i < headers.size(); ++i)
                headers[(int) i]->setBounds (0, rows[i].y, Timeline::headerWidth, rows[i].h);
        }

        int laneWidth() const { return getWidth() - Timeline::headerWidth; }
        float toX (double seconds) const { return (float) Timeline::headerWidth + tl.laneX (seconds); }
        double toTime (int x) const      { return tl.laneTime ((float) (x - Timeline::headerWidth)); }

        const Timeline::Row* rowAt (int y) const
        {
            for (auto& r : rows)
                if (y >= r.y && y < r.y + r.h)
                    return &r;
            return nullptr;
        }

        //== Clip geometry (Pro Tools smart tool zones) =========================
        enum class Zone { none, body, trimStart, trimEnd, fadeIn, fadeOut, gain, fadeInBend, fadeOutBend };

        struct ClipGeom
        {
            Rectangle<float> body, title, content;
            float x1 = 0, x2 = 0, fadeInX = 0, fadeOutX = 0, gainY = 0;
            float gainDb = 0;
            double fadeIn = 0, fadeOut = 0;
            std::optional<Point<float>> bendIn, bendOut;   // the dot halfway each fade
        };

        static float gainToNorm (float db) { return jlimit (0.0f, 1.0f, (db + 30.0f) / 42.0f); }   // -30..+12 dB
        static float normToGain (float n)  { return n * 42.0f - 30.0f; }

        ClipGeom geometry (te::Clip& clip, const Timeline::Row& row) const
        {
            ClipGeom gm;
            auto pos = clip.getPosition();
            gm.x1 = toX (pos.getStart().inSeconds());
            gm.x2 = toX (pos.getEnd().inSeconds());
            gm.body = { gm.x1, (float) row.y + 2.0f, gm.x2 - gm.x1, (float) row.h - 4.0f };
            auto b = gm.body;
            gm.title = b.removeFromTop (16.0f);
            gm.content = b;

            if (auto* a = dynamic_cast<te::AudioClipBase*> (&clip))
            {
                gm.fadeIn = a->getFadeIn().inSeconds();
                gm.fadeOut = a->getFadeOut().inSeconds();
                gm.gainDb = a->getGainDB();
            }

            gm.fadeInX = gm.x1 + (float) (gm.fadeIn * tl.pixelsPerSecond);
            gm.fadeOutX = gm.x2 - (float) (gm.fadeOut * tl.pixelsPerSecond);
            gm.gainY = gm.content.getY() + (1.0f - gainToNorm (gm.gainDb)) * gm.content.getHeight();

            if (auto* a = dynamic_cast<te::AudioClipBase*> (&clip))
            {
                auto dot = [&] (float xa, float xb, te::AudioFadeCurve::Type type) -> std::optional<Point<float>>
                {
                    if (xb - xa < 18.0f) return {};   // too narrow to grab: zoom in
                    return Point<float> ((xa + xb) * 0.5f, gm.content.getBottom() - te::AudioFadeCurve::alphaToGainForType (type, 0.5f) * gm.content.getHeight());
                };
                gm.bendIn = dot (gm.x1, gm.fadeInX, a->getFadeInType());
                gm.bendOut = dot (gm.fadeOutX, gm.x2, a->getFadeOutType());
            }
            return gm;
        }

        // Which clips a row shows: a track row its ordinary clips, a take lane the clips on that lane.
        static bool clipOnRow (te::Clip& c, const Timeline::Row& row)
        {
            auto lane = SessionController::takeLaneOf (c);
            if (row.kind == Timeline::Row::kTrack) return lane < 0;
            if (row.kind == Timeline::Row::kTake)  return lane == row.takeIndex;
            return false;
        }

        static te::AudioTrack* rowAudio (const Timeline::Row& row)
        {
            return row.kind == Timeline::Row::kTrack || row.kind == Timeline::Row::kTake
                     ? dynamic_cast<te::AudioTrack*> (row.track.get()) : nullptr;
        }

        std::pair<te::Clip*, Zone> hitTestClip (Point<int> p)
        {
            auto* row = rowAt (p.y);
            auto* at = row != nullptr ? rowAudio (*row) : nullptr;
            if (at == nullptr || p.x < Timeline::headerWidth)
                return { nullptr, Zone::none };

            auto fx = (float) p.x, fy = (float) p.y;
            for (auto* clip : at->getClips())
            {
                if (! clipOnRow (*clip, *row)) continue;
                auto gm = geometry (*clip, *row);
                if (! gm.body.expanded (4.0f, 0.0f).contains (fx, fy))
                    continue;

                auto handleY = gm.content.getY();
                if (std::abs (fx - gm.fadeInX) <= 7.0f && std::abs (fy - handleY) <= 7.0f)    return { clip, Zone::fadeIn };
                if (std::abs (fx - gm.fadeOutX) <= 7.0f && std::abs (fy - handleY) <= 7.0f)   return { clip, Zone::fadeOut };
                if (gm.bendIn && gm.bendIn->getDistanceFrom ({ fx, fy }) <= 7.0f)              return { clip, Zone::fadeInBend };
                if (gm.bendOut && gm.bendOut->getDistanceFrom ({ fx, fy }) <= 7.0f)            return { clip, Zone::fadeOutBend };
                if (fy > gm.title.getBottom() && std::abs (fx - gm.x1) <= 5.0f)                return { clip, Zone::trimStart };
                if (fy > gm.title.getBottom() && std::abs (fx - gm.x2) <= 5.0f)                return { clip, Zone::trimEnd };
                if (fy > gm.title.getBottom() && std::abs (fy - gm.gainY) <= 3.0f)             return { clip, Zone::gain };
                if (gm.body.contains (fx, fy))                                                return { clip, Zone::body };
            }
            return { nullptr, Zone::none };
        }

        //== Painting ===========================================================
        void paint (Graphics& g) override
        {
            auto lanesArea = getLocalBounds().withTrimmedLeft (Timeline::headerWidth);
            g.setColour (theme::bg);
            g.fillRect (lanesArea);

            g.saveState();
            g.reduceClipRegion (lanesArea);

            auto barS = tl.barSeconds();
            auto tStart = tl.scrollSeconds, tEnd = tl.laneTime ((float) lanesArea.getWidth());
            auto contentBottom = (float) contentHeight();

            auto group = barS * 4.0;
            for (auto gi = (int) std::floor (tStart / group); gi * group <= tEnd; ++gi)
            {
                auto x1 = toX (gi * group), x2 = toX ((gi + 1) * group);
                g.setColour (gi % 2 == 0 ? theme::panel : theme::panel.brighter (0.035f));
                g.fillRect (Rectangle<float> (x1, 0.0f, x2 - x1, contentBottom));
            }

            // Punch range shading
            if (ctx.session.recordOptions.punch)
            {
                auto range = ctx.session.getEdit().getTransport().getLoopRange();
                auto px1 = toX (range.getStart().inSeconds()), px2 = toX (range.getEnd().inSeconds());
                g.setColour (theme::bad.withAlpha (0.06f));
                g.fillRect (Rectangle<float> (px1, 0.0f, px2 - px1, contentBottom));
            }

            for (auto& row : rows)
            {
                auto rr = Rectangle<int> (lanesArea.getX(), row.y, lanesArea.getWidth(), row.h);
                if (row.kind == Timeline::Row::kBus)
                {
                    g.setColour (row.track->getColour().withAlpha (0.10f));
                    g.fillRect (rr);
                }
                else if (row.kind == Timeline::Row::kLane)
                {
                    g.setColour (theme::bg.withAlpha (0.55f));
                    g.fillRect (rr);
                }
                else if (auto* a = row.audio(); a != nullptr && ctx.session.isArmed (*a))
                {
                    g.setColour (theme::bad.withAlpha (ctx.session.isRecording() ? 0.12f : 0.05f));
                    g.fillRect (rr);
                }

                if (row.kind != Timeline::Row::kLane && ctx.session.isSelected (*row.track))
                {
                    g.setColour (theme::accent.withAlpha (0.06f));
                    g.fillRect (rr);
                }
                g.setColour (theme::bg.withAlpha (0.7f));
                g.drawHorizontalLine (row.y + row.h - 1, (float) lanesArea.getX(), (float) lanesArea.getRight());
            }

            auto step = tl.gridStep();
            for (auto t = std::floor (tStart / step) * step; t <= tEnd; t += step)
            {
                auto isBar = std::fmod (t + 1.0e-6, barS) < 1.0e-3;
                g.setColour (isBar ? theme::line.withAlpha (0.9f) : theme::line.withAlpha (0.35f));
                g.drawVerticalLine ((int) toX (t), 0.0f, contentBottom);
            }

            for (auto& row : rows)
            {
                if (row.kind == Timeline::Row::kBus)
                {
                    g.setColour (row.track->getColour().withAlpha (0.8f));
                    g.setFont (theme::ui (11.0f, true));
                    g.drawText (row.track->getName().toUpperCase() + "  BUS", lanesArea.getX() + 10, row.y + 6, 300, 14, Justification::centredLeft);
                }
                else if (row.kind == Timeline::Row::kLane)
                {
                    paintLane (g, row);
                }
                else if (row.kind == Timeline::Row::kTake)
                {
                    paintTakeLane (g, row);
                    if (auto* at = rowAudio (row))
                    {
                        for (auto* clip : at->getClips())
                            if (clipOnRow (*clip, row))
                                paintClip (g, *clip, *at, row);
                        if (ctx.session.liveLoop (*at).active)
                            paintRecordingClip (g, *at, row);
                    }
                }
                else if (auto* at = row.audio())
                {
                    auto frozen = ctx.session.isFrozen (*at);
                    for (auto* clip : at->getClips())
                        if (! frozen || SessionController::isFreezeClip (*clip))
                        {
                            if (clipOnRow (*clip, row))
                                paintClip (g, *clip, *at, row);
                            else if (! clip->isMuted())
                                paintCompGhost (g, *clip, *at, row);   // what the take lanes play, shown on REC
                        }

                    if (ctx.session.isRecording() && ctx.session.isArmed (*at))
                        paintRecordingClip (g, *at, row);
                }
            }

            auto dropZone = Rectangle<int> (lanesArea.getX(), contentHeight(), lanesArea.getWidth(), tl.trackHeight);
            g.setColour (theme::dim.withAlpha (dropHover && dropHover->first < 0 ? 0.95f : 0.4f));
            g.setFont (theme::ui (13.0f));
            g.drawText ("Drag a beat, stems or vocals onto a track, or here for a new track", dropZone, Justification::centred);

            if (dropHover)
            {
                auto x = toX (dropHover->second);
                auto* r = dropHover->first >= 0 && dropHover->first < (int) rows.size() ? &rows[(size_t) dropHover->first] : nullptr;
                g.setColour (theme::accent);
                g.fillRect (Rectangle<float> (x - 1.0f, (float) (r != nullptr ? r->y : contentHeight()), 2.0f,
                                              (float) (r != nullptr ? r->h : tl.trackHeight)));
            }

            if (tl.cutTool && hoverClip != nullptr && cutHoverX >= 0)
                for (auto& row : rows)
                    if (rowAudio (row) != nullptr && rowAudio (row) == hoverClip->getClipTrack() && clipOnRow (*hoverClip, row))
                    {
                        g.setColour (theme::bad);
                        g.fillRect (Rectangle<float> ((float) cutHoverX - 0.5f, (float) row.y + 2.0f, 2.0f, (float) row.h - 4.0f));
                    }

            if (laneSwipe.active && std::abs (laneSwipe.to - laneSwipe.from) >= 0.02)
                for (auto& row : rows)
                    if (row.kind == Timeline::Row::kTake && row.takeIndex == laneSwipe.lane && rowAudio (row) == laneSwipe.track)
                    {
                        auto x1 = toX (jmin (laneSwipe.from, laneSwipe.to)), x2 = toX (jmax (laneSwipe.from, laneSwipe.to));
                        g.setColour (theme::accent.withAlpha (0.25f));
                        g.fillRect (Rectangle<float> (x1, (float) row.y, x2 - x1, (float) row.h));
                        g.setColour (theme::accent);
                        g.drawRect (Rectangle<float> (x1, (float) row.y, x2 - x1, (float) row.h), 1.5f);
                    }

            if (takeDrag.swiping)
            {
                auto x1 = toX (jmin (takeDrag.swipeFrom, takeDrag.swipeTo)), x2 = toX (jmax (takeDrag.swipeFrom, takeDrag.swipeTo));
                auto band = Rectangle<float> (x1, (float) takeDrag.laneY + 1.0f, x2 - x1, (float) takeDrag.laneH - 2.0f);
                g.setColour (theme::accent.withAlpha (0.35f));
                g.fillRoundedRectangle (band, 3.0f);
                g.setColour (theme::accent);
                g.drawRoundedRectangle (band.reduced (0.5f), 3.0f, 1.5f);
            }

            if (takePiece.clip != nullptr)
                for (auto& row : rows)
                    if (row.kind == Timeline::Row::kTake && row.takeIndex == takePiece.index && row.track.get() == takePiece.clip->getTrack())
                    {
                        auto x1 = toX (takePiece.from), x2 = toX (takePiece.to);
                        auto b = Rectangle<float> (x1, (float) row.y + 1.0f, x2 - x1, (float) row.h - 2.0f);
                        g.setColour (theme::warn.withAlpha (0.25f));
                        g.fillRoundedRectangle (b, 3.0f);
                        g.setColour (theme::warn);
                        g.drawRoundedRectangle (b.reduced (0.5f), 3.0f, 1.5f);
                        g.setFont (theme::ui (10.5f, true));
                        g.drawText ("Cmd+C, then Cmd+V on a track", b.reduced (5.0f, 2.0f).toNearestInt(), Justification::topLeft, true);
                    }

            if (takeDrag.moved && takeDrag.hoverRow >= 0 && takeDrag.hoverRow < (int) rows.size())
            {
                auto& tr = rows[(size_t) takeDrag.hoverRow];
                g.setColour (theme::accent.withAlpha (0.18f));
                g.fillRect (Rectangle<int> (lanesArea.getX(), tr.y, lanesArea.getWidth(), tr.h));
                g.setColour (theme::accent);
                g.setFont (theme::ui (12.0f, true));
                g.drawText ("Drop take here: " + tr.track->getName(), lanesArea.getX() + 12, tr.y + 4, 400, 16, Justification::centredLeft);
            }

            auto px = toX (tl.playheadSeconds());
            auto phColour = ctx.session.isRecording() ? theme::bad : theme::playhead;
            g.setColour (phColour.withAlpha (0.15f));
            g.fillRect (Rectangle<float> (px - 2.0f, 0.0f, 5.0f, (float) getHeight()));
            g.setColour (phColour);
            g.fillRect (Rectangle<float> (px - 0.5f, 0.0f, 1.5f, (float) getHeight()));

            g.restoreState();

            g.setColour (theme::raised.withAlpha (0.5f));
            g.fillRect (0, contentHeight(), Timeline::headerWidth, getHeight());
        }

        void paintClip (Graphics& g, te::Clip& clip, te::AudioTrack& track, const Timeline::Row& row)
        {
            auto gm = geometry (clip, row);
            if (gm.x2 < Timeline::headerWidth || gm.x1 > getWidth())
                return;

            auto colour = track.getColour();
            auto selected = isClipSelected (&clip);
            auto hovered = hoverClip == &clip;

            g.setColour (colour.withMultipliedSaturation (0.85f).withAlpha (0.42f));
            g.fillRoundedRectangle (gm.body, 3.0f);

            g.setColour (colour);
            g.fillRoundedRectangle (gm.title, 3.0f);
            g.fillRect (gm.title.withTrimmedTop (8.0f));

            auto onColour = colour.getPerceivedBrightness() > 0.55f ? Colour (0xff111316) : Colours::white;
            g.setColour (onColour);
            g.setFont (theme::ui (11.0f, true));
            auto label = clip.getName();
            if (SessionController::takeLaneOf (clip) >= 0)
            {
                label = ctx.session.laneName (*dynamic_cast<te::AudioTrack*> (clip.getClipTrack()), SessionController::takeLaneOf (clip));
                if (auto sc = (int) clip.state.getProperty ("mixchiveTakeScore", -2); sc >= 0)
                    label << "   score " << sc << ((bool) clip.state.getProperty ("mixchiveTakeBest", false) ? String (CharPointer_UTF8 ("  \xe2\x98\x85 best")) : String());
                else if (sc == -1)
                    label << "   (silent)";
            }
            if (std::abs (gm.gainDb) > 0.05f)
                label << "   " << (gm.gainDb > 0 ? "+" : "") << String (gm.gainDb, 1) << " dB";
            g.drawText (label, gm.title.reduced (6.0f, 0.0f).withRight (jmin (gm.title.getRight(), (float) getWidth())),
                        Justification::centredLeft, true);

            if (auto* wave = dynamic_cast<te::WaveAudioClip*> (&clip))
            {
                if (auto* thumb = thumbnailFor (wave->getOriginalFile()))
                {
                    auto pos = clip.getPosition();
                    auto offset = pos.getOffset().inSeconds();
                    auto zoom = jlimit (0.05f, 3.0f, 0.95f * Decibels::decibelsToGain (gm.gainDb));
                    g.setColour (colour.interpolatedWith (Colours::white, 0.55f).withAlpha (0.95f));
                    thumb->drawChannels (g, gm.content.reduced (0.0f, 3.0f).toNearestInt(), offset, offset + pos.getLength().inSeconds(), zoom);
                }
            }
            else if (auto* midi = dynamic_cast<te::MidiClip*> (&clip))
            {
                auto& seq = midi->getSequence();
                auto& notes = seq.getNotes();
                if (! notes.isEmpty() && gm.content.getWidth() > 4.0f && gm.content.getHeight() > 4.0f)
                {
                    auto range = seq.getNoteNumberRange();
                    int lo = range.getStart(), hi = range.getEnd();
                    if (hi - lo < 12) { int mid = (lo + hi) / 2; lo = mid - 6; hi = mid + 6; }
                    auto& ts = ctx.session.getEdit().tempoSequence;
                    auto pos = clip.getPosition();
                    auto startBeat = ts.toBeats (pos.getStart()).inBeats();
                    auto area = gm.content.reduced (1.0f, 3.0f);
                    const float noteH = jlimit (2.0f, 6.0f, area.getHeight() / (float) (hi - lo + 1));

                    g.setColour (colour.interpolatedWith (Colours::white, 0.72f).withAlpha (0.95f));
                    for (auto* n : notes)
                    {
                        auto t1 = ts.toTime (te::BeatPosition::fromBeats (startBeat + n->getStartBeat().inBeats())).inSeconds();
                        auto t2 = ts.toTime (te::BeatPosition::fromBeats (startBeat + n->getEndBeat().inBeats())).inSeconds();
                        auto nx1 = jmax (gm.x1, toX (t1)), nx2 = jmin (gm.x2, toX (t2));
                        if (nx2 <= nx1) continue;
                        auto frac = (float) (hi - n->getNoteNumber()) / (float) jmax (1, hi - lo);
                        auto ny = area.getY() + frac * jmax (0.0f, area.getHeight() - noteH);
                        g.fillRoundedRectangle (Rectangle<float> (nx1, ny, jmax (2.5f, nx2 - nx1 - 0.5f), noteH), 1.0f);
                    }
                }
            }

            // Fades: the real curve (linear, fast, slow or S), with the area above it shaded
            if (auto* audio = dynamic_cast<te::AudioClipBase*> (&clip))
            {
                auto drawFade = [&] (bool in, double seconds, te::AudioFadeCurve::Type type)
                {
                    if (seconds <= 0.0) return;
                    auto xa = in ? gm.x1 : gm.fadeOutX;
                    auto xb = in ? gm.fadeInX : gm.x2;
                    auto top = gm.content.getY(), bottom = gm.content.getBottom();

                    Path curve, shade;
                    for (int i = 0; i <= 32; ++i)
                    {
                        auto alpha = (float) i / 32.0f;
                        auto gain = te::AudioFadeCurve::alphaToGainForType (type, in ? alpha : 1.0f - alpha);
                        auto pt = Point<float> (xa + (xb - xa) * alpha, bottom - gain * (bottom - top));
                        if (i == 0) curve.startNewSubPath (pt); else curve.lineTo (pt);
                    }
                    shade = curve;
                    shade.lineTo (xb, top);
                    shade.lineTo (xa, top);
                    shade.closeSubPath();
                    g.setColour (theme::bg.withAlpha (0.45f));
                    g.fillPath (shade);
                    g.setColour (onColour.withAlpha (0.85f));
                    g.strokePath (curve, PathStrokeType (1.3f));
                };

                drawFade (true, gm.fadeIn, audio->getFadeInType());
                drawFade (false, gm.fadeOut, audio->getFadeOutType());
            }

            // Smart-tool affordances on hover / selection
            if (hovered || selected)
            {
                g.setColour (theme::text);
                for (auto hx : { gm.fadeInX, gm.fadeOutX })
                    g.fillRect (Rectangle<float> (hx - 3.5f, gm.content.getY() - 3.5f, 7.0f, 7.0f));

                // The dot in the middle of a fade: drag it up or down to bend the curve
                for (auto in : { true, false })
                    if (auto& dot = in ? gm.bendIn : gm.bendOut)
                    {
                        auto z = in ? Zone::fadeInBend : Zone::fadeOutBend;
                        auto lit = (hovered && hoverZone == z) || (selected && dragZone == z);
                        auto d = lit ? 11.0f : 8.0f;
                        auto spot = Rectangle<float> (d, d).withCentre (*dot);
                        g.setColour (theme::bg);
                        g.fillEllipse (spot.expanded (1.5f));
                        g.setColour (lit ? theme::accent : theme::text);
                        g.fillEllipse (spot);
                        if (selected && dragZone == z)
                        {
                            auto level = (gm.content.getBottom() - dot->y) / jmax (1.0f, gm.content.getHeight());
                            auto tag = Rectangle<float> (92.0f, 15.0f).withCentre ({ dot->x, dot->y < gm.content.getCentreY() ? dot->y + 17.0f : dot->y - 17.0f });
                            tag.setX (jmax (tag.getX(), gm.x1 + 4.0f, (float) Timeline::headerWidth + 4.0f));
                            g.setColour (theme::bg.withAlpha (0.85f));
                            g.fillRoundedRectangle (tag, 3.0f);
                            g.setColour (theme::text);
                            g.setFont (theme::mono (10.5f));
                            g.drawText (String (roundToInt (level * 100.0f)) + "%  " + String (Decibels::gainToDecibels (level), 1) + " dB", tag, Justification::centred);
                        }
                    }
                g.setColour (theme::text);

                g.setColour (theme::text.withAlpha (hoverZone == Zone::gain || dragZone == Zone::gain ? 0.9f : 0.35f));
                g.drawHorizontalLine ((int) gm.gainY, gm.x1 + 2.0f, gm.x2 - 2.0f);
            }

            if (dragZone == Zone::gain && selected)
            {
                g.setColour (theme::text);
                g.setFont (theme::mono (11.0f));
                g.drawText ((gm.gainDb > 0 ? "+" : "") + String (gm.gainDb, 1) + " dB", (int) gm.x1 + 6, (int) gm.gainY - 16, 80, 14, Justification::centredLeft);
            }

            if (clip.isMuted())
            {
                g.setColour (theme::bg.withAlpha (0.6f));
                g.fillRoundedRectangle (gm.body, 3.0f);
                g.setColour (theme::dim);
                g.setFont (theme::ui (9.5f, true));
                g.drawText ("MUTED", gm.content.reduced (6.0f, 2.0f), Justification::topRight, false);
            }

            g.setColour (selected ? theme::text : colour.darker (0.3f));
            g.drawRoundedRectangle (gm.body.reduced (0.5f), 3.0f, selected ? 1.8f : 1.0f);
        }

        // On the REC row: a light picture of the take pieces that play (the comp). Edit them on the lanes.
        void paintCompGhost (Graphics& g, te::Clip& clip, te::AudioTrack& track, const Timeline::Row& row)
        {
            auto gm = geometry (clip, row);
            if (gm.x2 < Timeline::headerWidth || gm.x1 > getWidth()) return;
            auto colour = track.getColour();
            g.setColour (colour.withAlpha (0.18f));
            g.fillRoundedRectangle (gm.body, 3.0f);
            if (auto* wave = dynamic_cast<te::WaveAudioClip*> (&clip))
                if (auto* thumb = thumbnailFor (wave->getOriginalFile()))
                {
                    auto pos = clip.getPosition();
                    auto offset = pos.getOffset().inSeconds();
                    g.setColour (colour.interpolatedWith (Colours::white, 0.4f).withAlpha (0.55f));
                    thumb->drawChannels (g, gm.body.reduced (0.0f, 4.0f).toNearestInt(), offset, offset + pos.getLength().inSeconds(), 0.9f);
                }
            g.setColour (colour.withAlpha (0.5f));
            g.drawRoundedRectangle (gm.body.reduced (0.5f), 3.0f, 1.0f);
            g.setFont (theme::ui (9.5f, true));
            g.drawText ("Take " + String (SessionController::takeLaneOf (clip) + 1), gm.body.reduced (6.0f, 3.0f), Justification::topLeft, true);
        }

        // The take being recorded right now, drawn live from the file as it's written.
        void paintRecordingClip (Graphics& g, te::AudioTrack& at, const Timeline::Row& row)
        {
            auto& edit = at.edit;
            auto* epc = edit.getTransport().getCurrentPlaybackContext();
            if (epc == nullptr) return;

            for (auto* idi : edit.getEditInputDevices().getDevicesForTargetTrack (at))
            {
                auto punchIn = idi->getPunchInTime (at.itemID);
                auto t1 = (punchIn >= te::TimePosition() ? punchIn : edit.getTransport().getTimeWhenStarted()).inSeconds();
                auto t2 = epc->getUnloopedPosition().inSeconds();
                if (t2 <= t1) continue;

                // Loop recording: every pass sits on its own lane inside the loop; the track's own row
                // shows the pass being sung now.
                auto from = 0.0, length = t2 - t1;   // the part of the recording this row shows
                String title = "Recording " + at.getName();
                if (auto live = ctx.session.liveLoop (at); live.active)
                {
                    auto pass = row.kind == Timeline::Row::kTake ? row.takeIndex - live.base : live.passes - 1;
                    if (! isPositiveAndBelow (pass, live.passes)) continue;
                    from = pass * live.length;
                    length = jmin (live.length, live.elapsed - from);
                    title = "Take " + String (live.base + pass + 1) + (pass == live.passes - 1 ? "  recording" : "");
                }
                if (length <= 0.0) continue;

                auto x1 = toX (t1);
                auto r = Rectangle<float> (x1, (float) row.y + 2.0f, toX (t1 + length) - x1, (float) row.h - 4.0f);
                g.setColour (theme::bad.withAlpha (0.28f));
                g.fillRoundedRectangle (r, 3.0f);
                auto bar = r.removeFromTop (16.0f);
                g.setColour (theme::bad);
                g.fillRoundedRectangle (bar, 3.0f);
                g.setColour (Colours::white);
                g.setFont (theme::ui (11.0f, true));
                g.drawText (title, bar.reduced (6.0f, 0.0f), Justification::centredLeft, true);

                auto file = idi->getRecordingFile (at.itemID);
                if (file.getFullPathName().isNotEmpty() && file.exists())
                {
                    auto& thumb = recordingThumbs[at.itemID.getRawID()];
                    if (thumb == nullptr)
                        thumb = edit.engine.getRecordingThumbnailManager().getThumbnailFor (file);
                    if (thumb != nullptr && thumb->thumb != nullptr)
                    {
                        // At its real speed: stretching "all of it" over the block made it slide while recording.
                        g.setColour (Colours::white.withAlpha (0.85f));
                        thumb->thumb->drawChannels (g, r.reduced (0.0f, 3.0f).toNearestInt(), from, from + length, 0.95f);
                    }
                }
            }
        }

        void clearRecordingThumbs()   { recordingThumbs.clear(); }

        // One loop-recording pass per lane; the take that plays is highlighted.
        void paintTakeLane (Graphics& g, const Timeline::Row& row)
        {
            auto* at = dynamic_cast<te::AudioTrack*> (row.track.get());
            if (at == nullptr) return;
            auto colour = at->getColour();

            for (auto* clip : at->getClips())
            {
                auto files = SessionController::takeFiles (*clip);
                if (! isPositiveAndBelow (row.takeIndex, files.size()))
                    continue;

                auto pos = clip->getPosition();
                auto r = Rectangle<float> (toX (pos.getStart().inSeconds()), (float) row.y + 2.0f,
                                           toX (pos.getEnd().inSeconds()) - toX (pos.getStart().inSeconds()), (float) row.h - 4.0f);
                auto playing = SessionController::currentTakeIndex (*clip) == row.takeIndex;
                auto dragging = takeDrag.clip == clip && takeDrag.index == row.takeIndex && takeDrag.moved;

                g.setColour (colour.withAlpha (playing ? 0.40f : 0.16f));
                g.fillRoundedRectangle (r, 3.0f);
                if (auto* thumb = thumbnailFor (files[row.takeIndex]))
                {
                    auto offset = pos.getOffset().inSeconds();
                    g.setColour (playing ? Colours::white.withAlpha (0.9f) : colour.interpolatedWith (Colours::white, 0.4f).withAlpha (0.6f));
                    thumb->drawChannels (g, r.reduced (0.0f, 3.0f).toNearestInt(), offset, offset + pos.getLength().inSeconds(), 0.9f);
                }
                g.setColour (playing ? theme::text : colour.withAlpha (0.6f));
                g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, playing ? 1.6f : 1.0f);
                g.setFont (theme::ui (10.5f, true));
                g.drawText ((playing ? String (CharPointer_UTF8 ("\xe2\x96\xb6 ")) : String()) + "Take " + String (row.takeIndex + 1),
                            r.reduced (6.0f, 2.0f), Justification::topLeft, true);
                if (dragging) { g.setColour (theme::accent.withAlpha (0.2f)); g.fillRoundedRectangle (r, 3.0f); }
            }
        }

        te::Clip* takeClipAt (const Timeline::Row& row, int x)
        {
            if (auto* at = dynamic_cast<te::AudioTrack*> (row.track.get()))
                for (auto* clip : at->getClips())
                    if (clip->getPosition().time.contains (te::TimePosition::fromSeconds (toTime (x)))
                         && SessionController::takeFiles (*clip).size() > row.takeIndex)
                        return clip;
            return nullptr;
        }

        PopupMenu sendToMenu (int baseId, Array<te::AudioTrack*>& targets)
        {
            PopupMenu m;
            for (auto* t : ctx.session.getTracks())
                if (! ctx.session.isRecTrack (*t) && ! ctx.session.isReturn (*t))
                {
                    targets.add (t);
                    m.addItem (baseId + targets.size() - 1, t->getName());
                }
            return m;
        }

        //== Automation lane drawing (Ableton-style) ============================
        float valueToY (const Timeline::Row& row, te::AutomatableParameter& p, float value) const
        {
            auto n = p.valueRange.convertTo0to1 (jlimit (p.valueRange.start, p.valueRange.end, value));
            return (float) row.y + 5.0f + (1.0f - n) * ((float) row.h - 10.0f);
        }

        float yToValue (const Timeline::Row& row, te::AutomatableParameter& p, float y) const
        {
            auto n = jlimit (0.0f, 1.0f, 1.0f - (y - (float) row.y - 5.0f) / ((float) row.h - 10.0f));
            return p.valueRange.convertFrom0to1 (n);
        }

        void paintLane (Graphics& g, const Timeline::Row& row)
        {
            if (row.param == nullptr) return;
            auto& p = *row.param;
            auto& curve = p.getCurve();
            auto colour = row.track->getColour();
            auto left = (float) Timeline::headerWidth, right = (float) getWidth();

            if (curve.getNumPoints() == 0)
            {
                auto y = valueToY (row, p, p.getCurrentBaseValue());
                Path line;
                line.startNewSubPath (left, y);
                line.lineTo (right, y);
                float dashes[] = { 4.0f, 4.0f };
                PathStrokeType (1.2f).createDashedStroke (line, line, dashes, 2);
                g.setColour (colour.withAlpha (0.6f));
                g.fillPath (line);
                g.setColour (theme::dim);
                g.setFont (theme::ui (11.0f));
                g.drawText ("Click to add a point", (int) left + 10, row.y + 4, 200, 14, Justification::centredLeft);
                return;
            }

            Path env, fill;
            auto firstY = valueToY (row, p, curve.getPointValue (0));
            env.startNewSubPath (left, firstY);
            for (int i = 0; i < curve.getNumPoints(); ++i)
                env.lineTo (toX (curve.getPointTime (i).inSeconds()), valueToY (row, p, curve.getPointValue (i)));
            env.lineTo (right, valueToY (row, p, curve.getPointValue (curve.getNumPoints() - 1)));

            fill = env;
            fill.lineTo (right, (float) (row.y + row.h));
            fill.lineTo (left, (float) (row.y + row.h));
            fill.closeSubPath();
            g.setColour (colour.withAlpha (0.13f));
            g.fillPath (fill);
            g.setColour (colour.brighter (0.2f));
            g.strokePath (env, PathStrokeType (1.6f));

            for (int i = 0; i < curve.getNumPoints(); ++i)
            {
                auto x = toX (curve.getPointTime (i).inSeconds());
                if (x < left - 6 || x > right + 6) continue;
                auto y = valueToY (row, p, curve.getPointValue (i));
                auto isSel = selectedPoint.param == row.param.get() && selectedPoint.index == i;
                auto isHover = hoverPoint.param == row.param.get() && hoverPoint.index == i;
                auto r = isSel || isHover ? 5.0f : 3.5f;
                g.setColour (isSel ? theme::text : colour.brighter (0.4f));
                g.fillEllipse (x - r, y - r, r * 2, r * 2);
                g.setColour (theme::bg);
                g.drawEllipse (x - r, y - r, r * 2, r * 2, 1.0f);

                if (isSel && draggingPoint)
                {
                    g.setColour (theme::text);
                    g.setFont (theme::mono (11.0f));
                    g.drawText (p.valueToString (curve.getPointValue (i)) + " " + p.getLabel(), (int) x + 8, (int) y - 16, 120, 14, Justification::centredLeft);
                }
            }
        }

        struct PointRef { te::AutomatableParameter* param = nullptr; int index = -1; };

        PointRef pointAt (const Timeline::Row& row, Point<int> pt) const
        {
            if (row.param == nullptr) return {};
            auto& curve = row.param->getCurve();
            for (int i = 0; i < curve.getNumPoints(); ++i)
            {
                auto x = toX (curve.getPointTime (i).inSeconds());
                auto y = valueToY (row, *row.param, curve.getPointValue (i));
                if (pt.toFloat().getDistanceFrom ({ x, y }) <= 7.0f)
                    return { row.param.get(), i };
            }
            return {};
        }

        AudioThumbnail* thumbnailFor (const File& f)
        {
            if (! f.existsAsFile())
                return nullptr;

            auto key = f.getFullPathName();
            auto it = thumbnails.find (key);
            if (it == thumbnails.end())
            {
                auto thumb = std::make_unique<AudioThumbnail> (256, formats, thumbnailCache);
                thumb->setSource (new FileInputSource (f));
                thumb->addChangeListener (this);
                it = thumbnails.emplace (key, std::move (thumb)).first;
            }
            return it->second.get();
        }

        void changeListenerCallback (ChangeBroadcaster*) override { repaint(); }

        void updatePlayhead()
        {
            auto x = (int) toX (tl.playheadSeconds());
            if (x != lastPlayheadX)
            {
                repaint (lastPlayheadX - 3, 0, 7, getHeight());
                repaint (x - 3, 0, 7, getHeight());
                lastPlayheadX = x;
            }
        }

        //== Mouse ==============================================================
        bool isClipSelected (te::Clip* c) const
        {
            for (auto& sel : selection)
                if (sel.get() == c) return true;
            return false;
        }

        struct Orig { te::Clip::Ptr clip; double start = 0, end = 0, fadeIn = 0, fadeOut = 0; float gain = 0; };

        void captureOrigs()
        {
            origs.clear();
            for (auto& c : selection)
            {
                Orig o;
                o.clip = c;
                auto pos = c->getPosition();
                o.start = pos.getStart().inSeconds();
                o.end = pos.getEnd().inSeconds();
                if (auto* a = dynamic_cast<te::AudioClipBase*> (c.get()))
                {
                    o.gain = a->getGainDB();
                    o.fadeIn = a->getFadeIn().inSeconds();
                    o.fadeOut = a->getFadeOut().inSeconds();
                }
                origs.push_back (o);
            }
        }

        const Orig* primaryOrig() const
        {
            for (auto& o : origs)
                if (o.clip == selectedClip) return &o;
            return origs.empty() ? nullptr : &origs.front();
        }

        bool trackIsFrozen (te::Clip& c)
        {
            if (auto* at = dynamic_cast<te::AudioTrack*> (c.getClipTrack()))
                return ctx.session.isFrozen (*at);
            return false;
        }

        void mouseMove (const MouseEvent& e) override
        {
            if (tl.cutTool)
            {
                auto [clip, zone] = hitTestClip (e.getPosition());
                auto newX = clip != nullptr ? (int) toX (tl.snapped (toTime (e.x), e.mods.isAltDown())) : -1;
                if (clip != hoverClip || newX != cutHoverX)
                {
                    hoverClip = clip;
                    cutHoverX = newX;
                    repaint();
                }
                setMouseCursor (clip != nullptr ? MouseCursor::IBeamCursor : MouseCursor::NormalCursor);
                return;
            }

            auto [clip, zone] = hitTestClip (e.getPosition());
            PointRef hp;
            if (auto* row = rowAt (e.y); row != nullptr && row->kind == Timeline::Row::kLane && e.x > Timeline::headerWidth)
                hp = pointAt (*row, e.getPosition());

            if (clip != hoverClip || zone != hoverZone || hp.index != hoverPoint.index || hp.param != hoverPoint.param)
            {
                hoverClip = clip;
                hoverZone = zone;
                hoverPoint = hp;
                repaint();
            }

            switch (zone)
            {
                case Zone::trimStart:
                case Zone::trimEnd:   setMouseCursor (MouseCursor::LeftRightResizeCursor); break;
                case Zone::gain:      setMouseCursor (MouseCursor::UpDownResizeCursor); break;
                case Zone::fadeIn:
                case Zone::fadeOut:   setMouseCursor (MouseCursor::CrosshairCursor); break;
                case Zone::fadeInBend:
                case Zone::fadeOutBend: setMouseCursor (MouseCursor::UpDownResizeCursor); break;
                case Zone::body:      setMouseCursor (MouseCursor::DraggingHandCursor); break;
                default:              setMouseCursor (hp.index >= 0 ? MouseCursor::PointingHandCursor : MouseCursor::NormalCursor); break;
            }
        }

        void mouseExit (const MouseEvent&) override
        {
            hoverClip = nullptr;
            hoverZone = Zone::none;
            hoverPoint = {};
            repaint();
        }

        void mouseDown (const MouseEvent& e) override
        {
            grabKeyboardFocus();
            if (e.x < Timeline::headerWidth)
                return;

            // A selection box always starts where you press, whatever path below handles the click.
            band.reset();
            bandStart = e.getPosition();
            bandBaseSelection = selection;

            auto* row = rowAt (e.y);

            // Automation lane: select / add a point
            if (row != nullptr && row->kind == Timeline::Row::kLane && row->param != nullptr)
            {
                ctx.session.beginAction ("Automation " + row->param->getParameterName());
                laneRow = *row;
                auto hit = pointAt (*row, e.getPosition());
                auto& curve = row->param->getCurve();

                if (e.mods.isPopupMenu())
                {
                    if (hit.index >= 0) { curve.removePoint (hit.index); selectedPoint = {}; repaint(); }
                    return;
                }

                if (hit.index < 0)
                {
                    auto t = tl.snapped (toTime (e.x), e.mods.isAltDown());
                    auto v = yToValue (*row, *row->param, (float) e.y);
                    hit = { row->param.get(), curve.addPoint (te::TimePosition::fromSeconds (t), v, 0.0f) };
                }

                selectedPoint = hit;
                selection.clear();
                selectedClip = nullptr;
                draggingPoint = true;
                dragValueStart = curve.getPointValue (hit.index);
                repaint();
                return;
            }

            // Take lane: pick this take, drag it down to a track, or right-click to send it
            if (row != nullptr && row->kind == Timeline::Row::kTake && hitTestClip (e.getPosition()).first == nullptr
                 && takeClipAt (*row, e.x) != nullptr)   // an empty part of a take lane works like empty playlist: a selection box
            {
                takeDrag = {};
                if (auto* clip = takeClipAt (*row, e.x))
                {
                    auto t = toTime (e.x);
                    if (e.mods.isPopupMenu() && takePiece.clip != nullptr && takePiece.index == row->takeIndex && t >= takePiece.from && t <= takePiece.to)
                    {
                        showPieceMenu();
                        return;
                    }

                    takeDrag.clip = clip;
                    takeDrag.index = row->takeIndex;
                    takeDrag.laneY = row->y;
                    takeDrag.laneH = row->h;
                    takeDrag.selecting = e.mods.isShiftDown() && ! e.mods.isPopupMenu();
                    takeDrag.swipeFrom = takeDrag.swipeTo = tl.snapped (t, e.mods.isAltDown());
                    if (! takeDrag.selecting) takePiece = {};
                    else { selection.clear(); selectedClip = nullptr; }

                    if (e.mods.isPopupMenu())
                    {
                        Array<te::AudioTrack*> targets;
                        PopupMenu m;
                        m.addSectionHeader ("Take " + String (row->takeIndex + 1));
                        m.addItem (1, "Listen to this take (use it on REC)");
                        m.addSubMenu ("Send to", sendToMenu (100, targets));
                        Array<te::AudioTrack*> compTargets;
                        if (ctx.session.compPieces (*clip).size() > 1)
                            m.addSubMenu ("Send the comp (what plays now) to", sendToMenu (500, compTargets));
                        te::Clip::Ptr c (clip);
                        auto idx = row->takeIndex;
                        m.showMenuAsync (PopupMenu::Options(), [this, c, idx, targets, compTargets] (int r)
                        {
                            if (r == 1) ctx.session.chooseTake (*c, idx);
                            if (r >= 500 && r - 500 < compTargets.size())
                            {
                                ctx.session.sendCompTo (*c, *compTargets[r - 500]);
                                ctx.showMessage ("Comp sent to " + compTargets[r - 500]->getName() + " (same timing, every piece keeps its takes).");
                            }
                            if (r >= 100 && r - 100 < targets.size())
                            {
                                ctx.session.sendTakeTo (*c, idx, *targets[r - 100]);
                                ctx.showMessage ("Take " + String (idx + 1) + " sent to " + targets[r - 100]->getName() + ".");
                            }
                        });
                        takeDrag = {};
                    }
                }
                return;
            }

            auto [clip, zone] = hitTestClip (e.getPosition());

            // Take lanes: a click on a take's waveform uses that piece; a drag across it uses that stretch.
            // (Drag a take by its name bar to move it.)
            if (clip != nullptr && zone == Zone::body && row != nullptr && row->kind == Timeline::Row::kTake && takeCompMode
                 && ! tl.cutTool && ! e.mods.isPopupMenu() && ! e.mods.isShiftDown() && ! e.mods.isCommandDown()
                 && (float) e.y > geometry (*clip, *row).title.getBottom())
            {
                laneSwipe = {};
                laneSwipe.track = rowAudio (*row);
                laneSwipe.lane = row->takeIndex;
                laneSwipe.clip = clip;
                laneSwipe.from = laneSwipe.to = tl.snapped (toTime (e.x), e.mods.isAltDown());
                laneSwipe.active = true;
                selection.clear();
                selection.add (clip);
                selectedClip = clip;
                repaint();
                return;
            }

            selectedPoint = {};
            moved = false;
            duplicatedForDrag = false;
            pendingDeselect = nullptr;
            band.reset();

            if (clip != nullptr && trackIsFrozen (*clip))
            {
                ctx.showMessage ("This track is frozen. Right-click its name and choose Unfreeze to edit it.");
                return;
            }

            // Cut tool: one click cuts the clip at that point (on the grid; hold Option for anywhere)
            if (tl.cutTool && clip != nullptr && ! e.mods.isPopupMenu())
            {
                auto at = tl.snapped (toTime (e.x), e.mods.isAltDown());
                if (auto right = ctx.session.splitClip (*clip, at))
                {
                    selection = { right };
                    selectedClip = right;
                }
                repaint();
                return;
            }

            if (clip != nullptr)
            {
                takePiece = {};   // Cmd+C is about this clip now
                if (e.mods.isShiftDown())
                {
                    if (isClipSelected (clip)) pendingDeselect = clip;   // removed on mouse-up if it wasn't a drag
                    else selection.add (clip);
                }
                else if (! isClipSelected (clip))
                {
                    selection.clear();
                    selection.add (clip);
                }

                selectedClip = clip;
                dragZone = zone;
                dragMouseSeconds = toTime (e.x);
                captureOrigs();
                recOrigin = false;
                if (auto* ct = dynamic_cast<te::AudioTrack*> (clip->getClipTrack()))
                    recOrigin = ctx.session.isRecTrack (*ct);

                static const char* names[] = { "", "Move clip", "Trim clip start", "Trim clip end", "Fade in", "Fade out", "Clip gain", "Bend fade-in", "Bend fade-out" };
                ctx.session.beginAction (names[(int) zone]);

                if (e.mods.isPopupMenu())
                    showClipMenu (*clip, toTime (e.x));
            }
            else
            {
                if (! e.mods.isShiftDown())
                    selection.clear();
                selectedClip = nullptr;
                dragZone = Zone::none;
                bandStart = e.getPosition();
                bandBaseSelection = selection;

                if (e.mods.isPopupMenu() && row != nullptr && row->kind == Timeline::Row::kTrack)
                {
                    if (auto* at = row->audio(); at != nullptr && ! ctx.session.isRecTrack (*at) && ! ctx.session.isReturn (*at))
                    {
                        auto atTime = jmax (0.0, tl.snapped (toTime (e.x), e.mods.isAltDown()));
                        PopupMenu m;
                        m.addSectionHeader (at->getName());
                        m.addItem (1, "New MIDI clip (4 bars)");
                        m.addItem (2, "New MIDI clip && open Piano Roll");
                        te::AudioTrack::Ptr trackPtr (at);
                        m.showMenuAsync (PopupMenu::Options(), [safe = SafePointer<Rows> (this), trackPtr, atTime] (int r)
                        {
                            if (safe == nullptr || trackPtr == nullptr || r == 0) return;
                            auto barSec = 4.0 * 60.0 / jmax (20.0, safe->ctx.session.getBpm());
                            if (auto mc = safe->ctx.session.addMidiClip (*trackPtr, atTime, barSec * 4.0))
                            {
                                if (r == 2 && safe->ctx.openPianoRoll)
                                    safe->ctx.openPianoRoll (mc.get());
                                else
                                    safe->repaint();
                            }
                        });
                    }
                }
            }

            if (row != nullptr)
                ctx.session.selectTrack (row->track.get());

            repaint();
        }

        void mouseDrag (const MouseEvent& e) override
        {
            if (laneSwipe.active)
            {
                laneSwipe.to = tl.snapped (toTime (e.x), e.mods.isAltDown());
                repaint();
                return;
            }
            if (e.mods.isPopupMenu())
                return;

            // Automation point
            if (draggingPoint && selectedPoint.param != nullptr)
            {
                auto& curve = selectedPoint.param->getCurve();
                if (! isPositiveAndBelow (selectedPoint.index, curve.getNumPoints())) return;

                auto t = tl.snapped (toTime (e.x), e.mods.isAltDown());
                auto lo = selectedPoint.index > 0 ? curve.getPointTime (selectedPoint.index - 1).inSeconds() : 0.0;
                auto hi = selectedPoint.index < curve.getNumPoints() - 1 ? curve.getPointTime (selectedPoint.index + 1).inSeconds() : 1.0e9;
                t = jlimit (lo, hi, t);

                float v;
                if (e.mods.isShiftDown())   // fine adjust
                {
                    auto& p = *selectedPoint.param;
                    auto n0 = p.valueRange.convertTo0to1 (dragValueStart);
                    v = p.valueRange.convertFrom0to1 (jlimit (0.0f, 1.0f, n0 - (float) e.getDistanceFromDragStartY() / ((float) laneRow.h * 10.0f)));
                }
                else
                {
                    v = yToValue (laneRow, *selectedPoint.param, (float) e.y);
                }

                selectedPoint.index = curve.movePoint (selectedPoint.index, te::TimePosition::fromSeconds (t), v, false);
                repaint();
                return;
            }

            // Dragging a take down to a track
            if (takeDrag.clip != nullptr)
            {
                if (e.getDistanceFromDragStart() > 4) takeDrag.moved = true;
                takeDrag.hoverRow = -1;

                // Sideways along the take's own lane: swipe comping. Off the lane onto a track: send the take.
                if (takeDrag.selecting)
                {
                    auto a = takeDrag.swipeFrom, b = tl.snapped (toTime (e.x), e.mods.isAltDown());
                    takePiece = { takeDrag.clip, takeDrag.index, jmin (a, b), jmax (a, b) };
                    repaint();
                    return;
                }
                if (e.y >= takeDrag.laneY && e.y < takeDrag.laneY + takeDrag.laneH)
                {
                    takeDrag.swiping = takeDrag.moved;
                    takeDrag.swipeTo = tl.snapped (toTime (e.x), e.mods.isAltDown());
                    repaint();
                    return;
                }
                takeDrag.swiping = false;
                if (auto* r = rowAt (e.y))
                    if (auto* at = r->audio(); at != nullptr && ! ctx.session.isRecTrack (*at) && ! ctx.session.isReturn (*at))
                        for (size_t i = 0; i < rows.size(); ++i)
                            if (&rows[i] == r) takeDrag.hoverRow = (int) i;
                repaint();
                return;
            }

            // Rubber-band selection
            if (selectedClip == nullptr)
            {
                if (e.getDistanceFromDragStart() < 4) return;
                band = Rectangle<int> (bandStart, e.getPosition());
                selection = bandBaseSelection;
                for (auto& row : rows)
                    if (auto* at = rowAudio (row))
                        for (auto* c : at->getClips())
                            if (clipOnRow (*c, row) && geometry (*c, row).body.toNearestInt().intersects (*band) && ! isClipSelected (c))
                                selection.add (c);
                repaint();
                return;
            }

            auto* primary = primaryOrig();
            if (primary == nullptr) return;

            auto now = toTime (e.x);
            auto free = e.mods.isAltDown();   // Option/Alt: ignore the grid

            switch (dragZone)
            {
                case Zone::trimStart:
                {
                    auto delta = tl.snapped (now, free) - primary->start;
                    for (auto& o : origs) ctx.session.trimClipStart (*o.clip, o.start + delta);
                    break;
                }
                case Zone::trimEnd:
                {
                    auto delta = tl.snapped (now, free) - primary->end;
                    for (auto& o : origs) ctx.session.trimClipEnd (*o.clip, o.end + delta);
                    break;
                }
                case Zone::fadeIn:
                case Zone::fadeOut:
                {
                    auto in = dragZone == Zone::fadeIn;
                    auto length = in ? now - primary->start : primary->end - now;

                    // The handle sets the length and keeps the shape; the dot in the middle bends it.
                    for (auto& o : origs)
                        ctx.session.setClipFade (*o.clip, in, length);
                    break;
                }
                case Zone::fadeInBend:
                case Zone::fadeOutBend:
                {
                    // The dot follows the mouse; hold Shift for fine steps.
                    auto* row = rowAt (e.getMouseDownY());
                    if (row == nullptr) break;
                    auto gm = geometry (*primary->clip, *row);
                    auto y = (float) e.getMouseDownY() + (float) e.getDistanceFromDragStartY() * (e.mods.isShiftDown() ? 0.2f : 1.0f);
                    auto level = jlimit (0.02f, 0.98f, (gm.content.getBottom() - y) / jmax (1.0f, gm.content.getHeight()));
                    for (auto& o : origs)
                        if (o.clip == primary->clip || (dragZone == Zone::fadeInBend ? o.fadeIn : o.fadeOut) > 0.0)
                            ctx.session.setClipFadeBend (*o.clip, dragZone == Zone::fadeInBend, level);
                    break;
                }
                case Zone::gain:
                {
                    auto* row = rowAt (e.getMouseDownY());
                    auto h = row != nullptr ? (float) row->h - 20.0f : 70.0f;
                    auto scale = e.mods.isShiftDown() ? 0.1f : 1.0f;
                    auto delta = -scale * 42.0f * (float) e.getDistanceFromDragStartY() / h;
                    for (auto& o : origs) ctx.session.setClipGain (*o.clip, o.gain + delta);
                    break;
                }
                case Zone::body:
                {
                    if (! moved && std::abs (e.getDistanceFromDragStartX()) < 3 && std::abs (e.getDistanceFromDragStartY()) < 3)
                        return;

                    // Shift-drag: drag copies of the selection (originals stay put)
                    if (e.mods.isShiftDown() && ! duplicatedForDrag)
                    {
                        Array<te::Clip::Ptr> copies;
                        te::Clip::Ptr newPrimary;
                        for (auto& o : origs)
                            if (auto copy = te::duplicateClip (*o.clip))
                            {
                                if (o.clip == selectedClip) newPrimary = copy;
                                copies.add (copy);
                            }
                        selection = copies;
                        selectedClip = newPrimary != nullptr ? newPrimary : (copies.isEmpty() ? nullptr : copies.getFirst());
                        captureOrigs();
                        primary = primaryOrig();
                        duplicatedForDrag = true;
                        pendingDeselect = nullptr;
                        if (primary == nullptr) return;
                    }

                    // Decide the drag's direction once it starts. A mostly vertical drag (to another track)
                    // keeps the clip's timing until you clearly pull it sideways (24 px), so a wobble of the
                    // hand doesn't slide it.
                    if (! moved)
                        sidewaysLocked = std::abs (e.getDistanceFromDragStartY()) > std::abs (e.getDistanceFromDragStartX());
                    if (sidewaysLocked && std::abs (e.getDistanceFromDragStartX()) > 24)
                        sidewaysLocked = false;

                    // Move in whole grid steps from where the clip is, instead of snapping its start to the
                    // nearest grid line: a clip that sits between grid lines no longer jumps on the first move.
                    auto raw = sidewaysLocked ? 0.0 : now - dragMouseSeconds;
                    auto delta = free ? raw : tl.snapped (primary->start + raw) - tl.snapped (primary->start);
                    if (primary->start + delta < 0.0)
                        delta = -primary->start;

                    // Takes dragged off the REC track keep their exact timing (hold Option to slide them).
                    auto stillOnRec = [&]
                    {
                        auto* ct = dynamic_cast<te::AudioTrack*> (selectedClip->getClipTrack());
                        return ct != nullptr && ctx.session.isRecTrack (*ct);
                    };
                    if (! free && recOrigin && ! stillOnRec())   // takes slide freely on the lanes; off REC they keep their timing
                        delta = 0.0;

                    for (auto& o : origs)
                        o.clip->setStart (te::TimePosition::fromSeconds (jmax (0.0, o.start + delta)), false, true);

                    // A single clip can also move to another track.
                    // A single clip can also move to another track, or to another take lane under REC.
                    if (selection.size() == 1)
                        if (auto* row = rowAt (e.y))
                            if (auto* at = rowAudio (*row); at != nullptr && ! ctx.session.isReturn (*at))
                            {
                                auto lane = row->kind == Timeline::Row::kTake ? row->takeIndex : -1;
                                auto wasLane = SessionController::takeLaneOf (*selectedClip);
                                if (selectedClip->getClipTrack() != at)
                                    selectedClip->moveTo (*at);
                                if (wasLane != lane)
                                {
                                    ctx.session.setTakeLane (*selectedClip, lane);
                                    if (wasLane >= 0 && ! ctx.session.isRecTrack (*at))
                                        selectedClip->setMuted (false);   // a take dragged onto a vocal track should play
                                }
                            }
                    break;
                }
                default: break;
            }

            moved = true;
            pendingDeselect = nullptr;
            repaint();
        }

        void mouseUp (const MouseEvent&) override
        {
            if (laneSwipe.active)
            {
                auto sw = laneSwipe;
                laneSwipe = {};
                if (sw.track != nullptr && sw.clip != nullptr)
                {
                    auto& s = ctx.session;
                    auto name = s.laneName (*sw.track, sw.lane);
                    if (std::abs (sw.to - sw.from) < 0.02)
                    {
                        // One click: this whole piece (a line, after "split at phrases") plays from this take
                        auto pos = sw.clip->getPosition();
                        s.compLaneRange (*sw.track, sw.lane, pos.getStart().inSeconds(), pos.getEnd().inSeconds());
                        ctx.showMessage (name + " plays here. Drag across a take to use just a stretch; drag the name bar to move it.");
                    }
                    else
                    {
                        s.compLaneRange (*sw.track, sw.lane, jmin (sw.from, sw.to), jmax (sw.from, sw.to));
                        ctx.showMessage (name + " plays from " + String (jmin (sw.from, sw.to), 2) + " s to " + String (jmax (sw.from, sw.to), 2)
                                         + " s, with short crossfades. Cmd+Z undoes.");
                    }
                    selection.clear();
                    selectedClip = nullptr;
                }
                repaint();
                return;
            }
            if (takeDrag.clip != nullptr)
            {
                te::Clip::Ptr c (takeDrag.clip);
                if (takeDrag.selecting)
                {
                    if (takePiece.to - takePiece.from > 0.02)
                        ctx.showMessage ("Piece of take " + String (takePiece.index + 1) + " selected (" + String (takePiece.to - takePiece.from, 2)
                                         + " s). Cmd+C copies it; click a vocal track and Cmd+V puts it there in time (Shift+Cmd+V: at the playhead).");
                    else
                        takePiece = {};
                    takeDrag = {};
                    repaint();
                    return;
                }
                if (takeDrag.swiping)
                {
                    auto a = jmin (takeDrag.swipeFrom, takeDrag.swipeTo), b = jmax (takeDrag.swipeFrom, takeDrag.swipeTo);
                    ctx.session.compTakeRange (*c, takeDrag.index, a, b);
                    ctx.showMessage ("Comp: take " + String (takeDrag.index + 1) + " from " + String (a, 2) + " s to " + String (b, 2)
                                     + " s. Swipe other takes to build the best version; right-click a take to send the comp to a track.");
                }
                else if (! takeDrag.moved)
                    ctx.session.chooseTake (*c, takeDrag.index);
                else if (isPositiveAndBelow (takeDrag.hoverRow, (int) rows.size()))
                    if (auto* at = rows[(size_t) takeDrag.hoverRow].audio())
                    {
                        ctx.session.sendTakeTo (*c, takeDrag.index, *at);
                        ctx.showMessage ("Take " + String (takeDrag.index + 1) + " moved to " + at->getName() + " (same timing).");
                    }
                takeDrag = {};
                repaint();
                return;
            }

            if (pendingDeselect != nullptr && ! moved)
            {
                for (int i = selection.size(); --i >= 0;)
                    if (selection[i].get() == pendingDeselect)
                        selection.remove (i);
                if (selectedClip.get() == pendingDeselect)
                    selectedClip = selection.isEmpty() ? nullptr : selection.getLast();
            }

            if (moved && dragZone == Zone::body)
                ctx.session.cutUnder (selection);   // what it was dropped on is cut away there
            if (moved || draggingPoint)
                ctx.session.notifyChanged();

            moved = false;
            draggingPoint = false;
            dragZone = Zone::none;
            pendingDeselect = nullptr;
            band.reset();
            repaint();
        }

        void mouseDoubleClick (const MouseEvent& e) override
        {
            // Double-click a fade's dot: straight again
            if (auto [clip, zone] = hitTestClip (e.getPosition()); clip != nullptr && (zone == Zone::fadeInBend || zone == Zone::fadeOutBend))
            {
                ctx.session.setClipFadeBend (*clip, zone == Zone::fadeInBend, 0.5f);
                repaint();
                return;
            }

            // Double-click a clip: Piano Roll for MIDI clips, pitch editor for audio clips
            if (auto [clip, zone] = hitTestClip (e.getPosition()); clip != nullptr && zone == Zone::body && ! trackIsFrozen (*clip))
            {
                if (auto* midi = dynamic_cast<te::MidiClip*> (clip))
                {
                    if (ctx.openPianoRoll) ctx.openPianoRoll (midi);
                    return;
                }
                openPitchEditor (ctx, *clip);
                return;
            }

            if (auto* row = rowAt (e.y); row != nullptr && row->kind == Timeline::Row::kLane)
            {
                auto hit = pointAt (*row, e.getPosition());
                if (hit.index >= 0)
                {
                    ctx.session.beginAction ("Delete automation point");
                    row->param->getCurve().removePoint (hit.index);
                    selectedPoint = {};
                    repaint();
                }
            }
        }

        void paintOverChildren (Graphics& g) override
        {
            if (reorderTarget && reorderTarget->track != nullptr)
            {
                if (reorderTarget->intoBus)
                {
                    g.setColour (theme::accent.withAlpha (0.14f));
                    g.fillRect (reorderTarget->busRow);
                    g.setColour (theme::accent);
                    g.drawRect (reorderTarget->busRow, 2);
                }
                else
                {
                    g.setColour (theme::accent);
                    g.fillRect (reorderTarget->indent, reorderTarget->lineY - 1, getWidth() - reorderTarget->indent, 3);
                    g.fillEllipse ((float) reorderTarget->indent - 4.0f, (float) reorderTarget->lineY - 4.0f, 8.0f, 8.0f);
                }
            }

            if (band)
            {
                g.setColour (theme::accent.withAlpha (0.12f));
                g.fillRect (*band);
                g.setColour (theme::accent);
                g.drawRect (*band, 1);
            }
        }

        // FL Studio style: Cmd/Ctrl + wheel zooms around the mouse, Shift or sideways scrolls the song,
        // plain wheel scrolls the tracks. Trackpads move 1:1; wheel notches glide.
        void mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w) override
        {
            auto laneX = (float) jmax (0, e.x - Timeline::headerWidth);
            auto zoomKey = e.mods.isCommandDown() || e.mods.isCtrlDown();

            if (zoomKey)
            {
                if (w.isSmooth) tl.zoomAround (std::exp (w.deltaY * 1.6), laneX);
                else            tl.zoomAroundSmooth (w.deltaY > 0 ? 1.3 : 1.0 / 1.3, laneX);
            }
            else if (e.mods.isShiftDown() || std::abs (w.deltaX) > std::abs (w.deltaY))
            {
                auto d = e.mods.isShiftDown() ? (std::abs (w.deltaY) > std::abs (w.deltaX) ? w.deltaY : w.deltaX) : w.deltaX;
                auto pixels = -d * (w.isSmooth ? 700.0 : 420.0);
                if (w.isSmooth) tl.scrollTo (tl.scrollSeconds + pixels / tl.pixelsPerSecond);
                else            tl.scrollBySmooth (pixels / tl.pixelsPerSecond);
            }
            else if (! w.isSmooth)
            {
                tl.scrollVerticalSmooth (roundToInt (-w.deltaY * 520.0));
            }
            else
            {
                Component::mouseWheelMove (e, w);
            }
        }

        void mouseMagnify (const MouseEvent& e, float scale) override
        {
            tl.zoomAround (scale, (float) jmax (0, e.x - Timeline::headerWidth));
        }

        //== Keys ===============================================================
        bool keyPressed (const KeyPress& k) override
        {
            if (InsertSlot::handleKeyForHoveredSlot (k))   // Cmd+C/V/D on a plugin slot under the mouse
                return true;

            auto cmd = ModifierKeys::commandModifier;

            // Takes: copy a selected piece, paste it on the selected track, flip takes
            if (k == KeyPress ('c', cmd, 0) && takePiece.clip != nullptr)
            {
                takeClipboard() = takePiece;
                SessionController::forgetCopiedClips();
                ctx.showMessage ("Copied take " + String (takePiece.index + 1) + " piece. Click a vocal track and press Cmd+V.");
                return true;
            }
            if (k == KeyPress ('c', cmd, 0))
            {
                if (selection.isEmpty()) { ctx.showMessage ("Select one or more clips first, then Cmd+C copies them."); return true; }
                auto n = ctx.session.copyClips (selection);
                takeClipboard() = {};
                ctx.showMessage ((n == 1 ? String ("Clip copied.") : String (n) + " clips copied.")
                                 + " Cmd+V pastes at the playhead; click another track first to paste there.");
                repaint();
                return true;
            }
            if (k == KeyPress ('v', cmd, 0) && takeClipboard().clip == nullptr)
            {
                String error;
                auto made = ctx.session.pasteClips (tl.playheadSeconds(), error);
                if (made.isEmpty()) { ctx.showMessage (error); return true; }
                selection = made;
                selectedClip = made.getFirst();
                ctx.showMessage ((made.size() == 1 ? String ("Pasted") : "Pasted " + String (made.size()) + " clips") + " at the playhead. Cmd+Z undoes it.");
                repaint();
                return true;
            }
            if ((k == KeyPress ('v', cmd, 0) || k == KeyPress ('v', cmd | ModifierKeys::shiftModifier, 0)) && takeClipboard().clip != nullptr)
            {
                if (auto* target = pasteTarget())
                    pastePiece (*target, k.getModifiers().isShiftDown());
                else
                    ctx.showMessage ("Click the vocal track to paste on first (not REC).");
                return true;
            }
            if (k.getTextCharacter() == '[' || k.getTextCharacter() == ']')
                return flipTakeAtPlayhead (k.getTextCharacter() == ']' ? 1 : -1);

            if (k == KeyPress::deleteKey || k == KeyPress::backspaceKey)
            {
                if (selectedPoint.param != nullptr)
                {
                    ctx.session.beginAction ("Delete automation point");
                    selectedPoint.param->getCurve().removePoint (selectedPoint.index);
                    selectedPoint = {};
                    repaint();
                    return true;
                }
                if (! selection.isEmpty())
                {
                    deleteSelection();
                    return true;
                }
            }

            // Shift + arrows: nudge the selected clips. Left/right one grid step (add Option for 10 ms),
            // up/down to the track above or below.
            if (k.getModifiers().isShiftDown() && ! k.getModifiers().isCommandDown() && ! selection.isEmpty())
            {
                auto code = k.getKeyCode();
                if (code == KeyPress::leftKey || code == KeyPress::rightKey)
                {
                    auto step = k.getModifiers().isAltDown() ? 0.01 : tl.gridUnit();
                    nudgeSelection (code == KeyPress::leftKey ? -step : step);
                    return true;
                }
                if (code == KeyPress::upKey || code == KeyPress::downKey)
                {
                    moveSelectionToTrack (code == KeyPress::upKey ? -1 : 1);
                    return true;
                }
            }

            if (ctx.session.isShootoutRunning() && (k == KeyPress ('k') || k == KeyPress (KeyPress::returnKey) || k == KeyPress::escapeKey))
            {
                ctx.session.stopShootout (true);
                repaint();
                return true;
            }
            if (k == KeyPress::escapeKey)      { selection.clear(); selectedClip = nullptr; takePiece = {}; repaint(); return true; }
            if (k == KeyPress ('e', cmd, 0))   { splitAtPlayhead(); return true; }
            if (k == KeyPress ('m', cmd, 0))
            {
                if (selection.isEmpty()) { ctx.showMessage ("Select a clip first, then Cmd+M mutes or unmutes it."); return true; }
                auto muted = ctx.session.toggleClipMute (selection);
                ctx.showMessage (muted > 0 ? String (muted) + (muted == 1 ? " clip muted" : " clips muted") + " (Cmd+M again to unmute)."
                                           : String (selection.size()) + (selection.size() == 1 ? " clip unmuted." : " clips unmuted."));
                repaint();
                return true;
            }
            if (k == KeyPress ('d', cmd, 0))   { duplicateSelection(); return true; }
            if (k == KeyPress ('a', cmd, 0))
            {
                selection.clear();
                for (auto& row : rows)
                    if (auto* at = rowAudio (row))
                        for (auto* c : at->getClips())
                            if (clipOnRow (*c, row))
                                selection.add (c);
                selectedClip = selection.isEmpty() ? nullptr : selection.getFirst();
                repaint();
                return true;
            }
            return false;
        }

        void nudgeSelection (double seconds)
        {
            auto earliest = 1.0e12;
            for (auto& c : selection)
                earliest = jmin (earliest, c->getPosition().getStart().inSeconds());
            if (earliest + seconds < 0.0)
                seconds = -earliest;
            if (std::abs (seconds) < 1.0e-9)
                return;

            ctx.session.beginAction ("Nudge clips");
            for (auto& c : selection)
                c->setStart (c->getPosition().getStart() + te::TimeDuration::fromSeconds (seconds), false, true);
            ctx.session.cutUnder (selection);
            ctx.session.notifyChanged();
            repaint();
        }

        void moveSelectionToTrack (int direction)
        {
            // Tracks a clip can live on, top to bottom (no returns).
            Array<te::AudioTrack*> lanes;
            for (auto& row : rows)
                if (auto* at = row.audio(); at != nullptr && row.kind == Timeline::Row::kTrack && ! ctx.session.isReturn (*at))
                    lanes.addIfNotAlreadyThere (at);

            Array<std::pair<te::Clip::Ptr, te::AudioTrack*>> moves;
            for (auto& c : selection)
            {
                auto from = lanes.indexOf (dynamic_cast<te::AudioTrack*> (c->getClipTrack()));
                auto to = from + direction;
                if (from < 0 || ! isPositiveAndBelow (to, lanes.size()))
                {
                    ctx.showMessage (direction < 0 ? "Already on the top track." : "Already on the bottom track.");
                    return;
                }
                moves.add ({ c, lanes[to] });
            }

            ctx.session.beginAction ("Move clips to another track");
            for (auto& [clip, track] : moves)
            {
                clip->moveTo (*track);
                if (SessionController::takeLaneOf (*clip) >= 0 && ! ctx.session.isRecTrack (*track))
                {
                    ctx.session.setTakeLane (*clip, -1);
                    clip->setMuted (false);
                }
            }
            ctx.session.cutUnder (selection);
            if (! moves.isEmpty())
                ctx.session.selectTrack (moves.getFirst().second);
            ctx.session.notifyChanged();
            repaint();
        }

        void duplicateSelection()
        {
            if (selection.isEmpty()) return;
            ctx.session.beginAction ("Duplicate clips");
            Array<te::Clip::Ptr> copies;
            for (auto& c : selection)
                if (auto copy = te::duplicateClip (*c))
                {
                    copy->setStart (c->getPosition().getEnd(), false, true);
                    copies.add (copy);
                }
            selection = copies;
            selectedClip = copies.isEmpty() ? nullptr : copies.getFirst();
            ctx.session.cutUnder (selection);
            ctx.session.notifyChanged();
        }

        void splitAtPlayhead()
        {
            auto t = te::TimePosition::fromSeconds (tl.playheadSeconds());
            Array<te::Clip::Ptr> toSplit;

            for (auto& c : selection)
                if (c->getPosition().time.contains (t))
                    toSplit.add (c);

            // Nothing selected under the playhead: split clips on the selected track (Pro Tools behaviour).
            if (toSplit.isEmpty())
                if (auto* at = dynamic_cast<te::AudioTrack*> (ctx.session.getSelected()))
                    for (auto* c : at->getClips())
                        if (c->getPosition().time.contains (t))
                            toSplit.add (c);

            Array<te::Clip::Ptr> rights;
            for (auto& c : toSplit)
                if (auto right = ctx.session.splitClip (*c, t.inSeconds()))
                    rights.add (right);

            if (! rights.isEmpty())
            {
                selection = rights;
                selectedClip = rights.getFirst();
            }
        }

        void deleteSelection()
        {
            ctx.session.beginAction (selection.size() > 1 ? "Delete " + String (selection.size()) + " clips" : String ("Delete clip"));
            for (auto& c : selection)
                c->removeFromParent();
            selection.clear();
            selectedClip = nullptr;
            ctx.session.notifyChanged();
        }

        void showClipMenu (te::Clip& clip, double atSeconds)
        {
            auto n = selection.size();
            auto plural = n > 1 ? " (" + String (n) + " clips)" : String();

            PopupMenu fadeIn, fadeOut;
            const std::pair<te::AudioFadeCurve::Type, const char*> shapes[] = {
                { te::AudioFadeCurve::linear, "Linear" }, { te::AudioFadeCurve::convex, "Fast (convex)" },
                { te::AudioFadeCurve::concave, "Slow (concave)" }, { te::AudioFadeCurve::sCurve, "S-curve" } };
            auto* a = dynamic_cast<te::AudioClipBase*> (&clip);
            for (int i = 0; i < 4; ++i)
            {
                fadeIn.addItem (20 + i, shapes[i].second, true, a != nullptr && a->getFadeInType() == shapes[i].first);
                fadeOut.addItem (30 + i, shapes[i].second, true, a != nullptr && a->getFadeOutType() == shapes[i].first);
            }

            PopupMenu m;
            m.addSectionHeader (n > 1 ? String (n) + " clips selected" : clip.getName());
            if (dynamic_cast<te::MidiClip*> (&clip) != nullptr)
                m.addItem (10, "Edit in Piano Roll (double-click)");
            m.addItem (8, "Edit pitch... (double-click)", dynamic_cast<te::WaveAudioClip*> (&clip) != nullptr);
            m.addItem (9, "Psychoacoustic Zoom...  (how it's heard over time)", dynamic_cast<te::WaveAudioClip*> (&clip) != nullptr);

            PopupMenu vocal, alignTo;
            auto isWave = dynamic_cast<te::WaveAudioClip*> (&clip) != nullptr;
            vocal.addItem (60, "Strip silence (only gaps of 1 s+, room left)" + plural);
            vocal.addItem (61, "Even out the level (clip gain per phrase)" + plural);
            vocal.addItem (62, "Adlib assistant: cut at pauses, spread over the Adlib tracks");
            vocal.addSeparator();
            vocal.addItem (63, "Make a double");
            vocal.addItem (64, "Make a harmony: a 3rd up (in key)");
            vocal.addItem (65, "Make a harmony: a 5th up (in key)");
            vocal.addItem (66, "Make a harmony: a 3rd down (in key)");
            Array<te::AudioTrack*> alignTargets;
            {
                auto* own = dynamic_cast<te::AudioTrack*> (clip.getClipTrack());
                auto* lead = ctx.session.findLeadTrack (own);
                if (lead != nullptr) alignTargets.add (lead);
                for (auto* t : ctx.session.getTracks())
                    if (t != own && t != lead && ! ctx.session.isReturn (*t) && ! t->getClips().isEmpty())
                        alignTargets.add (t);
                for (int i = 0; i < alignTargets.size(); ++i)
                    alignTo.addItem (400 + i, alignTargets[i]->getName() + (i == 0 && lead != nullptr ? "  (lead)" : ""));
            }
            vocal.addSeparator();
            vocal.addSubMenu ("Align to (word by word)" + plural, alignTo, ! alignTargets.isEmpty());
            m.addSubMenu ("Vocal tools", vocal, isWave);

            // Tempo & key: stretch to the session tempo, transpose, both keeping the sound natural.
            PopupMenu tempoKey, transpose;
            auto* ac = dynamic_cast<te::AudioClipBase*> (&clip);
            auto follows = ac != nullptr && SessionController::clipFollowsTempo (clip);
            auto origBpm = ac != nullptr ? SessionController::clipOriginalBpm (clip) : 0.0;
            auto pitchNow = ac != nullptr ? ac->getPitchChange() : 0.0f;
            tempoKey.addItem (70, follows ? "Follows the session tempo (from " + String (origBpm, 1) + " BPM): click to stop" + plural
                                          : "Follow the session tempo (stretch)" + plural, ac != nullptr, follows);
            tempoKey.addItem (71, "Set its original tempo...", ac != nullptr);
            for (int st = 12; st >= -12; --st)
                transpose.addItem (500 + st + 12, (st > 0 ? "+" : "") + String (st) + (st == 0 ? "  (original key)" : " semitones"),
                                   true, std::abs (pitchNow - (float) st) < 0.01f);
            tempoKey.addSubMenu ("Transpose" + String (std::abs (pitchNow) > 0.01f ? "  (now " + String (pitchNow > 0 ? "+" : "") + String (roundToInt (pitchNow)) + ")" : ""), transpose, ac != nullptr);
            m.addSubMenu ("Tempo & key", tempoKey, ac != nullptr);
            m.addSeparator();
            m.addItem (1, "Split here");
            m.addItem (2, "Split at playhead (Cmd+E)");
            m.addItem (3, "Duplicate (Cmd+D)" + plural);
            Array<te::AudioTrack*> sendTargets;
            m.addSubMenu ("Send to (keeps timing)" + plural, sendToMenu (200, sendTargets));
            m.addSeparator();
            m.addItem (4, "Reset clip gain" + plural);
            m.addItem (5, "Remove fades" + plural);
            m.addItem (6, "Short fades (10 ms) on both ends" + plural);
            m.addSubMenu ("Fade-in shape", fadeIn);
            m.addSubMenu ("Fade-out shape", fadeOut);
            m.addSeparator();
            m.addItem (7, "Delete (Backspace)" + plural);

            te::Clip::Ptr c (&clip);
            m.showMenuAsync (PopupMenu::Options(), [safe = SafePointer<Rows> (this), c, atSeconds, shapes, sendTargets, alignTargets] (int r)
            {
                if (safe == nullptr || r == 0) return;
                {
                    auto& s = safe->ctx.session;
                    auto sel = safe->selection;
                    if (sel.isEmpty()) sel.add (c);
                    String summary;
                    if (r == 70)
                    {
                        auto on = ! SessionController::clipFollowsTempo (*c);
                        auto orig = SessionController::clipOriginalBpm (*c);
                        s.setClipTempo (sel, on, orig > 20 ? orig : s.getBpm());
                        safe->ctx.showMessage (on ? "Follows the session tempo now: changing the tempo stretches it, the pitch stays."
                                                  : "Plays at its original speed again.");
                        safe->repaint();
                        return;
                    }
                    if (r == 71)
                    {
                        auto* aw = new AlertWindow ("Original tempo", "The tempo this audio was made at (for a beat, its BPM). KORD stretches it from there to the session tempo.", MessageBoxIconType::NoIcon);
                        auto orig = SessionController::clipOriginalBpm (*c);
                        aw->addTextEditor ("bpm", String (orig > 20 ? orig : s.getBpm(), 2));
                        aw->addButton ("Use it", 1, KeyPress (KeyPress::returnKey));
                        aw->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
                        auto& ctx = safe->ctx;
                        aw->enterModalState (true, ModalCallbackFunction::create ([aw, sel, &ctx] (int res)
                        {
                            auto bpm = aw->getTextEditorContents ("bpm").getDoubleValue();
                            if (res == 1 && bpm > 20 && bpm < 400)
                            {
                                ctx.session.setClipTempo (sel, true, bpm);
                                ctx.showMessage ("Stretched from " + String (bpm, 1) + " BPM to the session tempo.");
                            }
                        }), true);
                        return;
                    }
                    if (r >= 500 && r <= 524)
                    {
                        auto st = (float) (r - 512);
                        s.setClipTranspose (sel, st);
                        safe->ctx.showMessage (st == 0 ? String ("Back in its original key.") : "Transposed " + String (st > 0 ? "+" : "") + String ((int) st) + " semitones (same speed).");
                        safe->repaint();
                        return;
                    }
                    if (r == 60) { s.stripSilence (sel, summary); safe->selection.clear(); safe->selectedClip = nullptr; }
                    if (r == 61) { s.rideClipGain (sel, summary); safe->selection.clear(); safe->selectedClip = nullptr; }
                    if (r == 62) { s.spreadAdlibs (*c, summary); safe->selection.clear(); safe->selectedClip = nullptr; }
                    if (r >= 63 && r <= 66)
                    {
                        auto kind = r == 63 ? SessionController::VoiceCopy::doubleTrack : r == 64 ? SessionController::VoiceCopy::thirdUp
                                  : r == 65 ? SessionController::VoiceCopy::fifthUp : SessionController::VoiceCopy::thirdDown;
                        auto& ctx = safe->ctx;
                        s.makeVoiceCopy (*c, kind, [&ctx] (const String& msg) { ctx.showMessage (msg); });
                        return;
                    }
                    if (r >= 400 && r - 400 < alignTargets.size())
                    {
                        int words = 0;
                        StringArray parts;
                        for (auto& x : sel)
                        {
                            String one;
                            words += s.alignToLead (*x, *alignTargets[r - 400], one);
                            parts.add (one);
                        }
                        summary = sel.size() == 1 ? parts[0] : String (words) + " words moved in " + String (sel.size()) + " clips to line up with " + alignTargets[r - 400]->getName() + ".";
                        safe->selection.clear();
                        safe->selectedClip = nullptr;
                    }
                    if (summary.isNotEmpty()) { safe->ctx.showMessage (summary); safe->repaint(); return; }
                }
                if (r >= 200 && r - 200 < sendTargets.size())
                {
                    auto sel = safe->selection;
                    for (auto& x : sel)
                        safe->ctx.session.sendClipTo (*x, *sendTargets[r - 200]);
                    safe->ctx.showMessage ("Sent to " + sendTargets[r - 200]->getName() + ".");
                    safe->repaint();
                    return;
                }
                auto& s = safe->ctx.session;
                auto each = [&] (std::function<void (te::Clip&)> fn) { for (auto& x : safe->selection) fn (*x); };

                if (r == 10) { if (auto* mc = dynamic_cast<te::MidiClip*> (c.get()); mc != nullptr && safe->ctx.openPianoRoll) safe->ctx.openPianoRoll (mc); return; }
                if (r == 8) { openPitchEditor (safe->ctx, *c); return; }
                if (r == 9) { openPsychoacousticZoom (safe->ctx, *c); return; }
                if (r == 1) { if (auto right = s.splitClip (*c, atSeconds)) { safe->selection = { right }; safe->selectedClip = right; } }
                if (r == 2) safe->splitAtPlayhead();
                if (r == 3) safe->duplicateSelection();
                if (r == 4) { s.beginAction ("Reset clip gain"); each ([&] (te::Clip& x) { s.setClipGain (x, 0.0f); }); }
                if (r == 5) { s.beginAction ("Remove fades"); each ([&] (te::Clip& x) { s.setClipFade (x, true, 0.0); s.setClipFade (x, false, 0.0); }); }
                if (r == 6) { s.beginAction ("Short fades"); each ([&] (te::Clip& x) { s.setClipFade (x, true, 0.01); s.setClipFade (x, false, 0.01); }); }
                if (r >= 20 && r < 24)
                {
                    s.beginAction ("Fade-in shape");
                    each ([&] (te::Clip& x) { if (auto* ac = dynamic_cast<te::AudioClipBase*> (&x)) ac->setFadeInType (shapes[r - 20].first); });
                }
                if (r >= 30 && r < 34)
                {
                    s.beginAction ("Fade-out shape");
                    each ([&] (te::Clip& x) { if (auto* ac = dynamic_cast<te::AudioClipBase*> (&x)) ac->setFadeOutType (shapes[r - 30].first); });
                }
                if (r == 7) safe->deleteSelection();
                s.notifyChanged();
                safe->repaint();
            });
        }

        //== Drag & drop audio ==================================================
        static bool isAudio (const String& f) { return File (f).hasFileExtension ("wav;aif;aiff;flac;mp3;ogg"); }

        bool isInterestedInFileDrag (const StringArray& files) override
        {
            for (auto& f : files)
                if (isAudio (f)) return true;
            return false;
        }

        int rowIndexAt (int y) const
        {
            for (size_t i = 0; i < rows.size(); ++i)
                if (y >= rows[i].y && y < rows[i].y + rows[i].h)
                    return (int) i;
            return -1;
        }

        // An effect dragged from Special tools: dropped within a beat of its line, it lands exactly in time.
        double dropTime (const StringArray& files, int x)
        {
            if (x <= Timeline::headerWidth) return 0.0;
            auto t = toTime (x);
            auto& hint = ctx.session.dropHint;
            if (files.size() == 1 && hint.file != File() && File (files[0]) == hint.file
                 && std::abs (t - hint.at) < jmax (0.4, 60.0 / jmax (20.0, ctx.session.getBpm())))
                return hint.at;
            return tl.snapped (t);
        }

        void fileDragMove (const StringArray& files, int x, int y) override
        {
            dropHover = std::make_pair (rowIndexAt (y), dropTime (files, x));
            repaint();
        }

        void fileDragExit (const StringArray&) override { dropHover.reset(); repaint(); }

        void filesDropped (const StringArray& files, int x, int y) override
        {
            dropHover.reset();
            auto* row = rowAt (y);
            te::AudioTrack* target = row != nullptr ? row->audio() : nullptr;
            if (target != nullptr && ctx.session.isReturn (*target)) target = nullptr;
            auto* bus = row != nullptr && row->kind == Timeline::Row::kBus ? dynamic_cast<te::FolderTrack*> (row->track.get()) : nullptr;
            auto time = dropTime (files, x);

            int added = 0;
            for (auto& f : files)
            {
                if (! isAudio (f)) continue;
                String error;
                if (ctx.session.addAudioFile (File (f), added == 0 ? target : nullptr, time, error, bus))
                    ++added;
                else
                    ctx.showMessage (error);
            }

            if (added > 0)
                ctx.showMessage ("Added " + String (added) + " file(s).");
            repaint();
        }

    private:
        AppContext& ctx;
        Timeline& tl;
        std::vector<Timeline::Row> rows;
        OwnedArray<TrackHeader> headers;
        AudioFormatManager formats;
        AudioThumbnailCache thumbnailCache;
        std::map<String, std::unique_ptr<AudioThumbnail>> thumbnails;

        te::Clip::Ptr selectedClip;                 // the clip under the mouse when the gesture started
        Array<te::Clip::Ptr> selection, bandBaseSelection;
        std::vector<Orig> origs;
        te::Clip* pendingDeselect = nullptr;
        std::optional<Rectangle<int>> band;
        Point<int> bandStart;
        std::map<uint64_t, te::RecordingThumbnailManager::Thumbnail::Ptr> recordingThumbs;
        te::Clip* hoverClip = nullptr;
        struct TakeDrag
        {
            te::Clip* clip = nullptr; int index = -1; bool moved = false; int hoverRow = -1;
            bool swiping = false; int laneY = 0, laneH = 0; double swipeFrom = 0, swipeTo = 0;   // swipe comping
            bool selecting = false;   // Shift-drag: select a piece to copy
        } takeDrag;

        // A selected piece of a take, and the copied one (Cmd+C / Cmd+V onto any vocal track)
        struct TakePiece { te::Clip::Ptr clip; int index = -1; double from = 0, to = 0; };
        TakePiece takePiece;
        static TakePiece& takeClipboard() { static TakePiece p; return p; }

        te::AudioTrack* pasteTarget()
        {
            auto* sel = dynamic_cast<te::AudioTrack*> (ctx.session.getSelected());
            if (sel != nullptr && ! ctx.session.isRecTrack (*sel) && ! ctx.session.isReturn (*sel))
                return sel;
            return nullptr;
        }

        bool pastePiece (te::AudioTrack& target, bool atPlayhead)
        {
            auto& cb = takeClipboard();
            if (cb.clip == nullptr || cb.clip->getTrack() == nullptr) return false;
            auto at = atPlayhead ? tl.playheadSeconds() : cb.from;
            if (ctx.session.placeTakePiece (*cb.clip, cb.index, cb.from, cb.to, target, at) == nullptr)
                return false;
            ctx.showMessage ("Take " + String (cb.index + 1) + " piece pasted on " + target.getName()
                             + (atPlayhead ? " at the playhead." : " in time.") + " Cmd+Z undoes it.");
            return true;
        }

        void showPieceMenu()
        {
            Array<te::AudioTrack*> targets;
            PopupMenu m;
            m.addSectionHeader ("Take " + String (takePiece.index + 1) + " piece (" + String (takePiece.to - takePiece.from, 2) + " s)");
            m.addItem (1, "Copy  (Cmd+C)");
            m.addSubMenu ("Put it on (same timing)", sendToMenu (100, targets));
            m.addItem (2, "Use this take here on REC (comp)");
            m.showMenuAsync (PopupMenu::Options(), [this, targets, piece = takePiece] (int r)
            {
                if (piece.clip == nullptr) return;
                if (r == 1) { takeClipboard() = piece; SessionController::forgetCopiedClips(); ctx.showMessage ("Copied. Click a vocal track and press Cmd+V."); }
                if (r == 2) ctx.session.compTakeRange (*piece.clip, piece.index, piece.from, piece.to);
                if (r >= 100 && r - 100 < targets.size())
                {
                    ctx.session.placeTakePiece (*piece.clip, piece.index, piece.from, piece.to, *targets[r - 100], piece.from);
                    ctx.showMessage ("Take " + String (piece.index + 1) + " piece put on " + targets[r - 100]->getName() + " in time.");
                }
            });
        }

        // [ and ]: flip the take that plays at the playhead (works while it loops)
        bool flipTakeAtPlayhead (int direction)
        {
            auto* rec = ctx.session.getRecTrack();
            if (rec == nullptr) return false;
            if (auto lane = ctx.session.flipLaneTakeAt (*rec, tl.playheadSeconds(), direction); lane >= 0)
            {
                ctx.showMessage ("Take " + String (lane + 1) + " plays here ([ and ] to switch).");
                repaint();
                return true;
            }
            auto t = te::TimePosition::fromSeconds (tl.playheadSeconds());
            te::Clip* target = nullptr;
            for (auto* c : rec->getClips())
                if (SessionController::takeFiles (*c).size() > 1 && c->getPosition().time.contains (t)) { target = c; break; }
            if (target == nullptr)
                for (auto* c : rec->getClips())
                    if (SessionController::takeFiles (*c).size() > 1) { target = c; break; }
            if (target == nullptr) { ctx.showMessage ("No takes here yet: loop-record a part to get takes."); return true; }
            auto i = ctx.session.flipTake (*target, direction);
            ctx.showMessage ("Take " + String (i + 1) + " of " + String (SessionController::takeFiles (*target).size()) + " ([ and ] to flip)");
            repaint();
            return true;
        }
        bool recOrigin = false;
        struct LaneSwipe { te::AudioTrack* track = nullptr; int lane = -1; te::Clip::Ptr clip; double from = 0, to = 0; bool active = false; } laneSwipe;
        int cutHoverX = -1;
        Zone hoverZone = Zone::none, dragZone = Zone::none;
        double dragMouseSeconds = 0;
        bool moved = false, duplicatedForDrag = false, sidewaysLocked = false;

        PointRef selectedPoint, hoverPoint;
        Timeline::Row laneRow;
        bool draggingPoint = false;
        float dragValueStart = 0;

        int lastPlayheadX = -100;
        std::optional<std::pair<int, double>> dropHover;
    };

    //==========================================================================
    bool EditView::playlistKey (const KeyPress& k)   { return rows->keyPressed (k); }

    EditView::EditView (AppContext& c) : ctx (c)
    {
        timeline = std::make_unique<Timeline> (ctx);
        ruler = std::make_unique<Ruler> (*timeline);
        sections = std::make_unique<SectionStrip> (*timeline);
        rows = std::make_unique<Rows> (ctx, *timeline);

        timeline->onViewChanged = [this]
        {
            ruler->repaint();
            sections->repaint();
            rows->repaint();
            updateScrollBar();
        };

        viewport.setViewedComponent (rows.get(), false);
        viewport.setScrollBarsShown (true, false);
        viewport.setScrollBarThickness (10);

        hScroll.setAutoHide (false);
        hScroll.addListener (this);

        addButton.setTooltip ("Add a track to a bus, a new bus, or a new effect return");
        addButton.onClick = [this] { showAddMenu(); };
        zoomIn.onClick  = [this] { timeline->zoomAroundSmooth (1.4, (float) rows->laneWidth() * 0.5f); };
        zoomOut.onClick = [this] { timeline->zoomAroundSmooth (1.0 / 1.4, (float) rows->laneWidth() * 0.5f); };
        timeline->getViewY = [this] { return viewport.getViewPositionY(); };
        timeline->setViewY = [this] (int y) { viewport.setViewPosition (viewport.getViewPositionX(), y); };
        zoomIn.setTooltip ("Zoom in (Cmd + scroll)");
        zoomOut.setTooltip ("Zoom out (Cmd + scroll)");
        snapButton.setToggleState (true, dontSendNotification);
        snapButton.setTooltip ("Snap clips, edits and automation to the grid (hold Cmd to bypass)");
        snapButton.onClick = [this] { timeline->snap = snapButton.getToggleState(); };
        mixerButton.setClickingTogglesState (false);
        mixerButton.setTooltip ("Show the mixer under the playlist (X)");
        mixerButton.onClick = [this] { toggleMixerDock(); };
        lyricsButton.setClickingTogglesState (false);
        lyricsButton.setTooltip ("Lyrics next to the playlist; pin lines to the song so you see what comes next (Cmd+L)");
        lyricsButton.onClick = [this] { toggleLyrics(); };
        snapButton.setTooltip ("Snap clips, edits and automation to the grid (hold Option to move freely)");

        pointerButton.setTooltip ("Pointer: select, move, trim, fade (V)");
        cutButton.setTooltip ("Cut: click a clip to cut it there; Option cuts off the grid (C)");
        pointerButton.onClick = [this] { setTool (false); };
        cutButton.onClick = [this] { setTool (true); };
        pointerButton.setToggleState (true, dontSendNotification);
        fitButton.setTooltip ("Zoom to fit the whole song");
        fitButton.onClick = [this] { zoomToFit(); };
        automateButton.setTooltip ("Automate the last knob you moved in a plugin or the mixer (Cmd+Shift+A), or draw a preset move on it");
        automateButton.onClick = [this] { showAutomateMenu(); };
        perceptionButton.setTooltip ("Psychoacoustic Zoom on the master: how the whole song is heard (loudness, harshness, width...)");
        perceptionButton.onClick = [this] { openPsychoacousticZoomForMaster (ctx); };
        addAndMakeVisible (perceptionButton);
        specialButton.setTooltip ("Special tools: reverse reverb and stutter, made from a vocal clip");
        specialButton.onClick = [this] { if (ctx.openSpecialTools) ctx.openSpecialTools(); };
        addAndMakeVisible (specialButton);
        reelButton.setTooltip ("Make a vertical video of KORD playing your song, for Instagram, TikTok or Shorts (Cmd+Shift+B)");
        reelButton.onClick = [this] { showReel (ctx); };
        addAndMakeVisible (reelButton);
        addAndMakeVisible (automateButton);
        historyButton.setTooltip ("Undo history: jump back several steps at once");
        historyButton.onClick = [this] { showHistory(); };
        heightS.setTooltip ("Small tracks");
        heightM.setTooltip ("Medium tracks");
        heightL.setTooltip ("Large tracks");
        heightS.onClick = [this] { setTrackHeight (60); };
        heightM.onClick = [this] { setTrackHeight (96); };
        heightL.onClick = [this] { setTrackHeight (144); };
        heightM.setToggleState (true, dontSendNotification);

        for (auto* comp : std::initializer_list<Component*> { ruler.get(), sections.get(), &viewport, &hScroll, &addButton, &zoomIn, &zoomOut,
                                                             &snapButton, &mixerButton, &fitButton, &historyButton, &pointerButton, &cutButton,
                                                             &heightS, &heightM, &heightL, &lyricsButton })
            addAndMakeVisible (comp);

        ctx.session.addChangeListener (this);
        if (lyricsOpen) { lyricsOpen = false; toggleLyrics(); }
        rebuild();
        startTimerHz (30);
    }

    EditView::~EditView()
    {
        ctx.session.removeChangeListener (this);
        hScroll.removeListener (this);
        viewport.setViewedComponent (nullptr, false);
    }

    void EditView::toggleMixerDock()
    {
        if (mixDock != nullptr)
            mixDock.reset();
        else
            addAndMakeVisible ((mixDock = std::make_unique<MixPanel> (ctx, 5)).get());

        mixerButton.setToggleState (mixDock != nullptr, dontSendNotification);
        resized();
    }

    bool EditView::lyricsOpen = false;

    void EditView::toggleLyrics()
    {
        if (lyrics != nullptr)
            lyrics.reset();
        else
        {
            lyrics = std::make_unique<LyricsPanel> (ctx);
            lyrics->onClose = [this] { MessageManager::callAsync ([safe = SafePointer<EditView> (this)] { if (safe) safe->toggleLyrics(); }); };
            addAndMakeVisible (*lyrics);
        }
        lyricsOpen = lyrics != nullptr;
        lyricsButton.setToggleState (lyricsOpen, dontSendNotification);
        resized();
    }

    bool EditView::tapLyrics()
    {
        if (lyrics == nullptr) return false;
        lyrics->tap();
        return true;
    }

    void EditView::setTool (bool cut)
    {
        timeline->cutTool = cut;
        pointerButton.setToggleState (! cut, dontSendNotification);
        cutButton.setToggleState (cut, dontSendNotification);
        rows->repaint();
        ctx.showMessage (cut ? "Cut tool: click a clip to cut it (V for the pointer)." : "Pointer tool.");
    }

    void EditView::setTrackHeight (int h)
    {
        timeline->trackHeight = h;
        heightS.setToggleState (h == 60, dontSendNotification);
        heightM.setToggleState (h == 96, dontSendNotification);
        heightL.setToggleState (h == 144, dontSendNotification);
        rebuild();
    }

    void EditView::zoomToFit()
    {
        auto length = ctx.session.getEdit().getLength().inSeconds();
        if (length <= 0.0)
            length = timeline->barSeconds() * 16.0;
        timeline->pixelsPerSecond = jlimit (2.0, 1200.0, (double) jmax (100, rows->laneWidth() - 40) / (length * 1.03));
        timeline->scrollTo (0.0);
    }

    void EditView::showHistory()
    {
        auto undos = ctx.session.getUndoHistory();
        auto redos = ctx.session.getRedoHistory();

        PopupMenu m;
        m.addSectionHeader ("Undo back to before...");
        for (int i = 0; i < jmin (25, undos.size()); ++i)
            m.addItem (1 + i, String (i + 1) + ".  " + (undos[i].isNotEmpty() ? undos[i] : String ("Edit")));
        if (undos.isEmpty())
            m.addItem (999, "Nothing to undo", false);

        if (! redos.isEmpty())
        {
            m.addSectionHeader ("Redo up to...");
            for (int i = 0; i < jmin (25, redos.size()); ++i)
                m.addItem (100 + i, String (i + 1) + ".  " + (redos[i].isNotEmpty() ? redos[i] : String ("Edit")));
        }

        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&historyButton), [this] (int r)
        {
            if (r >= 1 && r < 100)    { ctx.session.undoSteps (r);       ctx.showMessage ("Undid " + String (r) + " step(s)."); }
            if (r >= 100 && r < 999)  { ctx.session.redoSteps (r - 99);  ctx.showMessage ("Redid " + String (r - 99) + " step(s)."); }
        });
    }

    void EditView::showAddMenu()
    {
        PopupMenu m;
        m.addSectionHeader ("Add a track to");
        auto buses = ctx.session.getBuses();
        for (int i = 0; i < buses.size(); ++i)
            m.addItem (10 + i, buses[i]->getName() + " bus");
        m.addItem (1, "No bus (straight to master)");
        m.addSeparator();
        m.addItem (2, "New FX bus with a track");
        m.addItem (3, "New empty bus");
        m.addItem (4, "New effect return...");
        auto hasRec = ctx.session.getRecTrack() != nullptr;
        m.addItem (5, hasRec ? "REC track (it's there already)" : "REC track", ! hasRec);
        m.addSeparator();
        {
            PopupMenu vocal;
            auto& chains = kord::presets::vocalChains();
            for (size_t i = 0; i < chains.size(); ++i)
                vocal.addItem (200 + (int) i, chains[i].name + "   (" + chains[i].description + ")");
            m.addSubMenu ("New vocal track with a KRD chain", vocal);
        }

        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&addButton),
                         [this, buses] (int r)
        {
            auto& session = ctx.session;
            if (r >= 200 && r < 200 + (int) kord::presets::vocalChains().size())
            {
                auto& chain = kord::presets::vocalChains()[(size_t) (r - 200)];
                // Into a matching bus when there is one (LEAD VOCALS, DOUBLES, ADLIBS ...).
                auto role = chain.name.upToFirstOccurrenceOf (":", false, false).trim();
                te::FolderTrack* bus = nullptr;
                for (auto* b : buses)
                {
                    auto n = b->getName().toUpperCase();
                    if ((role.startsWithIgnoreCase ("Lead") && n.contains ("LEAD"))
                        || (role.startsWithIgnoreCase ("Doubles") && n.contains ("DOUBLE"))
                        || (role.startsWithIgnoreCase ("Adlib") && n.contains ("ADLIB"))
                        || (role.startsWithIgnoreCase ("Harmon") && (n.contains ("HARMON") || n.contains ("BACKING")))
                        || (role.startsWithIgnoreCase ("Telephone") && n.contains ("FX")))
                        { bus = b; break; }
                }
                if (role.startsWithIgnoreCase ("Vocal bus"))
                {
                    auto* vb = session.addBus ("VOCALS", theme::trackPalette()[theme::colours::orange]);
                    String message;
                    session.applyVocalChain (vb, r - 200, message);
                    ctx.showMessage (message);
                    return;
                }
                if (auto* t = session.addTrack (role, bus))
                {
                    String message;
                    session.applyVocalChain (t, r - 200, message);
                    ctx.showMessage (message);
                }
                return;
            }
            if (r == 1) session.addTrack();
            if (r == 5) { session.addRecTrack(); ctx.showMessage ("REC track added."); }
            if (r == 2)
            {
                auto* bus = session.addBus ("FX", theme::trackPalette()[theme::colours::blue]);
                session.addTrack ("FX 1", bus);
            }
            if (r == 3) session.addBus ("BUS " + String (session.getBuses().size() + 1), theme::trackPalette()[theme::colours::indigo]);
            if (r == 4)
                showPluginPicker (ctx, addButton, [&session] (const PluginDescription& d) { session.addReturn (d.name.toUpperCase(), &d); });
            if (r >= 10 && r - 10 < buses.size())
            {
                auto* bus = buses[r - 10];
                int count = 0;
                String base;
                for (auto* t : session.getTracks())
                    if (t->getParentFolderTrack() == bus)
                    {
                        ++count;
                        base = t->getName().trimCharactersAtEnd ("0123456789 ");
                    }
                if (base.isEmpty())
                {
                    base = bus->getName().toLowerCase();
                    base = base.substring (0, 1).toUpperCase() + base.substring (1);
                }
                session.addTrack (base + " " + String (count + 1), bus);
            }
        });
    }

    void EditView::showAutomateMenu()
    {
        auto p = ctx.session.getLastTweaked();
        PopupMenu m;
        if (p == nullptr)
        {
            m.addSectionHeader ("Nothing tweaked yet");
            m.addItem (-1, "Move a knob in a plugin or on the mixer, then come back here", false, false);
        }
        else
        {
            m.addSectionHeader ("Last tweaked: " + ctx.session.describeParameter (*p));
            m.addItem (1, "Make an automation lane for it");
            m.addItem (2, "Draw a preset on it (wobble, ramps, gate...)");
        }
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&automateButton), [safe = SafePointer<EditView> (this)] (int r)
        {
            if (safe != nullptr && r > 0)
                safe->automateLastTweaked (r == 2);
        });
    }

    void EditView::automateLastTweaked (bool withPreset)
    {
        auto p = ctx.session.getLastTweaked();
        if (p == nullptr)
        {
            ctx.showMessage ("Move a knob in a plugin (or a fader/pan) first; then Cmd+Shift+A makes automation for it.");
            return;
        }

        auto label = ctx.session.describeParameter (*p);
        auto hasLane = lanes::ensureLane (*p);
        if (hasLane)
        {
            auto& curve = p->getCurve();
            if (curve.getNumPoints() == 0)
            {
                // Start from where the knob is now, so nothing jumps.
                ctx.session.beginAction ("Automate " + p->getParameterName());
                curve.addPoint (te::TimePosition::fromSeconds (timeline->playheadSeconds()), p->getCurrentValue(), 0.0f);
            }
            ctx.session.notifyChanged();
        }

        if (withPreset)
            showAutomationPresets (ctx, p, automateButton);
        else
            ctx.showMessage (hasLane ? "Automation lane for " + label + ". Click in the lane to add points, or use Presets... on it."
                                     : label + ": master automation has no playlist lane; use Draw a preset to automate it.");
    }

    void EditView::changeListenerCallback (ChangeBroadcaster*) { rebuild(); }

    void EditView::rebuild()
    {
        rows->rebuild();
        ruler->repaint();
        sections->repaint();
        updateScrollBar();
        repaint (0, barH, Timeline::headerWidth, 50);
    }

    void EditView::updateScrollBar()
    {
        auto visible = (double) jmax (1, rows->laneWidth()) / timeline->pixelsPerSecond;
        hScroll.setRangeLimits (0.0, jmax (timeline->contentSeconds(), timeline->scrollSeconds + visible));
        hScroll.setCurrentRange (timeline->scrollSeconds, visible, dontSendNotification);
    }

    void EditView::scrollBarMoved (ScrollBar*, double start)
    {
        timeline->scrollSeconds = start;
        ruler->repaint();
        sections->repaint();
        rows->repaint();
    }

    void EditView::timerCallback()
    {
        if (ctx.session.isPlaying())
        {
            auto visible = (double) rows->laneWidth() / timeline->pixelsPerSecond;
            auto t = timeline->playheadSeconds();
            if (t > timeline->scrollSeconds + visible * 0.92 || t < timeline->scrollSeconds)
                timeline->scrollTo (jmax (0.0, t - visible * 0.08));
        }

        ruler->updatePlayhead();
        rows->updatePlayhead();

        // Live recording clips grow while recording (15 fps is plenty)
        if (ctx.session.isRecording())
        {
            // A new pass of the loop: its lane appears under the previous one
            auto passes = 0;
            if (auto* rec = ctx.session.getRecTrack())
                if (auto live = ctx.session.liveLoop (*rec); live.active)
                    passes = live.base + live.passes;
            if (passes != liveLanes)
            {
                liveLanes = passes;
                rebuild();
            }
            if (++recordingRepaintCounter % 2 == 0)
                rows->repaint();
            wasRecording = true;
        }
        else if (wasRecording)
        {
            wasRecording = false;
            liveLanes = 0;
            rebuild();
            rows->clearRecordingThumbs();
            rows->repaint();
        }
    }

    void EditView::setDockLayout (int height, const Array<Rectangle<int>>& frames, const StringArray& ids, bool highlight)
    {
        auto changed = height != barH;
        barH = height;
        dockFrames = frames;
        dockIds = ids;
        dockHighlight = highlight;
        if (changed) resized();
        repaint (0, 0, getWidth(), barH + 2);
    }

    void EditView::mouseDown (const MouseEvent& e)
    {
        for (int i = 0; i < dockFrames.size(); ++i)
            if (dockFrames[i].contains (e.getPosition()))
            {
                if (onDockMenu) onDockMenu (dockIds[i]);
                return;
            }

        // Column heading: switch the header column between Inserts and Sends (Pro Tools style)
        if (e.y >= barH && e.y < barH + 30 && e.x >= Timeline::insertsX && e.x < Timeline::insertsX + Timeline::insertsW)
        {
            timeline->showSends = e.x >= Timeline::insertsX + Timeline::insertsW / 2;
            rebuild();
        }
    }

    void EditView::paint (Graphics& g)
    {
        g.fillAll (theme::bg);

        g.setColour (theme::panel);
        g.fillRect (0, 0, getWidth(), barH - 1);
        g.setColour (theme::line);
        g.drawHorizontalLine (barH - 1, 0.0f, (float) getWidth());

        // Toolbar sections placed in this bar: a soft well behind each
        for (auto& f : dockFrames)
        {
            g.setColour (theme::bg.withAlpha (0.55f));
            g.fillRoundedRectangle (f.toFloat(), 6.0f);
            g.setColour (theme::line.withAlpha (0.8f));
            g.drawRoundedRectangle (f.toFloat().reduced (0.5f), 6.0f, 1.0f);
        }
        if (dockHighlight && ! spareBar.isEmpty())
        {
            Path outline, dashed;
            outline.addRoundedRectangle (spareBar.toFloat().reduced (1.0f), 6.0f);
            const float dashes[] { 5.0f, 4.0f };
            PathStrokeType (1.5f).createDashedStroke (dashed, outline, dashes, 2);
            g.setColour (theme::accent.withAlpha (0.12f));
            g.fillRoundedRectangle (spareBar.toFloat(), 6.0f);
            g.setColour (theme::accent);
            g.fillPath (dashed);
        }

        auto heading = Rectangle<int> (0, barH, Timeline::headerWidth, 30);
        g.setColour (theme::raised);
        g.fillRect (heading);
        g.setColour (theme::line);
        g.drawHorizontalLine (heading.getBottom() - 1, 0.0f, (float) heading.getRight());
        g.drawVerticalLine (Timeline::insertsX, (float) heading.getY(), (float) heading.getBottom());
        g.drawVerticalLine (Timeline::headerWidth - 1, (float) heading.getY(), (float) heading.getBottom());
        g.setColour (theme::dim);
        g.setFont (theme::ui (10.0f, true));
        g.drawText ("TRACKS", 14, heading.getY(), 120, heading.getHeight(), Justification::centredLeft);

        auto sectionsLabel = Rectangle<int> (0, heading.getBottom(), Timeline::headerWidth, SectionStrip::height);
        g.setColour (theme::panel);
        g.fillRect (sectionsLabel);
        g.setColour (theme::line);
        g.drawHorizontalLine (sectionsLabel.getBottom() - 1, 0.0f, (float) sectionsLabel.getRight());
        g.drawVerticalLine (Timeline::headerWidth - 1, (float) sectionsLabel.getY(), (float) sectionsLabel.getBottom());
        g.setColour (theme::dim);
        g.drawText ("SECTIONS", 14, sectionsLabel.getY(), 120, sectionsLabel.getHeight(), Justification::centredLeft);

        // Inserts | Sends switch
        auto sw = Rectangle<int> (Timeline::insertsX + 4, heading.getY() + 5, Timeline::insertsW - 8, 20);
        auto half = sw.getWidth() / 2;
        for (int i = 0; i < 2; ++i)
        {
            auto r = Rectangle<int> (sw.getX() + i * half, sw.getY(), half, sw.getHeight());
            auto active = (i == 1) == timeline->showSends;
            g.setColour (active ? theme::accent.withAlpha (0.25f) : theme::panel);
            g.fillRoundedRectangle (r.toFloat().reduced (1.0f), 3.0f);
            g.setColour (active ? theme::accent : theme::dim);
            g.drawText (i == 0 ? "INSERTS A-E" : "SENDS A-E", r, Justification::centred);
        }

        if (mixDock != nullptr)
        {
            g.setColour (theme::line);
            g.fillRect (0, mixDock->getY() - 3, getWidth(), 3);
        }
    }

    void EditView::resized()
    {
        auto r = getLocalBounds();

        auto toolbar = r.removeFromTop (barH).reduced (10, 5).withTrimmedBottom (1);
        addButton.setBounds (toolbar.removeFromLeft (84));
        toolbar.removeFromLeft (14);
        pointerButton.setBounds (toolbar.removeFromLeft (64));
        toolbar.removeFromLeft (2);
        cutButton.setBounds (toolbar.removeFromLeft (52));
        toolbar.removeFromLeft (12);
        snapButton.setBounds (toolbar.removeFromLeft (120));
        toolbar.removeFromLeft (6);
        zoomOut.setBounds (toolbar.removeFromLeft (26));
        toolbar.removeFromLeft (4);
        zoomIn.setBounds (toolbar.removeFromLeft (26));
        toolbar.removeFromLeft (10);
        fitButton.setBounds (toolbar.removeFromLeft (40));
        toolbar.removeFromLeft (14);
        for (auto* b : { &heightS, &heightM, &heightL })
            b->setBounds (toolbar.removeFromLeft (26)), toolbar.removeFromLeft (2);
        mixerButton.setBounds (toolbar.removeFromRight (80));
        toolbar.removeFromRight (8);
        lyricsButton.setBounds (toolbar.removeFromRight (70));
        toolbar.removeFromRight (8);
        historyButton.setBounds (toolbar.removeFromRight (74));
        toolbar.removeFromRight (8);
        automateButton.setBounds (toolbar.removeFromRight (86));
        toolbar.removeFromRight (8);
        perceptionButton.setBounds (toolbar.removeFromRight (90));
        toolbar.removeFromRight (6);
        specialButton.setBounds (toolbar.removeFromRight (76));
        toolbar.removeFromRight (6);
        reelButton.setBounds (toolbar.removeFromRight (74));
        spareBar = toolbar.withLeft (heightL.getRight() + 12).withRight (reelButton.getX() - 12);

        // In a taller bar (sections placed in it) the bar's own buttons keep their usual height.
        for (auto* b : std::initializer_list<Component*> { &addButton, &pointerButton, &cutButton, &snapButton, &zoomOut, &zoomIn, &fitButton,
                                                          &heightS, &heightM, &heightL, &mixerButton, &lyricsButton, &historyButton,
                                                          &automateButton, &perceptionButton, &specialButton, &reelButton })
            b->setBounds (b->getBounds().withSizeKeepingCentre (b->getWidth(), jmin (b->getHeight(), 24)));

        if (mixDock != nullptr)
        {
            mixDock->setBounds (r.removeFromBottom (jmin (440, r.getHeight() / 2)));
            r.removeFromBottom (3);
        }

        if (lyrics != nullptr)
            lyrics->setBounds (r.removeFromRight (LyricsPanel::width));

        auto top = r.removeFromTop (30);
        ruler->setBounds (top.withTrimmedLeft (Timeline::headerWidth));
        sections->setBounds (r.removeFromTop (SectionStrip::height).withTrimmedLeft (Timeline::headerWidth));

        hScroll.setBounds (r.removeFromBottom (12).withTrimmedLeft (Timeline::headerWidth));
        viewport.setBounds (r);
        rows->updateSize();
        updateScrollBar();
    }
}
