#include "PianoRollView.h"
#include "PianoSynth.h"
#include "ChannelStrip.h"
#include "../Kord/KordPlugin.h"
#include "../Kord/PresetLibrary.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace mixchive
{
    using namespace juce;

    namespace
    {
        bool isBlackKey (int midiNote)
        {
            switch (midiNote % 12)
            {
                case 1: case 3: case 6: case 8: case 10: return true;
                default: return false;
            }
        }

        String noteName (int midiNote)
        {
            static const char* names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            auto pc = ((midiNote % 12) + 12) % 12;
            auto oct = midiNote / 12 - 1;
            return String (names[pc]) + String (oct);
        }

        Colour clipColour (te::MidiClip* clip)
        {
            if (clip != nullptr)
                if (auto* t = clip->getAudioTrack())
                    return t->getColour();
            return theme::accent;
        }
    }

    //==========================================================================
    // Icon-only button styled like KORD's VIEWS toolbar tabs (soft highlight + bottom
    // accent bar when active, transparent when idle inside a rounded well, no text).
    class PianoRollView::ToolIconButton final : public Button
    {
    public:
        enum class Icon
        {
            draw, paint, erase, mute, slice, select, zoom, scrub,
            wrench, quantize, legato, chop, strum, arp
        };

        ToolIconButton (Icon i, const String& tip) : Button ({}), icon (i)
        {
            setTooltip (tip);
            setMouseCursor (MouseCursor::PointingHandCursor);
        }

        void paintButton (Graphics& g, bool over, bool down) override
        {
            auto r = getLocalBounds().toFloat().reduced (1.0f);
            const bool on = getToggleState();

            if (on)
            {
                g.setColour (theme::accent.withAlpha (0.20f));
                g.fillRoundedRectangle (r, 6.0f);
                g.setColour (theme::accent);
                g.fillRoundedRectangle (r.getCentreX() - 7.0f, r.getBottom() - 2.5f, 14.0f, 2.0f, 1.0f);
            }
            else if (over || down)
            {
                g.setColour (theme::text.withAlpha (down ? 0.14f : 0.08f));
                g.fillRoundedRectangle (r, 6.0f);
            }

            auto c = on ? theme::accent : (over ? theme::text : theme::text.withAlpha (0.82f));
            if (down) c = c.brighter (0.18f);
            g.setColour (c);

            auto box = r.withSizeKeepingCentre (15.0f, 15.0f);
            const float x = box.getX(), y = box.getY(), w = box.getWidth(), h = box.getHeight();
            const PathStrokeType stroke (1.55f, PathStrokeType::curved, PathStrokeType::rounded);

            switch (icon)
            {
                case Icon::draw:   // diagonal pencil
                {
                    Path p;
                    p.startNewSubPath (x + 2.0f, y + h - 2.0f);
                    p.lineTo (x + 3.0f, y + h - 5.5f);
                    p.lineTo (x + w - 4.5f, y + 2.0f);
                    p.lineTo (x + w - 1.5f, y + 5.0f);
                    p.lineTo (x + 6.0f, y + h - 2.5f);
                    p.closeSubPath();
                    g.strokePath (p, stroke);
                    g.drawLine (x + w - 6.0f, y + 3.5f, x + w - 3.0f, y + 6.5f, 1.4f);
                    break;
                }
                case Icon::paint:  // paintbrush
                {
                    g.drawLine (x + w - 2.0f, y + 2.0f, x + 6.5f, y + h - 6.5f, 2.2f);
                    Path tip;
                    tip.startNewSubPath (x + 6.5f, y + h - 6.5f);
                    tip.quadraticTo (x + 2.0f, y + h - 6.0f, x + 1.5f, y + h - 1.5f);
                    tip.quadraticTo (x + 6.5f, y + h - 1.5f, x + 7.5f, y + h - 5.5f);
                    tip.closeSubPath();
                    g.fillPath (tip);
                    break;
                }
                case Icon::erase:  // eraser / delete X
                {
                    Path boxP;
                    boxP.addRoundedRectangle (x + 2.0f, y + 2.0f, w - 4.0f, h - 4.0f, 2.5f);
                    g.strokePath (boxP, PathStrokeType (1.35f));
                    g.drawLine (x + 5.0f, y + 5.0f, x + w - 5.0f, y + h - 5.0f, 1.7f);
                    g.drawLine (x + w - 5.0f, y + 5.0f, x + 5.0f, y + h - 5.0f, 1.7f);
                    break;
                }
                case Icon::mute:   // muted speaker / slash
                {
                    Path spk;
                    spk.addRectangle (x + 1.5f, y + 5.0f, 3.0f, 5.0f);
                    spk.addTriangle (x + 4.5f, y + 5.0f, x + 9.0f, y + 1.5f, x + 9.0f, y + h - 1.5f);
                    spk.addTriangle (x + 4.5f, y + 10.0f, x + 9.0f, y + h - 1.5f, x + 4.5f, y + 5.0f);
                    g.fillPath (spk);
                    g.drawLine (x + 10.5f, y + 5.0f, x + w - 1.0f, y + 10.0f, 1.7f);
                    g.drawLine (x + w - 1.0f, y + 5.0f, x + 10.5f, y + 10.0f, 1.7f);
                    break;
                }
                case Icon::slice:  // FL knife / vertical cut
                {
                    Path blade;
                    blade.startNewSubPath (x + 2.0f, y + h - 2.0f);
                    blade.lineTo (x + w - 2.0f, y + 2.0f);
                    blade.lineTo (x + w - 2.0f, y + 6.5f);
                    blade.lineTo (x + 6.5f, y + h - 2.0f);
                    blade.closeSubPath();
                    g.fillPath (blade);
                    float dashes[] = { 2.0f, 2.0f };
                    g.drawDashedLine (Line<float> (x + 2.5f, y + 2.0f, x + 2.5f, y + h - 5.0f), dashes, 2, 1.3f);
                    break;
                }
                case Icon::select: // dashed marquee box
                {
                    float dashes[] = { 2.8f, 2.2f };
                    const float x1 = x + 1.5f, y1 = y + 1.5f, x2 = x + w - 1.5f, y2 = y + h - 1.5f;
                    g.drawDashedLine (Line<float> (x1, y1, x2, y1), dashes, 2, 1.4f);
                    g.drawDashedLine (Line<float> (x2, y1, x2, y2), dashes, 2, 1.4f);
                    g.drawDashedLine (Line<float> (x2, y2, x1, y2), dashes, 2, 1.4f);
                    g.drawDashedLine (Line<float> (x1, y2, x1, y1), dashes, 2, 1.4f);
                    break;
                }
                case Icon::zoom:   // magnifying glass
                {
                    g.drawEllipse (x + 1.5f, y + 1.5f, 9.5f, 9.5f, 1.6f);
                    g.drawLine (x + 9.8f, y + 9.8f, x + w - 1.0f, y + h - 1.0f, 2.0f);
                    break;
                }
                case Icon::scrub:  // speaker with sound waves
                {
                    Path spk;
                    spk.addRectangle (x + 1.0f, y + 5.0f, 3.0f, 5.0f);
                    spk.addTriangle (x + 4.0f, y + 5.0f, x + 8.5f, y + 1.5f, x + 8.5f, y + h - 1.5f);
                    spk.addTriangle (x + 4.0f, y + 10.0f, x + 8.5f, y + h - 1.5f, x + 4.0f, y + 5.0f);
                    g.fillPath (spk);
                    Path arc1, arc2;
                    arc1.addCentredArc (x + 9.0f, y + h * 0.5f, 3.0f, 3.5f, 0.0f, -0.9f, 0.9f, true);
                    arc2.addCentredArc (x + 9.0f, y + h * 0.5f, 5.4f, 6.0f, 0.0f, -0.9f, 0.9f, true);
                    g.strokePath (arc1, PathStrokeType (1.4f));
                    g.strokePath (arc2, PathStrokeType (1.4f));
                    break;
                }
                case Icon::wrench: // FL Tools wrench
                {
                    g.drawLine (x + 2.5f, y + h - 2.5f, x + 9.5f, y + 5.5f, 2.3f);
                    Path head;
                    head.addCentredArc (x + 10.8f, y + 4.2f, 3.4f, 3.4f, 0.0f, 0.55f, MathConstants<float>::twoPi - 0.55f, true);
                    g.strokePath (head, PathStrokeType (1.8f, PathStrokeType::curved, PathStrokeType::rounded));
                    break;
                }
                case Icon::quantize: // notes snapped to vertical grid line
                {
                    g.drawVerticalLine (roundToInt (x + 4.0f), y + 1.0f, y + h - 1.0f);
                    g.fillRoundedRectangle (x + 4.0f, y + 2.0f, 9.0f, 3.0f, 1.0f);
                    g.fillRoundedRectangle (x + 4.0f, y + 6.5f, 6.5f, 3.0f, 1.0f);
                    g.fillRoundedRectangle (x + 4.0f, y + 11.0f, 10.0f, 3.0f, 1.0f);
                    break;
                }
                case Icon::legato:   // connected notes with horizontal bridge
                {
                    g.fillRoundedRectangle (x + 1.0f, y + 2.5f, 6.5f, 3.5f, 1.0f);
                    g.fillRoundedRectangle (x + 7.5f, y + 9.0f, 6.5f, 3.5f, 1.0f);
                    g.drawVerticalLine (roundToInt (x + 7.5f), y + 4.0f, y + 11.0f);
                    break;
                }
                case Icon::chop:     // one bar sliced into 4 short rolls
                {
                    for (int i = 0; i < 4; ++i)
                        g.fillRoundedRectangle (x + 1.0f + i * 3.5f, y + 5.0f, 2.5f, 5.0f, 0.8f);
                    break;
                }
                case Icon::strum:    // staggered chord bars
                {
                    g.fillRoundedRectangle (x + 1.0f, y + 10.5f, 11.0f, 2.6f, 1.0f);
                    g.fillRoundedRectangle (x + 3.0f, y + 6.2f,  10.0f, 2.6f, 1.0f);
                    g.fillRoundedRectangle (x + 5.0f, y + 1.9f,  9.0f,  2.6f, 1.0f);
                    break;
                }
                case Icon::arp:      // ascending stepped arpeggio bars
                {
                    g.fillRoundedRectangle (x + 1.0f, y + 10.5f, 4.0f, 3.0f, 1.0f);
                    g.fillRoundedRectangle (x + 5.5f, y + 6.0f,  4.0f, 3.0f, 1.0f);
                    g.fillRoundedRectangle (x + 10.0f, y + 1.5f, 4.0f, 3.0f, 1.0f);
                    break;
                }
            }
        }

    private:
        Icon icon;
    };

    //==========================================================================
    // Top beat/bar ruler for the Piano Roll. Click/drag to scrub the playhead.
    class PianoRollView::Ruler final : public Component
    {
    public:
        explicit Ruler (PianoRollView& o) : owner (o) {}

        void paint (Graphics& g) override
        {
            g.fillAll (theme::panel);
            g.setColour (theme::line);
            g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());

            auto* clip = owner.getClip();
            const double startBeatInEdit = owner.clipStartBeatInEdit();
            const double clipLen = owner.clipLengthBeats();

            // Loop range highlight
            auto& transport = owner.ctx.session.getEdit().getTransport();
            if (transport.looping)
            {
                auto& ts = owner.ctx.session.getEdit().tempoSequence;
                auto lr = transport.getLoopRange();
                auto lb1 = ts.toBeats (lr.getStart()).inBeats() - startBeatInEdit;
                auto lb2 = ts.toBeats (lr.getEnd()).inBeats() - startBeatInEdit;
                auto x1 = owner.beatToX (lb1), x2 = owner.beatToX (lb2);
                if (x2 > 0.0f && x1 < (float) getWidth())
                {
                    g.setColour (theme::accent.withAlpha (0.22f));
                    g.fillRect (Rectangle<float> (x1, 0.0f, x2 - x1, (float) getHeight()));
                    g.setColour (theme::accent);
                    g.fillRect (Rectangle<float> (x1, 0.0f, x2 - x1, 2.5f));
                }
            }

            // Shade beyond clip end
            auto clipEndX = owner.beatToX (clipLen);
            if (clipEndX < (float) getWidth())
            {
                g.setColour (theme::bg.withAlpha (0.35f));
                g.fillRect (Rectangle<float> (jmax (0.0f, clipEndX), 0.0f, (float) getWidth() - jmax (0.0f, clipEndX), (float) getHeight()));
            }

            const double firstBeat = std::floor (owner.scrollBeat);
            const double lastBeat = owner.xToBeat ((float) getWidth()) + 1.0;

            g.setFont (theme::mono (10.5f));
            for (double b = jmax (0.0, firstBeat); b <= lastBeat; b += 1.0)
            {
                const float x = owner.beatToX (b);
                const int editBeat = roundToInt (startBeatInEdit + b);
                const bool isBar = (editBeat % 4 == 0);
                g.setColour (isBar ? theme::line.brighter (0.4f) : theme::line);
                g.drawVerticalLine (roundToInt (x), isBar ? 2.0f : (float) getHeight() * 0.55f, (float) getHeight());

                if (isBar || owner.pixelsPerBeat >= 72.0)
                {
                    int barNum = editBeat / 4 + 1;
                    int beatInBar = ((editBeat % 4) + 4) % 4 + 1;
                    g.setColour (isBar ? theme::text : theme::dim);
                    auto txt = isBar ? String (barNum) : String (barNum) + "." + String (beatInBar);
                    g.drawText (txt, roundToInt (x) + 4, 2, 46, getHeight() - 4, Justification::centredLeft, false);
                }
            }

            // Playhead triangle
            if (clip != nullptr)
            {
                auto& ts = owner.ctx.session.getEdit().tempoSequence;
                auto playBeat = ts.toBeats (transport.getPosition()).inBeats() - startBeatInEdit;
                auto px = owner.beatToX (playBeat);
                if (px >= -8.0f && px <= (float) getWidth() + 8.0f)
                {
                    Path tri;
                    tri.addTriangle (px - 5.0f, (float) getHeight() - 8.0f, px + 5.0f, (float) getHeight() - 8.0f, px, (float) getHeight());
                    g.setColour (theme::playhead);
                    g.fillPath (tri);
                }
            }
        }

        void mouseDown (const MouseEvent& e) override   { scrubTo (e); }
        void mouseDrag (const MouseEvent& e) override   { scrubTo (e); }

    private:
        void scrubTo (const MouseEvent& e)
        {
            auto& edit = owner.ctx.session.getEdit();
            auto beat = jmax (0.0, owner.snappedBeat (owner.xToBeat ((float) e.x), e.mods.isAltDown()));
            auto editBeat = te::BeatPosition::fromBeats (jmax (0.0, owner.clipStartBeatInEdit() + beat));
            edit.getTransport().setPosition (edit.tempoSequence.toTime (editBeat));
            owner.repaint();
        }

        PianoRollView& owner;
    };

    //==========================================================================
    // Vertical piano keyboard on the left. Click/drag to live-audition notes.
    class PianoRollView::Keyboard final : public Component
    {
    public:
        explicit Keyboard (PianoRollView& o) : owner (o) {}

        void paint (Graphics& g) override
        {
            g.fillAll (theme::panel);

            const int topPitch = jlimit (minPitch, maxPitch, owner.yToPitch (0.0f) + 1);
            const int botPitch = jlimit (minPitch, maxPitch, owner.yToPitch ((float) getHeight()) - 1);
            const float rh = (float) owner.rowHeight;
            const float w = (float) getWidth();

            std::array<bool, 128> playing {};
            auto& transport = owner.ctx.session.getEdit().getTransport();
            if (transport.isPlaying())
            {
                if (auto* clip = owner.getClip())
                {
                    auto& ts = owner.ctx.session.getEdit().tempoSequence;
                    auto playBeat = ts.toBeats (transport.getPosition()).inBeats() - owner.clipStartBeatInEdit();
                    for (auto* n : clip->getSequence().getNotes())
                        if (! n->isMute() && playBeat >= n->getStartBeat().inBeats() && playBeat < n->getEndBeat().inBeats())
                            playing[(size_t) jlimit (0, 127, n->getNoteNumber())] = true;
                }
            }

            const bool showScale = owner.scaleButton.getToggleState();

            for (int p = topPitch; p >= botPitch; --p)
            {
                const float y = owner.pitchToY (p);
                const bool black = isBlackKey (p);
                const bool active = (p == pressedPitch) || (p == owner.auditioningPitch) || playing[(size_t) p];
                const bool hover = (p == owner.hoveredPitch);

                Colour keyCol = black ? theme::bg.interpolatedWith (theme::panel, 0.35f)
                                      : theme::text.withAlpha (0.88f);
                if (active)
                    keyCol = theme::accent;
                else if (hover)
                    keyCol = black ? theme::raised.brighter (0.25f) : theme::text;

                if (black)
                {
                    g.setColour (theme::panel.brighter (0.04f));
                    g.fillRect (Rectangle<float> (0.0f, y, w, rh));
                    g.setColour (keyCol);
                    g.fillRoundedRectangle (Rectangle<float> (0.0f, y + 0.5f, w * 0.66f, jmax (1.0f, rh - 1.0f)), 2.0f);
                }
                else
                {
                    g.setColour (keyCol);
                    g.fillRect (Rectangle<float> (0.0f, y, w - 1.0f, rh));
                    g.setColour (theme::line.withAlpha (0.6f));
                    g.drawHorizontalLine (roundToInt (y + rh) - 1, 0.0f, w);
                }

                if (showScale && owner.isScaleRoot (p))
                {
                    g.setColour (active ? theme::bg : theme::good);
                    g.fillEllipse (w - 11.0f, y + rh * 0.5f - 3.0f, 6.0f, 6.0f);
                }

                if ((p % 12 == 0) || (hover && rh >= 14.0f))
                {
                    g.setColour (black ? (active ? theme::bg : theme::dim) : (active ? theme::bg : theme::bg.withAlpha (0.85f)));
                    g.setFont (theme::mono (jlimit (8.5f, 11.0f, rh * 0.62f)));
                    g.drawText (noteName (p), Rectangle<float> (4.0f, y, w - 14.0f, rh), Justification::centredRight, false);
                }
            }

            g.setColour (theme::line);
            g.drawVerticalLine (getWidth() - 1, 0.0f, (float) getHeight());
        }

        void mouseDown (const MouseEvent& e) override   { pressPitch (owner.yToPitch ((float) e.y)); }
        void mouseDrag (const MouseEvent& e) override   { auto p = owner.yToPitch ((float) e.y); if (p != pressedPitch) pressPitch (p); }
        void mouseUp (const MouseEvent&) override       { releasePressed(); }

        void mouseMove (const MouseEvent& e) override
        {
            auto p = owner.yToPitch ((float) e.y);
            if (p != owner.hoveredPitch) { owner.hoveredPitch = p; repaint(); }
        }

        void mouseExit (const MouseEvent&) override
        {
            if (owner.hoveredPitch != -1) { owner.hoveredPitch = -1; repaint(); }
        }

        void mouseWheelMove (const MouseEvent&, const MouseWheelDetails& wheel) override
        {
            owner.scrollY = jlimit (0.0, jmax (0.0, numPitches * owner.rowHeight - (double) getHeight()),
                                    owner.scrollY - wheel.deltaY * 96.0);
            owner.updateScrollBars();
            owner.repaint();
        }

    private:
        void pressPitch (int p)
        {
            p = jlimit (minPitch, maxPitch, p);
            if (pressedPitch >= 0 && pressedPitch != p)
                owner.auditionNoteOff (pressedPitch);
            pressedPitch = p;
            owner.auditionNoteOn (p, 0.85f);
            repaint();
        }

        void releasePressed()
        {
            if (pressedPitch >= 0)
            {
                owner.auditionNoteOff (pressedPitch);
                pressedPitch = -1;
                repaint();
            }
        }

        PianoRollView& owner;
        int pressedPitch = -1;
    };

    //==========================================================================
    // Main interactive Piano Roll note grid with full FL Studio tool support.
    class PianoRollView::Grid final : public Component
    {
    public:
        explicit Grid (PianoRollView& o) : owner (o) { setWantsKeyboardFocus (true); }

        void paint (Graphics& g) override
        {
            g.fillAll (theme::bg);

            const int topPitch = jlimit (minPitch, maxPitch, owner.yToPitch (0.0f) + 1);
            const int botPitch = jlimit (minPitch, maxPitch, owner.yToPitch ((float) getHeight()) - 1);
            const float rh = (float) owner.rowHeight;
            const float w = (float) getWidth();
            const bool showScale = owner.scaleButton.getToggleState();

            // 1. Horizontal pitch lanes
            for (int p = topPitch; p >= botPitch; --p)
            {
                const float y = owner.pitchToY (p);
                const bool black = isBlackKey (p);
                Colour rowCol = black ? theme::bg.interpolatedWith (theme::panel, 0.25f)
                                      : theme::panel.brighter (0.03f);
                if (showScale)
                {
                    if (owner.isScaleRoot (p))
                        rowCol = rowCol.interpolatedWith (theme::good, 0.14f);
                    else if (owner.isNoteInScale (p))
                        rowCol = rowCol.interpolatedWith (theme::accent, 0.06f);
                }
                g.setColour (rowCol);
                g.fillRect (Rectangle<float> (0.0f, y, w, rh));

                const bool isC = (p % 12 == 0);
                g.setColour (isC ? theme::line.brighter (0.2f) : theme::line.withAlpha (0.45f));
                g.drawHorizontalLine (roundToInt (y + rh) - 1, 0.0f, w);
            }

            // 2. Shade past the current clip end
            const double clipLen = owner.clipLengthBeats();
            const float clipEndX = owner.beatToX (clipLen);
            if (clipEndX < w)
            {
                g.setColour (theme::bg.withAlpha (0.42f));
                g.fillRect (Rectangle<float> (jmax (0.0f, clipEndX), 0.0f, w - jmax (0.0f, clipEndX), (float) getHeight()));
            }

            // 3. Vertical beat / bar / subdivision grid lines
            const double startBeatInEdit = owner.clipStartBeatInEdit();
            const double step = owner.snapBeats() > 0.0 ? owner.snapBeats() : 0.25;
            const double drawStep = (step * owner.pixelsPerBeat >= 10.0) ? step : (owner.pixelsPerBeat >= 20.0 ? 1.0 : 4.0);
            const double firstBeat = std::floor (jmax (0.0, owner.scrollBeat) / drawStep) * drawStep;
            const double lastBeat = owner.xToBeat (w) + drawStep;

            for (double b = firstBeat; b <= lastBeat; b += drawStep)
            {
                const float x = owner.beatToX (b);
                const double editBeat = startBeatInEdit + b;
                const bool isBeat = std::abs (editBeat - std::round (editBeat)) < 1.0e-4;
                const bool isBar = isBeat && (roundToInt (editBeat) % 4 == 0);

                g.setColour (isBar ? theme::line.brighter (0.45f)
                           : isBeat ? theme::line.brighter (0.12f)
                                    : theme::line.withAlpha (0.45f));
                g.drawVerticalLine (roundToInt (x), 0.0f, (float) getHeight());
            }

            if (clipEndX >= 0.0f && clipEndX <= w)
            {
                g.setColour (theme::accent.withAlpha (0.45f));
                g.drawVerticalLine (roundToInt (clipEndX), 0.0f, (float) getHeight());
            }

            auto* clip = owner.getClip();
            if (clip == nullptr)
            {
                g.setColour (theme::dim);
                g.setFont (theme::ui (15.0f));
                g.drawText ("Click + Clip to create a MIDI clip and start drawing notes.", getLocalBounds(), Justification::centred);
                return;
            }

            // 4. Ghost notes from other MIDI clips in the session
            if (owner.ghostButton.getToggleState())
            {
                auto& ts = owner.ctx.session.getEdit().tempoSequence;
                for (auto* other : owner.ctx.session.getAllMidiClips())
                {
                    if (other == nullptr || other == clip) continue;
                    const double otherOffset = ts.toBeats (other->getPosition().getStart()).inBeats() - startBeatInEdit;
                    g.setColour (theme::dim.withAlpha (0.20f));
                    for (auto* n : other->getSequence().getNotes())
                    {
                        const int p = n->getNoteNumber();
                        if (p < botPitch || p > topPitch) continue;
                        const float x1 = owner.beatToX (n->getStartBeat().inBeats() + otherOffset);
                        const float x2 = owner.beatToX (n->getEndBeat().inBeats() + otherOffset);
                        if (x2 < 0.0f || x1 > w) continue;
                        g.fillRoundedRectangle (Rectangle<float> (x1, owner.pitchToY (p) + 1.5f, jmax (3.0f, x2 - x1), jmax (2.0f, rh - 3.0f)), 2.5f);
                    }
                }
            }

            // 5. Active clip's notes
            const Colour baseCol = clipColour (clip);
            for (auto* n : clip->getSequence().getNotes())
            {
                const int p = n->getNoteNumber();
                if (p < botPitch || p > topPitch) continue;
                const float x1 = owner.beatToX (n->getStartBeat().inBeats());
                const float x2 = owner.beatToX (n->getEndBeat().inBeats());
                if (x2 < 0.0f || x1 > w) continue;

                const auto rect = Rectangle<float> (x1, owner.pitchToY (p) + 1.0f, jmax (4.0f, x2 - x1 - 0.5f), jmax (3.0f, rh - 2.0f));
                const bool sel = owner.isNoteSelected (n);
                const bool muted = n->isMute();
                const float velFrac = jlimit (0.25f, 1.0f, (float) n->getVelocity() / 127.0f);

                Colour fill = muted ? theme::raised.brighter (0.12f)
                                    : baseCol.withMultipliedBrightness (0.55f + 0.55f * velFrac);
                if (sel) fill = fill.interpolatedWith (Colours::white, muted ? 0.15f : 0.25f);

                g.setColour (muted ? fill.withAlpha (0.55f) : fill);
                g.fillRoundedRectangle (rect, 3.0f);

                if (muted)
                {
                    g.setColour (theme::dim.withAlpha (0.65f));
                    g.drawLine (rect.getX() + 3.0f, rect.getBottom() - 3.0f, rect.getRight() - 3.0f, rect.getY() + 3.0f, 1.0f);
                }
                else
                {
                    g.setColour (Colours::white.withAlpha (0.35f));
                    g.fillRoundedRectangle (Rectangle<float> (rect.getX() + 1.5f, rect.getY() + 2.0f, 2.5f, jmax (1.0f, (rect.getHeight() - 4.0f) * velFrac)), 1.0f);
                }

                g.setColour (sel ? theme::text : (muted ? theme::line : baseCol.darker (0.45f)));
                g.drawRoundedRectangle (rect.reduced (0.5f), 3.0f, sel ? 1.6f : 1.0f);

                if (rect.getWidth() >= 28.0f && rh >= 12.0f)
                {
                    g.setColour (muted ? theme::dim : (fill.getPerceivedBrightness() > 0.55f ? Colours::black.withAlpha (0.85f) : Colours::white.withAlpha (0.92f)));
                    g.setFont (theme::mono (jlimit (8.5f, 11.0f, rh * 0.58f)));
                    g.drawText (noteName (p), rect.reduced (6.0f, 0.0f), Justification::centredLeft, true);
                }
            }

            // 6. Marquee / Zoom rectangle overlay
            if (marquee)
            {
                const Colour c = (mode == DragMode::zoomBox) ? theme::warn : theme::accent;
                g.setColour (c.withAlpha (0.14f));
                g.fillRect (*marquee);
                g.setColour (c);
                g.drawRect (*marquee, 1);
            }

            // 7. Slice tool knife line overlay
            if (mode == DragMode::slicing)
            {
                const float sx = owner.beatToX (sliceBeat);
                const float y0 = (float) jmin (sliceStartY, sliceCurY);
                const float y1 = (float) jmax (sliceStartY, sliceCurY);
                g.setColour (theme::bad);
                float dashes[] = { 5.0f, 4.0f };
                g.drawDashedLine (Line<float> (sx, y0, sx, y1), dashes, 2, 2.0f);
                g.fillEllipse (sx - 3.5f, y0 - 3.5f, 7.0f, 7.0f);
                g.fillEllipse (sx - 3.5f, y1 - 3.5f, 7.0f, 7.0f);
            }

            // 8. Scrub / Playback cursor overlay
            if (mode == DragMode::scrubbing)
            {
                const float sx = owner.beatToX (scrubBeat);
                g.setColour (theme::warn);
                g.drawVerticalLine (roundToInt (sx), 0.0f, (float) getHeight());
                g.setColour (theme::warn.withAlpha (0.18f));
                g.fillRect (Rectangle<float> (sx - 3.0f, 0.0f, 6.0f, (float) getHeight()));
            }

            // 9. Live playhead
            auto& transport = owner.ctx.session.getEdit().getTransport();
            auto& ts = owner.ctx.session.getEdit().tempoSequence;
            const double playBeat = ts.toBeats (transport.getPosition()).inBeats() - startBeatInEdit;
            const float px = owner.beatToX (playBeat);
            if (px >= 0.0f && px <= w)
            {
                g.setColour (theme::playhead);
                g.drawVerticalLine (roundToInt (px), 0.0f, (float) getHeight());
            }
        }

        void mouseMove (const MouseEvent& e) override
        {
            auto p = owner.yToPitch ((float) e.y);
            if (p != owner.hoveredPitch)
            {
                owner.hoveredPitch = p;
                owner.keyboard->repaint();
            }

            switch (owner.activeTool)
            {
                case Tool::slice:  setMouseCursor (MouseCursor::CrosshairCursor); return;
                case Tool::select: setMouseCursor (MouseCursor::CrosshairCursor); return;
                case Tool::zoom:   setMouseCursor (MouseCursor::CrosshairCursor); return;
                case Tool::scrub:  setMouseCursor (MouseCursor::LeftRightResizeCursor); return;
                case Tool::erase:
                case Tool::mute:   setMouseCursor (MouseCursor::PointingHandCursor); return;
                case Tool::draw:
                case Tool::paint:  break;
            }

            auto [note, zone] = hitTestNote (e.getPosition());
            if (note != nullptr && (zone == HitZone::leftEdge || zone == HitZone::rightEdge))
                setMouseCursor (MouseCursor::LeftRightResizeCursor);
            else if (note != nullptr)
                setMouseCursor (MouseCursor::DraggingHandCursor);
            else
                setMouseCursor (MouseCursor::NormalCursor);
        }

        void mouseDown (const MouseEvent& e) override
        {
            grabKeyboardFocus();
            auto* clip = owner.getClip();
            if (clip == nullptr) return;
            auto& um = owner.ctx.session.getEdit().getUndoManager();

            auto [hit, zone] = hitTestNote (e.getPosition());

            // Zoom tool right-click: reset zoom to fit
            if (owner.activeTool == Tool::zoom && e.mods.isPopupMenu())
            {
                owner.pixelsPerBeat = 96.0;
                owner.rowHeight = 18.0;
                owner.fitViewToNotes();
                return;
            }

            // Right-click in any other tool: FL Studio-style instant delete / erase-sweep
            if (e.mods.isPopupMenu() || owner.activeTool == Tool::erase)
            {
                mode = DragMode::erasing;
                if (hit != nullptr)
                {
                    owner.ctx.session.beginAction ("Delete note");
                    owner.selectedNoteStates.removeAllInstancesOf (hit->state);
                    clip->getSequence().removeNote (*hit, &um);
                    owner.repaint();
                }
                return;
            }

            // Mute tool: toggle mute on click & drag-sweep
            if (owner.activeTool == Tool::mute)
            {
                mode = DragMode::muting;
                muteTarget = (hit != nullptr) ? ! hit->isMute() : true;
                mutedTouched.clear();
                owner.ctx.session.beginAction (muteTarget ? "Mute notes" : "Unmute notes");
                if (hit != nullptr)
                {
                    hit->setMute (muteTarget, &um);
                    mutedTouched.add (hit->state);
                    owner.repaint();
                }
                return;
            }

            // Slice tool: drag a cut line across notes
            if (owner.activeTool == Tool::slice)
            {
                mode = DragMode::slicing;
                sliceBeat = jmax (0.0, owner.snappedBeat (owner.xToBeat ((float) e.x), e.mods.isAltDown()));
                sliceStartY = sliceCurY = e.y;
                repaint();
                return;
            }

            // Zoom tool: box zoom
            if (owner.activeTool == Tool::zoom)
            {
                mode = DragMode::zoomBox;
                marqueeStart = e.getPosition();
                marquee = Rectangle<int> (marqueeStart, marqueeStart);
                repaint();
                return;
            }

            // Scrub / Playback tool: live chord audition under vertical scrub line
            if (owner.activeTool == Tool::scrub)
            {
                mode = DragMode::scrubbing;
                scrubNotes.clear();
                updateScrub (*clip, jmax (0.0, owner.xToBeat ((float) e.x)));
                return;
            }

            // Select tool (or Shift/Cmd drag on empty space in Draw/Paint): marquee selection
            if ((owner.activeTool == Tool::select && hit == nullptr)
                || (hit == nullptr && (e.mods.isShiftDown() || e.mods.isCommandDown())))
            {
                mode = DragMode::marquee;
                marqueeStart = e.getPosition();
                marquee = Rectangle<int> (marqueeStart, marqueeStart);
                marqueeBaseSelection = e.mods.isShiftDown() ? owner.selectedNoteStates : Array<ValueTree>();
                if (! e.mods.isShiftDown()) owner.clearSelection();
                repaint();
                return;
            }

            // Paint tool on empty space: stamp notes across grid cells as you drag!
            if (owner.activeTool == Tool::paint && hit == nullptr)
            {
                mode = DragMode::painting;
                paintedCells.clear();
                owner.ctx.session.beginAction ("Paint notes");
                paintCellAt (*clip, e);
                return;
            }

            // Clicked an existing note (Draw, Paint, or Select)
            if (hit != nullptr)
            {
                if (e.mods.isShiftDown() || e.mods.isCommandDown())
                    owner.toggleSelect (hit);
                else if (! owner.isNoteSelected (hit))
                    owner.selectOnly (hit);

                dragOriginBeat = owner.xToBeat ((float) e.x);
                dragOriginPitch = owner.yToPitch ((float) e.y);
                lastAuditionPitch = hit->getNoteNumber();
                owner.auditionNoteOn (lastAuditionPitch, (float) hit->getVelocity() / 127.0f);

                captureSnapshots (*clip);
                owner.ctx.session.beginAction (zone == HitZone::body ? "Move notes" : "Resize notes");
                mode = (zone == HitZone::rightEdge) ? DragMode::resizeRight
                     : (zone == HitZone::leftEdge)  ? DragMode::resizeLeft
                                                    : DragMode::move;
                owner.repaint();
                return;
            }

            // Draw tool on empty space: draw a single note (or chord stamp) immediately and allow stretching its length!
            const double startBeat = jmax (0.0, owner.snappedBeat (owner.xToBeat ((float) e.x), e.mods.isAltDown()));
            const int rootPitch = jlimit (minPitch, maxPitch, owner.yToPitch ((float) e.y));
            const double len = jmax (0.0625, owner.lastNoteLength);
            auto intervals = owner.stampIntervals();

            owner.ctx.session.beginAction (intervals.size() > 1 ? "Stamp chord" : "Draw note");
            owner.ensureClipCoversBeat (startBeat + len);
            owner.clearSelection();
            drawingNotes.clear();
            for (int iv : intervals)
            {
                const int p = jlimit (minPitch, maxPitch, rootPitch + iv);
                if (auto* created = clip->getSequence().addNote (p,
                                                                 te::BeatPosition::fromBeats (startBeat),
                                                                 te::BeatDuration::fromBeats (len),
                                                                 100, 0, &um))
                {
                    owner.selectedNoteStates.add (created->state);
                    drawingNotes.push_back ({ created->state, iv });
                    owner.auditionNoteOn (p, 100.0f / 127.0f);
                }
            }
            if (! drawingNotes.empty())
            {
                lastAuditionPitch = rootPitch;
                drawStartBeat = startBeat;
                mode = DragMode::drawNew;
            }
            owner.repaint();
        }

        void mouseDrag (const MouseEvent& e) override
        {
            auto* clip = owner.getClip();
            if (clip == nullptr) return;
            auto& um = owner.ctx.session.getEdit().getUndoManager();

            if (mode == DragMode::erasing)
            {
                if (auto [hit, zone] = hitTestNote (e.getPosition()); hit != nullptr)
                {
                    owner.selectedNoteStates.removeAllInstancesOf (hit->state);
                    clip->getSequence().removeNote (*hit, &um);
                    owner.repaint();
                }
                return;
            }

            if (mode == DragMode::muting)
            {
                if (auto [hit, zone] = hitTestNote (e.getPosition()); hit != nullptr && ! mutedTouched.contains (hit->state))
                {
                    hit->setMute (muteTarget, &um);
                    mutedTouched.add (hit->state);
                    owner.repaint();
                }
                return;
            }

            if (mode == DragMode::slicing)
            {
                sliceBeat = jmax (0.0, owner.snappedBeat (owner.xToBeat ((float) e.x), e.mods.isAltDown()));
                sliceCurY = e.y;
                repaint();
                return;
            }

            if (mode == DragMode::scrubbing)
            {
                updateScrub (*clip, jmax (0.0, owner.xToBeat ((float) e.x)));
                return;
            }

            if (mode == DragMode::painting)
            {
                paintCellAt (*clip, e);
                return;
            }

            if (mode == DragMode::marquee || mode == DragMode::zoomBox)
            {
                marquee = Rectangle<int>::leftTopRightBottom (jmin (marqueeStart.x, e.x), jmin (marqueeStart.y, e.y),
                                                              jmax (marqueeStart.x, e.x), jmax (marqueeStart.y, e.y));
                if (mode == DragMode::marquee)
                {
                    owner.selectedNoteStates = marqueeBaseSelection;
                    for (auto* n : clip->getSequence().getNotes())
                    {
                        const auto r = noteRect (*n).toNearestInt();
                        if (marquee->intersects (r))
                            owner.selectedNoteStates.addIfNotAlreadyThere (n->state);
                    }
                }
                owner.repaint();
                return;
            }

            if (mode == DragMode::drawNew)
            {
                const double curBeat = owner.snappedBeat (owner.xToBeat ((float) e.x), e.mods.isAltDown());
                const double minStep = owner.snapBeats() > 0.0 && ! e.mods.isAltDown() ? owner.snapBeats() : 0.0625;
                const double newLen = jmax (minStep, curBeat - drawStartBeat);
                const int rootPitch = jlimit (minPitch, maxPitch, owner.yToPitch ((float) e.y));
                const bool pitchChanged = (rootPitch != lastAuditionPitch);

                if (pitchChanged)
                {
                    for (auto& dn : drawingNotes)
                        if (auto* n = clip->getSequence().getNoteFor (dn.state))
                            owner.auditionNoteOff (n->getNoteNumber());
                }

                for (auto& dn : drawingNotes)
                {
                    if (auto* n = clip->getSequence().getNoteFor (dn.state))
                    {
                        if (e.getDistanceFromDragStart() > 6)
                        {
                            owner.ensureClipCoversBeat (drawStartBeat + newLen);
                            n->setStartAndLength (te::BeatPosition::fromBeats (drawStartBeat),
                                                  te::BeatDuration::fromBeats (newLen), &um);
                            owner.lastNoteLength = newLen;
                        }
                        if (pitchChanged)
                        {
                            const int p = jlimit (minPitch, maxPitch, rootPitch + dn.interval);
                            n->setNoteNumber (p, &um);
                            owner.auditionNoteOn (p, 100.0f / 127.0f);
                        }
                    }
                }
                if (pitchChanged) lastAuditionPitch = rootPitch;
                owner.repaint();
                return;
            }

            if (mode == DragMode::move)
            {
                const double rawDeltaBeat = owner.xToBeat ((float) e.x) - dragOriginBeat;
                const double step = owner.snapBeats();
                const double deltaBeat = (step > 0.0 && ! e.mods.isAltDown()) ? std::round (rawDeltaBeat / step) * step : rawDeltaBeat;
                const int deltaPitch = owner.yToPitch ((float) e.y) - dragOriginPitch;

                double minStart = 1.0e9;
                int loPitch = maxPitch, hiPitch = minPitch;
                for (auto& snap : snapshots)
                {
                    minStart = jmin (minStart, snap.start);
                    loPitch = jmin (loPitch, snap.pitch);
                    hiPitch = jmax (hiPitch, snap.pitch);
                }
                const double clampedBeat = jmax (-minStart, deltaBeat);
                const int clampedPitch = jlimit (minPitch - loPitch, maxPitch - hiPitch, deltaPitch);

                double maxEnd = 0.0;
                for (auto& snap : snapshots)
                {
                    if (auto* n = clip->getSequence().getNoteFor (snap.state))
                    {
                        n->setStartAndLength (te::BeatPosition::fromBeats (snap.start + clampedBeat),
                                              te::BeatDuration::fromBeats (snap.length), &um);
                        n->setNoteNumber (snap.pitch + clampedPitch, &um);
                        maxEnd = jmax (maxEnd, snap.start + clampedBeat + snap.length);
                    }
                }
                if (maxEnd > 0.0) owner.ensureClipCoversBeat (maxEnd);

                if (! snapshots.empty())
                {
                    const int leadPitch = snapshots.front().pitch + clampedPitch;
                    if (leadPitch != lastAuditionPitch)
                    {
                        if (lastAuditionPitch >= 0) owner.auditionNoteOff (lastAuditionPitch);
                        owner.auditionNoteOn (leadPitch, (float) snapshots.front().velocity / 127.0f);
                        lastAuditionPitch = leadPitch;
                    }
                }
                owner.repaint();
                return;
            }

            if (mode == DragMode::resizeRight || mode == DragMode::resizeLeft)
            {
                const double rawDelta = owner.xToBeat ((float) e.x) - dragOriginBeat;
                const double step = owner.snapBeats();
                const double delta = (step > 0.0 && ! e.mods.isAltDown()) ? std::round (rawDelta / step) * step : rawDelta;
                const double minLen = (step > 0.0 && ! e.mods.isAltDown()) ? step : 0.0625;

                double maxEnd = 0.0;
                for (auto& snap : snapshots)
                {
                    if (auto* n = clip->getSequence().getNoteFor (snap.state))
                    {
                        if (mode == DragMode::resizeRight)
                        {
                            const double newLen = jmax (minLen, snap.length + delta);
                            n->setStartAndLength (te::BeatPosition::fromBeats (snap.start),
                                                  te::BeatDuration::fromBeats (newLen), &um);
                            owner.lastNoteLength = newLen;
                            maxEnd = jmax (maxEnd, snap.start + newLen);
                        }
                        else
                        {
                            const double end = snap.start + snap.length;
                            const double newStart = jlimit (0.0, end - minLen, snap.start + delta);
                            const double newLen = end - newStart;
                            n->setStartAndLength (te::BeatPosition::fromBeats (newStart),
                                                  te::BeatDuration::fromBeats (newLen), &um);
                            owner.lastNoteLength = newLen;
                            maxEnd = jmax (maxEnd, end);
                        }
                    }
                }
                if (maxEnd > 0.0) owner.ensureClipCoversBeat (maxEnd);
                owner.repaint();
            }
        }

        void mouseUp (const MouseEvent&) override
        {
            if (mode == DragMode::slicing)
            {
                const int pA = owner.yToPitch ((float) jmin (sliceStartY, sliceCurY));
                const int pB = owner.yToPitch ((float) jmax (sliceStartY, sliceCurY));
                owner.sliceNotesAt (sliceBeat, jmin (pA, pB), jmax (pA, pB));
            }
            else if (mode == DragMode::zoomBox && marquee && marquee->getWidth() > 12 && marquee->getHeight() > 12)
            {
                const double b1 = jmax (0.0, owner.xToBeat ((float) marquee->getX()));
                const double b2 = jmax (b1 + 0.5, owner.xToBeat ((float) marquee->getRight()));
                const int hiP = owner.yToPitch ((float) marquee->getY());
                const int loP = owner.yToPitch ((float) marquee->getBottom());
                const int spanP = jmax (6, hiP - loP + 1);
                owner.pixelsPerBeat = jlimit (24.0, 420.0, (double) getWidth() / (b2 - b1));
                owner.rowHeight = jlimit (10.0, 36.0, (double) getHeight() / (double) spanP);
                owner.scrollBeat = b1;
                owner.scrollY = jmax (0.0, (double) (maxPitch - hiP) * owner.rowHeight);
                owner.updateScrollBars();
            }
            else if (mode == DragMode::scrubbing)
            {
                for (int p : scrubNotes) owner.auditionNoteOff (p);
                scrubNotes.clear();
            }
            else if (mode == DragMode::drawNew)
            {
                if (auto* clip = owner.getClip())
                    for (auto& dn : drawingNotes)
                        if (auto* n = clip->getSequence().getNoteFor (dn.state))
                            owner.auditionNoteOff (n->getNoteNumber());
            }

            if (lastAuditionPitch >= 0)
            {
                owner.auditionNoteOff (lastAuditionPitch);
                lastAuditionPitch = -1;
            }
            if (mode != DragMode::none && mode != DragMode::marquee && mode != DragMode::zoomBox && mode != DragMode::scrubbing)
                owner.ctx.session.notifyChanged();

            mode = DragMode::none;
            marquee.reset();
            snapshots.clear();
            drawingNotes.clear();
            mutedTouched.clear();
            paintedCells.clear();
            owner.repaint();
        }

        void mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& wheel) override
        {
            if (e.mods.isCommandDown())
            {
                const double beatAtMouse = owner.xToBeat ((float) e.x);
                const double factor = std::pow (1.18, wheel.deltaY * 4.0);
                owner.pixelsPerBeat = jlimit (24.0, 420.0, owner.pixelsPerBeat * factor);
                owner.scrollBeat = jmax (0.0, beatAtMouse - (double) e.x / owner.pixelsPerBeat);
                owner.updateScrollBars();
                owner.repaint();
                return;
            }
            if (e.mods.isAltDown())
            {
                const double factor = std::pow (1.15, wheel.deltaY * 4.0);
                owner.rowHeight = jlimit (10.0, 36.0, owner.rowHeight * factor);
                owner.updateScrollBars();
                owner.repaint();
                return;
            }
            if (e.mods.isShiftDown() || std::abs (wheel.deltaX) > std::abs (wheel.deltaY))
            {
                const double d = std::abs (wheel.deltaX) > 0.001 ? -wheel.deltaX : -wheel.deltaY;
                owner.scrollBeat = jmax (0.0, owner.scrollBeat + d * 4.0);
                owner.updateScrollBars();
                owner.repaint();
                return;
            }
            owner.scrollY = jlimit (0.0, jmax (0.0, numPitches * owner.rowHeight - (double) getHeight()),
                                    owner.scrollY - wheel.deltaY * 96.0);
            owner.updateScrollBars();
            owner.repaint();
        }

        bool keyPressed (const KeyPress& k) override   { return owner.pianoKey (k); }

    private:
        enum class HitZone { none, body, leftEdge, rightEdge };
        enum class DragMode { none, drawNew, painting, move, resizeLeft, resizeRight, erasing, muting, slicing, marquee, zoomBox, scrubbing };

        struct NoteSnapshot
        {
            ValueTree state;
            double start = 0.0, length = 0.5;
            int pitch = 60, velocity = 100;
        };

        struct DrawingNote
        {
            ValueTree state;
            int interval = 0;
        };

        Rectangle<float> noteRect (const te::MidiNote& n) const
        {
            const float x1 = owner.beatToX (n.getStartBeat().inBeats());
            const float x2 = owner.beatToX (n.getEndBeat().inBeats());
            return Rectangle<float> (x1, owner.pitchToY (n.getNoteNumber()) + 1.0f,
                                     jmax (4.0f, x2 - x1), jmax (3.0f, (float) owner.rowHeight - 2.0f));
        }

        std::pair<te::MidiNote*, HitZone> hitTestNote (Point<int> pt) const
        {
            auto* clip = owner.getClip();
            if (clip == nullptr) return { nullptr, HitZone::none };
            auto& notes = clip->getSequence().getNotes();
            for (int i = notes.size() - 1; i >= 0; --i)
            {
                auto* n = notes[i];
                auto r = noteRect (*n);
                if (! r.expanded (2.0f, 1.0f).contains (pt.toFloat())) continue;
                const float edgeW = jmin (8.0f, r.getWidth() * 0.28f);
                if ((float) pt.x >= r.getRight() - edgeW) return { n, HitZone::rightEdge };
                if ((float) pt.x <= r.getX() + edgeW)     return { n, HitZone::leftEdge };
                return { n, HitZone::body };
            }
            return { nullptr, HitZone::none };
        }

        void captureSnapshots (te::MidiClip& clip)
        {
            snapshots.clear();
            for (auto* n : clip.getSequence().getNotes())
                if (owner.isNoteSelected (n))
                    snapshots.push_back ({ n->state, n->getStartBeat().inBeats(), n->getLengthBeats().inBeats(), n->getNoteNumber(), n->getVelocity() });
        }

        void paintCellAt (te::MidiClip& clip, const MouseEvent& e)
        {
            const double step = owner.snapBeats() > 0.0 ? owner.snapBeats() : 0.25;
            const double cellBeat = std::floor (jmax (0.0, owner.xToBeat ((float) e.x)) / step) * step;
            const int cellIdx = roundToInt (cellBeat / step);
            const int rootPitch = jlimit (minPitch, maxPitch, owner.yToPitch ((float) e.y));
            const auto key = std::make_pair (cellIdx, rootPitch);
            if (paintedCells.count (key) > 0) return;
            paintedCells.insert (key);

            auto& um = owner.ctx.session.getEdit().getUndoManager();
            const double len = jmin (step, jmax (0.0625, owner.lastNoteLength));
            owner.ensureClipCoversBeat (cellBeat + len);

            if (lastAuditionPitch >= 0) owner.auditionNoteOff (lastAuditionPitch);
            for (int iv : owner.stampIntervals())
            {
                const int p = jlimit (minPitch, maxPitch, rootPitch + iv);
                // Avoid stacking duplicate notes at the exact same beat + pitch
                bool exists = false;
                for (auto* existing : clip.getSequence().getNotes())
                    if (existing->getNoteNumber() == p && std::abs (existing->getStartBeat().inBeats() - cellBeat) < 1.0e-3)
                        { exists = true; break; }
                if (! exists)
                {
                    if (auto* created = clip.getSequence().addNote (p, te::BeatPosition::fromBeats (cellBeat),
                                                                    te::BeatDuration::fromBeats (len), 100, 0, &um))
                        owner.selectedNoteStates.addIfNotAlreadyThere (created->state);
                }
                owner.auditionNoteOn (p, 0.8f);
            }
            lastAuditionPitch = rootPitch;
            owner.repaint();
        }

        void updateScrub (te::MidiClip& clip, double beat)
        {
            scrubBeat = beat;
            std::set<int> nowPlaying;
            for (auto* n : clip.getSequence().getNotes())
                if (! n->isMute() && beat >= n->getStartBeat().inBeats() && beat < n->getEndBeat().inBeats())
                    nowPlaying.insert (n->getNoteNumber());

            for (int p : scrubNotes)
                if (nowPlaying.count (p) == 0)
                    owner.auditionNoteOff (p);
            for (int p : nowPlaying)
                if (scrubNotes.count (p) == 0)
                    owner.auditionNoteOn (p, 0.8f);

            scrubNotes = std::move (nowPlaying);
            owner.repaint();
        }

        PianoRollView& owner;
        DragMode mode = DragMode::none;
        double dragOriginBeat = 0.0, drawStartBeat = 0.0, sliceBeat = 0.0, scrubBeat = 0.0;
        int dragOriginPitch = 60, lastAuditionPitch = -1, sliceStartY = 0, sliceCurY = 0;
        bool muteTarget = true;
        std::vector<DrawingNote> drawingNotes;
        std::vector<NoteSnapshot> snapshots;
        Array<ValueTree> mutedTouched, marqueeBaseSelection;
        std::set<std::pair<int, int>> paintedCells;
        std::set<int> scrubNotes;
        Point<int> marqueeStart;
        std::optional<Rectangle<int>> marquee;
    };

    //==========================================================================
    // Bottom velocity lane synced horizontally with the note grid.
    class PianoRollView::VelocityLane final : public Component
    {
    public:
        explicit VelocityLane (PianoRollView& o) : owner (o) {}

        void paint (Graphics& g) override
        {
            g.fillAll (theme::panel);
            g.setColour (theme::line);
            g.drawHorizontalLine (0, 0.0f, (float) getWidth());

            g.setColour (theme::line.withAlpha (0.35f));
            for (float frac : { 0.25f, 0.5f, 0.75f })
                g.drawHorizontalLine (roundToInt ((float) getHeight() * (1.0f - frac)), 0.0f, (float) getWidth());

            auto* clip = owner.getClip();
            if (clip == nullptr) return;

            const Colour baseCol = clipColour (clip);
            const float h = (float) getHeight();

            for (auto* n : clip->getSequence().getNotes())
            {
                const float x = owner.beatToX (n->getStartBeat().inBeats());
                if (x < -10.0f || x > (float) getWidth() + 10.0f) continue;

                const float frac = jlimit (0.01f, 1.0f, (float) n->getVelocity() / 127.0f);
                const float top = h - 4.0f - frac * (h - 12.0f);
                const bool sel = owner.isNoteSelected (n);

                g.setColour (n->isMute() ? theme::dim.withAlpha (0.4f) : (sel ? theme::text : baseCol.withAlpha (0.85f)));
                g.fillRoundedRectangle (Rectangle<float> (x - 2.0f, top, 4.0f, h - top - 2.0f), 1.5f);
                g.fillEllipse (x - 3.5f, top - 3.5f, 7.0f, 7.0f);
            }
        }

        void mouseDown (const MouseEvent& e) override
        {
            owner.ctx.session.beginAction ("Edit velocity");
            paintVelocity (e);
        }

        void mouseDrag (const MouseEvent& e) override   { paintVelocity (e); }
        void mouseUp (const MouseEvent&) override       { owner.ctx.session.notifyChanged(); }

    private:
        void paintVelocity (const MouseEvent& e)
        {
            auto* clip = owner.getClip();
            if (clip == nullptr) return;
            auto& um = owner.ctx.session.getEdit().getUndoManager();

            const float h = (float) getHeight();
            const int vel = jlimit (1, 127, roundToInt ((1.0f - ((float) e.y - 6.0f) / jmax (1.0f, h - 12.0f)) * 127.0f));
            const bool restrictToSel = ! owner.selectedNoteStates.isEmpty();

            bool changed = false;
            for (auto* n : clip->getSequence().getNotes())
            {
                if (restrictToSel && ! owner.isNoteSelected (n)) continue;
                const float x = owner.beatToX (n->getStartBeat().inBeats());
                if (std::abs (x - (float) e.x) <= 10.0f)
                {
                    n->setVelocity (vel, &um);
                    changed = true;
                }
            }
            if (changed) owner.repaint();
        }

        PianoRollView& owner;
    };

    //==========================================================================
    PianoRollView::PianoRollView (AppContext& c, te::MidiClip* initialClip) : ctx (c)
    {
        if (initialClip != nullptr)
            clipId = initialClip->itemID;

        // Row 1 controls
        clipCombo.onChange = [this]
        {
            auto idx = clipCombo.getSelectedItemIndex();
            if (isPositiveAndBelow (idx, listedClipIds.size()))
            {
                clipId = listedClipIds[idx];
                clearSelection();
                if (auto* cl = getClip())
                    if (auto* t = cl->getAudioTrack())
                        ctx.session.ensureTrackSynth (*t);
                refreshSynthButton();
                fitViewToNotes();
                repaint();
            }
        };
        addAndMakeVisible (clipCombo);

        newClipButton.setTooltip ("Create a new 4-bar MIDI clip on the selected track (or a new Keys track)");
        newClipButton.onClick = [this] { createNewClip(); };
        addAndMakeVisible (newClipButton);

        synthButton.setTooltip ("Open this track's synth plugin window (KRD - Synth or third-party VST3 instrument)");
        synthButton.setColour (TextButton::buttonColourId, theme::accent.withAlpha (0.22f));
        synthButton.setColour (TextButton::textColourOffId, theme::text);
        synthButton.onClick = [this] { openTrackSynth(); };
        addAndMakeVisible (synthButton);

        synthMenuButton.setTooltip ("Switch synth mode, load a preset, or pick another instrument plugin");
        synthMenuButton.setColour (TextButton::buttonColourId, theme::accent.withAlpha (0.22f));
        synthMenuButton.setColour (TextButton::textColourOffId, theme::text);
        synthMenuButton.onClick = [this] { showSynthMenu(); };
        addAndMakeVisible (synthMenuButton);

        snapCombo.addItem ("1/1 Bar", 1);
        snapCombo.addItem ("1/2", 2);
        snapCombo.addItem ("1/4 Beat", 3);
        snapCombo.addItem ("1/8", 4);
        snapCombo.addItem ("1/16", 5);
        snapCombo.addItem ("1/32", 6);
        snapCombo.addItem ("1/8T", 7);
        snapCombo.addItem ("1/16T", 8);
        snapCombo.addItem ("Off", 9);
        snapCombo.setSelectedId (5, dontSendNotification);
        snapCombo.onChange = [this] { repaint(); };
        addAndMakeVisible (snapCombo);

        stampCombo.addItem ("Stamp: Note", 1);
        stampCombo.addItem ("Major", 2);
        stampCombo.addItem ("Minor", 3);
        stampCombo.addItem ("Maj7", 4);
        stampCombo.addItem ("Min7", 5);
        stampCombo.addItem ("Dom7", 6);
        stampCombo.addItem ("Sus2", 7);
        stampCombo.addItem ("Sus4", 8);
        stampCombo.addItem ("Power 5th", 9);
        stampCombo.addItem ("Octave", 10);
        stampCombo.setSelectedId (1, dontSendNotification);
        stampCombo.setTooltip ("Chord stamp: Draw or Paint drops a whole chord in one click");
        addAndMakeVisible (stampCombo);

        scaleButton.setToggleState (true, dontSendNotification);
        scaleButton.setTooltip ("Highlight notes in the song's key (set the key in the top bar)");
        scaleButton.onClick = [this] { repaint(); };
        addAndMakeVisible (scaleButton);

        keyBadge.setFont (theme::mono (11.5f));
        keyBadge.setColour (Label::textColourId, theme::good);
        addAndMakeVisible (keyBadge);

        ghostButton.setToggleState (true, dontSendNotification);
        ghostButton.setTooltip ("Show notes from other MIDI clips in the session faintly behind this clip");
        ghostButton.onClick = [this] { repaint(); };
        addAndMakeVisible (ghostButton);

        zoomHOut.onClick = [this] { pixelsPerBeat = jmax (24.0, pixelsPerBeat / 1.25); updateScrollBars(); repaint(); };
        zoomHIn.onClick  = [this] { pixelsPerBeat = jmin (420.0, pixelsPerBeat * 1.25); updateScrollBars(); repaint(); };
        zoomVOut.onClick = [this] { rowHeight = jmax (10.0, rowHeight - 2.0); updateScrollBars(); repaint(); };
        zoomVIn.onClick  = [this] { rowHeight = jmin (36.0, rowHeight + 2.0); updateScrollBars(); repaint(); };
        fitButton.setTooltip ("Center view on this clip's notes");
        fitButton.onClick = [this] { fitViewToNotes(); };
        for (auto* b : { &zoomHOut, &zoomHIn, &zoomVOut, &zoomVIn, &fitButton })
            addAndMakeVisible (b);

        // Row 2: Icon-only FL mouse tools grouped in a KORD-style rounded well
        using Icon = ToolIconButton::Icon;
        auto makeTool = [this] (std::unique_ptr<ToolIconButton>& dst, Icon ic, Tool tool, const char* tip)
        {
            dst = std::make_unique<ToolIconButton> (ic, tip);
            dst->onClick = [this, tool] { setTool (tool); };
            addAndMakeVisible (*dst);
        };
        makeTool (drawToolBtn,   Icon::draw,   Tool::draw,   "Draw (P): click to draw/stretch notes, drag to move, right-click to delete");
        makeTool (paintToolBtn,  Icon::paint,  Tool::paint,  "Paint brush (B): drag across grid cells to paint repeating notes");
        makeTool (eraseToolBtn,  Icon::erase,  Tool::erase,  "Delete (D): click or sweep across notes to erase");
        makeTool (muteToolBtn,   Icon::mute,   Tool::mute,   "Mute (T): click or sweep across notes to mute/unmute");
        makeTool (sliceToolBtn,  Icon::slice,  Tool::slice,  "Slice knife (C): drag across notes to split (hold Alt for free cut)");
        makeTool (selectToolBtn, Icon::select, Tool::select, "Select (E): drag a box to select multiple notes");
        makeTool (zoomToolBtn,   Icon::zoom,   Tool::zoom,   "Zoom (Z): drag a box to zoom in, right-click to reset zoom");
        makeTool (scrubToolBtn,  Icon::scrub,  Tool::scrub,  "Playback scrub (Y): drag across grid to audition chords live");

        // Icon-only FL transform tools grouped in a second KORD-style rounded well
        auto makeAction = [this] (std::unique_ptr<ToolIconButton>& dst, Icon ic, const char* tip, std::function<void()> fn)
        {
            dst = std::make_unique<ToolIconButton> (ic, tip);
            dst->onClick = std::move (fn);
            addAndMakeVisible (*dst);
        };
        makeAction (toolsMenuButton, Icon::wrench,   "Tools menu: Legato, Articulate, Strum, Flam, Arpeggiate, Chop, Flip, Humanize, Snap to Key", [this] { showToolsMenu(); });
        makeAction (quantizeButton,  Icon::quantize, "Quantize to snap grid (Q)", [this] { quantizeNotes(); });
        makeAction (legatoButton,    Icon::legato,   "Quick Legato: connect notes with zero gaps (Cmd+L)", [this] { quickLegato(); });
        makeAction (chopButton,      Icon::chop,     "Quick Chop: subdivide notes at the snap grid (Alt+U)", [this] { chopNotes (snapBeats() > 0.0 ? snapBeats() : 0.25); });
        makeAction (strumButton,     Icon::strum,    "Strum chords (Alt+S)", [this] { strumNotes (0.0625, false, 0.08f); });
        makeAction (arpButton,       Icon::arp,      "Arpeggiate chords upward (Alt+A)", [this] { arpeggiateNotes (ArpMode::up, snapBeats() > 0.0 ? snapBeats() : 0.25); });

        toolHint.setFont (theme::ui (11.5f));
        toolHint.setColour (Label::textColourId, theme::dim);
        toolHint.setJustificationType (Justification::centredRight);
        addAndMakeVisible (toolHint);

        ruler = std::make_unique<Ruler> (*this);
        keyboard = std::make_unique<Keyboard> (*this);
        grid = std::make_unique<Grid> (*this);
        velocityLane = std::make_unique<VelocityLane> (*this);
        addAndMakeVisible (*ruler);
        addAndMakeVisible (*keyboard);
        addAndMakeVisible (*grid);
        addAndMakeVisible (*velocityLane);

        hScroll.addListener (this);
        vScroll.addListener (this);
        addAndMakeVisible (hScroll);
        addAndMakeVisible (vScroll);

        updateToolButtons();
        ensureValidClip();
        refreshClipList();
        fitViewToNotes();

        ctx.session.addChangeListener (this);
        startTimerHz (30);
    }

    PianoRollView::~PianoRollView()
    {
        stopTimer();
        auditionAllOff();
        ctx.session.removeChangeListener (this);
    }

    void PianoRollView::setTool (Tool t)
    {
        activeTool = t;
        updateToolButtons();
        repaint();
    }

    void PianoRollView::updateToolButtons()
    {
        auto style = [this] (ToolIconButton* b, Tool t)
        {
            if (b != nullptr) b->setToggleState (activeTool == t, dontSendNotification);
        };
        style (drawToolBtn.get(), Tool::draw);
        style (paintToolBtn.get(), Tool::paint);
        style (eraseToolBtn.get(), Tool::erase);
        style (muteToolBtn.get(), Tool::mute);
        style (sliceToolBtn.get(), Tool::slice);
        style (selectToolBtn.get(), Tool::select);
        style (zoomToolBtn.get(), Tool::zoom);
        style (scrubToolBtn.get(), Tool::scrub);

        switch (activeTool)
        {
            case Tool::draw:   toolHint.setText ("Draw (P): click to draw, right-click to delete", dontSendNotification); break;
            case Tool::paint:  toolHint.setText ("Paint (B): drag across grid cells to paint", dontSendNotification); break;
            case Tool::erase:  toolHint.setText ("Delete (D): click or sweep across notes", dontSendNotification); break;
            case Tool::mute:   toolHint.setText ("Mute (T): click or sweep notes to mute/unmute", dontSendNotification); break;
            case Tool::slice:  toolHint.setText ("Slice (C): drag knife line across notes (Alt = free)", dontSendNotification); break;
            case Tool::select: toolHint.setText ("Select (E): drag box to select notes", dontSendNotification); break;
            case Tool::zoom:   toolHint.setText ("Zoom (Z): drag box to zoom in, right-click to reset", dontSendNotification); break;
            case Tool::scrub:  toolHint.setText ("Scrub (Y): drag across grid to audition chords", dontSendNotification); break;
        }
    }

    void PianoRollView::setClip (te::MidiClip* clip)
    {
        clipId = clip != nullptr ? clip->itemID : te::EditItemID {};
        clearSelection();
        if (clip != nullptr)
            if (auto* t = clip->getAudioTrack())
                ctx.session.ensureTrackSynth (*t);
        refreshClipList();
        fitViewToNotes();
        repaint();
    }

    te::MidiClip* PianoRollView::getClip() const
    {
        if (! clipId.isValid()) return nullptr;
        for (auto* c : ctx.session.getAllMidiClips())
            if (c != nullptr && c->itemID == clipId)
                return c;
        return nullptr;
    }

    void PianoRollView::ensureValidClip()
    {
        if (getClip() != nullptr)
        {
            if (auto* t = getClip()->getAudioTrack())
                ctx.session.ensureTrackSynth (*t);
            return;
        }
        auto all = ctx.session.getAllMidiClips();
        if (! all.isEmpty())
        {
            clipId = all.getFirst()->itemID;
            if (auto* t = all.getFirst()->getAudioTrack())
                ctx.session.ensureTrackSynth (*t);
            return;
        }
        createNewClip();
    }

    void PianoRollView::createNewClip()
    {
        te::AudioTrack* target = nullptr;
        if (auto* sel = dynamic_cast<te::AudioTrack*> (ctx.session.getSelected());
            sel != nullptr && ! ctx.session.isRecTrack (*sel) && ! ctx.session.isReturn (*sel))
        {
            bool hasAudio = false;
            for (auto* c : sel->getClips())
                if (dynamic_cast<te::WaveAudioClip*> (c) != nullptr) hasAudio = true;
            if (! hasAudio) target = sel;
        }
        if (target == nullptr)
        {
            int idx = 1;
            for (auto* t : ctx.session.getTracks())
                if (t->getName().startsWithIgnoreCase ("Keys")) ++idx;
            target = ctx.session.addTrack (idx == 1 ? "Keys" : "Keys " + String (idx));
            if (target != nullptr) target->setColour (theme::trackPalette()[theme::colours::indigo]);
        }
        if (target == nullptr) return;

        auto& transport = ctx.session.getEdit().getTransport();
        const double barSec = 4.0 * 60.0 / jmax (20.0, ctx.session.getBpm());
        const double startSec = std::floor (transport.getPosition().inSeconds() / barSec) * barSec;
        if (auto clip = ctx.session.addMidiClip (*target, startSec, barSec * 4.0))
        {
            clipId = clip->itemID;
            clearSelection();
            refreshClipList();
            fitViewToNotes();
            ctx.showMessage ("Created MIDI clip on " + target->getName() + " (KRD - Synth ready).");
            repaint();
        }
    }

    void PianoRollView::refreshSynthButton()
    {
        auto* clip = getClip();
        auto* track = clip != nullptr ? clip->getAudioTrack() : nullptr;
        if (track == nullptr)
        {
            synthButton.setButtonText ("No Synth");
            return;
        }

        auto* synth = ctx.session.findTrackSynth (*track);
        if (synth == nullptr)
        {
            synthButton.setButtonText ("+ Add Synth");
            return;
        }

        if (auto* ext = dynamic_cast<te::ExternalPlugin*> (synth))
        {
            if (auto* kp = dynamic_cast<kord::KordProcessor*> (ext->getAudioPluginInstance()))
            {
                if (kp->pluginId == "synth")
                {
                    static const char* modeNames[6] = { "Grand", "E-Piano", "Synth", "Pad", "Pluck", "808" };
                    const int m = jlimit (0, 5, roundToInt (kp->value ("mode")));
                    synthButton.setButtonText ("KRD Synth: " + String (modeNames[m]));
                    return;
                }
            }
        }
        synthButton.setButtonText (synth->getName());
    }

    void PianoRollView::openTrackSynth()
    {
        auto* clip = getClip();
        if (clip == nullptr) return;
        auto* track = clip->getAudioTrack();
        if (track == nullptr) return;

        auto synth = ctx.session.ensureTrackSynth (*track);
        if (synth == nullptr) return;

        // If the track still only has the legacy headless preview synth, upgrade it to KRD - Synth so the user gets a full UI.
        if (dynamic_cast<PianoSynthPlugin*> (synth.get()) != nullptr)
        {
            for (auto& info : kord::allPlugins())
            {
                if (info.id == "synth")
                {
                    String err;
                    if (auto upgraded = ctx.session.setTrackSynth (*track, kord::describe (info), err))
                        synth = upgraded;
                    break;
                }
            }
        }

        refreshSynthButton();
        synth->showWindowExplicitly();
    }

    void PianoRollView::showSynthMenu()
    {
        auto* clip = getClip();
        if (clip == nullptr) return;
        auto* track = clip->getAudioTrack();
        if (track == nullptr) return;

        auto synth = ctx.session.ensureTrackSynth (*track);
        kord::KordProcessor* kordSynth = nullptr;
        if (auto* ext = dynamic_cast<te::ExternalPlugin*> (synth.get()))
            if (auto* kp = dynamic_cast<kord::KordProcessor*> (ext->getAudioPluginInstance()))
                if (kp->pluginId == "synth")
                    kordSynth = kp;

        PopupMenu m;
        if (synth != nullptr)
        {
            m.addItem (1, "Open " + synth->getName() + " window");
            m.addSeparator();
        }

        if (kordSynth != nullptr)
        {
            m.addSectionHeader ("KRD - Synth Mode");
            static const char* modeNames[6] = { "Grand Piano", "Electric Piano", "Analog Synth", "Ensemble Pad", "FM Pluck", "808 Bass" };
            const int curMode = jlimit (0, 5, roundToInt (kordSynth->value ("mode")));
            for (int i = 0; i < 6; ++i)
                m.addItem (10 + i, modeNames[i], true, i == curMode);

            auto factory = kordSynth->factoryPresets();
            for (auto& e : kord::presets::library (kordSynth->pluginId))
            {
                bool dup = false;
                for (auto& f : factory) dup = dup || f.first == e.name;
                if (! dup)
                    factory.add ({ e.name, [spec = e.spec] (kord::KordProcessor& p) { kord::presets::apply (p, spec); } });
            }
            if (! factory.isEmpty())
            {
                PopupMenu presetsMenu;
                StringArray groups;
                for (auto& f : factory)
                    if (f.first.contains (": ")) groups.addIfNotAlreadyThere (f.first.upToFirstOccurrenceOf (": ", false, false));
                for (auto& g : groups)
                {
                    PopupMenu sub;
                    for (int i = 0; i < factory.size(); ++i)
                        if (factory[i].first.upToFirstOccurrenceOf (": ", false, false) == g && factory[i].first.contains (": "))
                            sub.addItem (100 + i, factory[i].first.fromFirstOccurrenceOf (": ", false, false));
                    presetsMenu.addSubMenu (g, sub);
                }
                m.addSeparator();
                m.addSubMenu ("Presets", presetsMenu);
            }

            m.addSeparator();
            m.addItem (2, "Switch instrument plugin...");

            m.showMenuAsync (PopupMenu::Options().withTargetComponent (&synthMenuButton),
                             [this, factory, safe = SafePointer<PianoRollView> (this)] (int r)
            {
                if (safe == nullptr || r == 0) return;
                if (r == 1) { safe->openTrackSynth(); return; }
                if (r == 2)
                {
                    showPluginPicker (ctx, synthButton, [this, safe] (const PluginDescription& d)
                    {
                        if (safe == nullptr) return;
                        if (auto* cl = safe->getClip())
                            if (auto* t = cl->getAudioTrack())
                            {
                                String err;
                                auto p = ctx.session.setTrackSynth (*t, d, err);
                                if (err.isNotEmpty()) ctx.showMessage (err);
                                else if (p != nullptr)
                                {
                                    safe->refreshSynthButton();
                                    ctx.showMessage ("Loaded " + d.name + " on " + t->getName() + ".");
                                    p->showWindowExplicitly();
                                }
                            }
                    }, PluginPickerFilter::instrumentsOnly);
                    return;
                }

                auto* cl = safe->getClip();
                auto* t = cl != nullptr ? cl->getAudioTrack() : nullptr;
                auto* s = t != nullptr ? ctx.session.findTrackSynth (*t) : nullptr;
                auto* ext = dynamic_cast<te::ExternalPlugin*> (s);
                auto* kp = ext != nullptr ? dynamic_cast<kord::KordProcessor*> (ext->getAudioPluginInstance()) : nullptr;
                if (kp == nullptr || kp->pluginId != "synth") return;

                if (r >= 10 && r < 16)
                {
                    if (auto* p = kp->param ("mode"))
                    {
                        p->beginChangeGesture();
                        p->setValueNotifyingHost (p->convertTo0to1 ((float) (r - 10)));
                        p->endChangeGesture();
                    }
                    safe->refreshSynthButton();
                }
                else if (r >= 100 && r < 100 + factory.size())
                {
                    kord::presets::resetToDefaults (*kp);
                    factory[r - 100].second (*kp);
                    safe->refreshSynthButton();
                    ctx.showMessage ("Loaded preset: " + factory[r - 100].first);
                }
            });
            return;
        }

        m.addItem (3, "Use KRD - Synth (built-in)");
        m.addItem (2, "Switch instrument plugin...");
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&synthMenuButton),
                         [this, safe = SafePointer<PianoRollView> (this)] (int r)
        {
            if (safe == nullptr || r == 0) return;
            if (r == 1) { safe->openTrackSynth(); return; }
            if (r == 3)
            {
                if (auto* cl = safe->getClip())
                    if (auto* t = cl->getAudioTrack())
                        for (auto& info : kord::allPlugins())
                            if (info.id == "synth")
                            {
                                String err;
                                if (auto p = ctx.session.setTrackSynth (*t, kord::describe (info), err))
                                {
                                    safe->refreshSynthButton();
                                    p->showWindowExplicitly();
                                }
                                break;
                            }
                return;
            }
            if (r == 2)
            {
                showPluginPicker (ctx, synthButton, [this, safe] (const PluginDescription& d)
                {
                    if (safe == nullptr) return;
                    if (auto* cl = safe->getClip())
                        if (auto* t = cl->getAudioTrack())
                        {
                            String err;
                            auto p = ctx.session.setTrackSynth (*t, d, err);
                            if (err.isNotEmpty()) ctx.showMessage (err);
                            else if (p != nullptr)
                            {
                                safe->refreshSynthButton();
                                ctx.showMessage ("Loaded " + d.name + " on " + t->getName() + ".");
                                p->showWindowExplicitly();
                            }
                        }
                }, PluginPickerFilter::instrumentsOnly);
            }
        });
    }

    void PianoRollView::refreshClipList()
    {
        listedClipIds.clear();
        clipCombo.clear (dontSendNotification);
        auto all = ctx.session.getAllMidiClips();
        int selectedIdx = -1;
        for (int i = 0; i < all.size(); ++i)
        {
            auto* c = all[i];
            listedClipIds.add (c->itemID);
            auto trackName = c->getAudioTrack() != nullptr ? c->getAudioTrack()->getName() : String ("Track");
            clipCombo.addItem (trackName + "  —  " + c->getName(), i + 1);
            if (c->itemID == clipId) selectedIdx = i;
        }
        if (selectedIdx >= 0)
            clipCombo.setSelectedItemIndex (selectedIdx, dontSendNotification);
        else if (! listedClipIds.isEmpty())
        {
            clipId = listedClipIds[0];
            clipCombo.setSelectedItemIndex (0, dontSendNotification);
        }

        auto keyName = ctx.session.getKeyName();
        keyBadge.setText (keyName.isNotEmpty() ? keyName : "No key", dontSendNotification);
        keyBadge.setColour (Label::textColourId, keyName.isNotEmpty() ? theme::good : theme::dim);
        refreshSynthButton();
    }

    void PianoRollView::showToolsMenu()
    {
        PopupMenu m;
        m.addSectionHeader ("Timing & Length");
        m.addItem (1, "Quantize to snap grid (Q)");
        m.addItem (2, "Quick Legato — connect notes (Cmd+L)");

        PopupMenu art;
        art.addItem (10, "Staccato (50% length)");
        art.addItem (11, "Tight (75% length)");
        art.addItem (12, "Full (98% length)");
        art.addSeparator();
        art.addItem (13, "Half Speed (2x slower)");
        art.addItem (14, "Double Speed (2x faster)");
        m.addSubMenu ("Articulate / Speed", art);

        m.addSeparator();
        m.addSectionHeader ("FL Generators & Transforms");

        PopupMenu strumMenu;
        strumMenu.addItem (20, "Up-strum — Tight (1/64)");
        strumMenu.addItem (21, "Up-strum — Medium (1/32)");
        strumMenu.addItem (22, "Up-strum — Loose (1/16)");
        strumMenu.addSeparator();
        strumMenu.addItem (23, "Down-strum — Tight (1/64)");
        strumMenu.addItem (24, "Down-strum — Medium (1/32)");
        m.addSubMenu ("Strum chords (Alt+S)", strumMenu);

        m.addItem (30, "Flam — add grace notes (Alt+F)");

        PopupMenu arpMenu;
        arpMenu.addItem (40, "Up (1/8)");
        arpMenu.addItem (41, "Up (1/16)");
        arpMenu.addItem (42, "Down (1/8)");
        arpMenu.addItem (43, "Down (1/16)");
        arpMenu.addItem (44, "Up & Down (1/8)");
        arpMenu.addItem (45, "Up & Down (1/16)");
        m.addSubMenu ("Arpeggiate chords (Alt+A)", arpMenu);

        PopupMenu chopMenu;
        chopMenu.addItem (50, "Chop 1/8");
        chopMenu.addItem (51, "Chop 1/16 (rolls)");
        chopMenu.addItem (52, "Chop 1/32 (fast rolls)");
        chopMenu.addItem (53, "Chop 1/16T (triplet rolls)");
        m.addSubMenu ("Chop notes (Alt+U)", chopMenu);

        PopupMenu flipMenu;
        flipMenu.addItem (60, "Flip Vertically (invert melody)");
        flipMenu.addItem (61, "Flip Horizontally (reverse in time)");
        flipMenu.addItem (62, "Flip Both");
        m.addSubMenu ("Flip (Alt+Y)", flipMenu);

        PopupMenu humMenu;
        humMenu.addItem (70, "Humanize — Subtle (velocity + micro-timing)");
        humMenu.addItem (71, "Humanize — Medium");
        humMenu.addItem (72, "Randomize Velocity only");
        m.addSubMenu ("Humanize / Randomize (Alt+R)", humMenu);

        m.addSeparator();
        m.addItem (80, "Snap notes to song key (" + (ctx.session.getKeyName().isNotEmpty() ? ctx.session.getKeyName() : String ("set key in top bar")) + ")",
                   ctx.session.getKeyRoot() >= 0);

        m.showMenuAsync (PopupMenu::Options().withTargetComponent (toolsMenuButton.get()), [safe = Component::SafePointer<PianoRollView> (this)] (int r)
        {
            if (safe == nullptr || r == 0) return;
            switch (r)
            {
                case 1:  safe->quantizeNotes(); break;
                case 2:  safe->quickLegato(); break;
                case 10: safe->articulateNotes (0.50, false); break;
                case 11: safe->articulateNotes (0.75, false); break;
                case 12: safe->articulateNotes (0.98, false); break;
                case 13: safe->articulateNotes (2.0, true); break;
                case 14: safe->articulateNotes (0.5, true); break;
                case 20: safe->strumNotes (0.0625, false, 0.08f); break;
                case 21: safe->strumNotes (0.125,  false, 0.10f); break;
                case 22: safe->strumNotes (0.25,   false, 0.12f); break;
                case 23: safe->strumNotes (0.0625, true,  0.08f); break;
                case 24: safe->strumNotes (0.125,  true,  0.10f); break;
                case 30: safe->flamNotes (0.125, 0.65f); break;
                case 40: safe->arpeggiateNotes (ArpMode::up, 0.5); break;
                case 41: safe->arpeggiateNotes (ArpMode::up, 0.25); break;
                case 42: safe->arpeggiateNotes (ArpMode::down, 0.5); break;
                case 43: safe->arpeggiateNotes (ArpMode::down, 0.25); break;
                case 44: safe->arpeggiateNotes (ArpMode::upDown, 0.5); break;
                case 45: safe->arpeggiateNotes (ArpMode::upDown, 0.25); break;
                case 50: safe->chopNotes (0.5); break;
                case 51: safe->chopNotes (0.25); break;
                case 52: safe->chopNotes (0.125); break;
                case 53: safe->chopNotes (1.0 / 6.0); break;
                case 60: safe->flipNotes (false, true); break;
                case 61: safe->flipNotes (true, false); break;
                case 62: safe->flipNotes (true, true); break;
                case 70: safe->humanizeNotes (10, 0.025); break;
                case 71: safe->humanizeNotes (20, 0.055); break;
                case 72: safe->humanizeNotes (16, 0.0); break;
                case 80: safe->snapNotesToScale(); break;
                default: break;
            }
        });
    }

    void PianoRollView::paint (Graphics& g)
    {
        g.fillAll (theme::bg);

        // Row 1 & Row 2 header background
        g.setColour (theme::panel);
        g.fillRect (0, 0, getWidth(), barHeight);
        g.setColour (theme::line.withAlpha (0.55f));
        g.drawHorizontalLine (topBarHeight - 1, 0.0f, (float) getWidth());
        g.setColour (theme::line);
        g.drawHorizontalLine (barHeight - 1, 0.0f, (float) getWidth());

        // KORD-style rounded wells behind each icon tool group (like VIEWS, without caption text)
        for (auto well : { mouseToolsWell, transformToolsWell })
        {
            if (well.isEmpty()) continue;
            auto a = well.toFloat();
            g.setColour (theme::bg.withAlpha (0.45f));
            g.fillRoundedRectangle (a, 8.0f);
            g.setColour (theme::line.withAlpha (0.7f));
            g.drawRoundedRectangle (a.reduced (0.5f), 8.0f, 1.0f);
        }

        // Top-left corner above keyboard (aligned with ruler)
        g.setColour (theme::panel);
        g.fillRect (0, barHeight, keyboardWidth, rulerHeight);
        g.setColour (theme::line);
        g.drawHorizontalLine (barHeight + rulerHeight - 1, 0.0f, (float) keyboardWidth);
        g.drawVerticalLine (keyboardWidth - 1, (float) barHeight, (float) (barHeight + rulerHeight));
        g.setColour (theme::dim);
        g.setFont (theme::ui (10.0f, true));
        g.drawText ("KEYS", 0, barHeight, keyboardWidth, rulerHeight, Justification::centred);

        // Bottom-left corner beside velocity lane
        const int velY = getHeight() - velocityHeight - scrollThickness;
        g.setColour (theme::panel);
        g.fillRect (0, velY, keyboardWidth, velocityHeight);
        g.setColour (theme::line);
        g.drawHorizontalLine (velY, 0.0f, (float) keyboardWidth);
        g.drawVerticalLine (keyboardWidth - 1, (float) velY, (float) (velY + velocityHeight));
        g.setColour (theme::dim);
        g.setFont (theme::ui (10.0f, true));
        g.drawText ("VELOCITY", 0, velY, keyboardWidth, velocityHeight, Justification::centred);
    }

    void PianoRollView::resized()
    {
        // Row 1: Clip, Synth, Snap, Stamp, Scale/Ghosts, Zoom
        auto row1 = getLocalBounds().removeFromTop (topBarHeight).reduced (8, 5);
        clipCombo.setBounds (row1.removeFromLeft (185));
        row1.removeFromLeft (4);
        newClipButton.setBounds (row1.removeFromLeft (54));
        row1.removeFromLeft (8);
        synthButton.setBounds (row1.removeFromLeft (134));
        row1.removeFromLeft (1);
        synthMenuButton.setBounds (row1.removeFromLeft (24));
        row1.removeFromLeft (8);
        snapCombo.setBounds (row1.removeFromLeft (84));
        row1.removeFromLeft (6);
        stampCombo.setBounds (row1.removeFromLeft (102));
        row1.removeFromLeft (8);
        scaleButton.setBounds (row1.removeFromLeft (58));
        keyBadge.setBounds (row1.removeFromLeft (64));
        row1.removeFromLeft (4);
        ghostButton.setBounds (row1.removeFromLeft (68));

        fitButton.setBounds (row1.removeFromRight (38));
        row1.removeFromRight (4);
        zoomVIn.setBounds (row1.removeFromRight (30));
        row1.removeFromRight (2);
        zoomVOut.setBounds (row1.removeFromRight (30));
        row1.removeFromRight (6);
        zoomHIn.setBounds (row1.removeFromRight (30));
        row1.removeFromRight (2);
        zoomHOut.setBounds (row1.removeFromRight (30));

        // Row 2: Icon-only FL tools in rounded KORD-style wells + subtle hint on the right
        auto row2 = getLocalBounds().withTrimmedTop (topBarHeight).removeFromTop (toolBarHeight).reduced (8, 4);
        constexpr int iconW = 30, wellPad = 4;

        ToolIconButton* mouseTools[] = { drawToolBtn.get(), paintToolBtn.get(), eraseToolBtn.get(), muteToolBtn.get(),
                                         sliceToolBtn.get(), selectToolBtn.get(), zoomToolBtn.get(), scrubToolBtn.get() };
        mouseToolsWell = row2.removeFromLeft (8 * iconW + wellPad * 2);
        auto mt = mouseToolsWell.reduced (wellPad, 2);
        for (auto* b : mouseTools)
            if (b != nullptr) b->setBounds (mt.removeFromLeft (iconW));

        row2.removeFromLeft (10);

        ToolIconButton* transformTools[] = { toolsMenuButton.get(), quantizeButton.get(), legatoButton.get(),
                                             chopButton.get(), strumButton.get(), arpButton.get() };
        transformToolsWell = row2.removeFromLeft (6 * iconW + wellPad * 2);
        auto tt = transformToolsWell.reduced (wellPad, 2);
        for (auto* b : transformTools)
            if (b != nullptr) b->setBounds (tt.removeFromLeft (iconW));

        row2.removeFromLeft (10);
        toolHint.setBounds (row2);

        auto body = getLocalBounds().withTrimmedTop (barHeight);
        auto hBar = body.removeFromBottom (scrollThickness);
        auto velRow = body.removeFromBottom (velocityHeight);
        auto vBar = body.removeFromRight (scrollThickness);

        auto rulerRow = body.removeFromTop (rulerHeight);
        ruler->setBounds (rulerRow.withTrimmedLeft (keyboardWidth));
        keyboard->setBounds (body.removeFromLeft (keyboardWidth));
        grid->setBounds (body);

        velocityLane->setBounds (velRow.withTrimmedLeft (keyboardWidth).withTrimmedRight (scrollThickness));
        hScroll.setBounds (hBar.withTrimmedLeft (keyboardWidth).withTrimmedRight (scrollThickness));
        vScroll.setBounds (vBar.withTrimmedTop (rulerHeight));

        updateScrollBars();
    }

    void PianoRollView::updateScrollBars()
    {
        const double totalBeats = jmax (16.0, clipLengthBeats() + 8.0);
        const double visibleBeats = jmax (1.0, (double) grid->getWidth() / pixelsPerBeat);
        scrollBeat = jlimit (0.0, jmax (0.0, totalBeats - visibleBeats), scrollBeat);
        hScroll.setRangeLimits (0.0, totalBeats, dontSendNotification);
        hScroll.setCurrentRange (scrollBeat, visibleBeats, dontSendNotification);

        const double totalY = numPitches * rowHeight;
        const double visibleY = jmax (1.0, (double) grid->getHeight());
        scrollY = jlimit (0.0, jmax (0.0, totalY - visibleY), scrollY);
        vScroll.setRangeLimits (0.0, totalY, dontSendNotification);
        vScroll.setCurrentRange (scrollY, visibleY, dontSendNotification);
    }

    void PianoRollView::scrollBarMoved (ScrollBar* sb, double newStart)
    {
        if (sb == &hScroll) scrollBeat = jmax (0.0, newStart);
        else if (sb == &vScroll) scrollY = jmax (0.0, newStart);
        repaint();
    }

    void PianoRollView::changeListenerCallback (ChangeBroadcaster*)
    {
        refreshClipList();
        updateScrollBars();
        repaint();
    }

    void PianoRollView::timerCallback()
    {
        refreshSynthButton();
        if (ctx.session.getEdit().getTransport().isPlaying())
        {
            ruler->repaint();
            keyboard->repaint();
            grid->repaint();
        }
    }

    double PianoRollView::snapBeats() const
    {
        switch (snapCombo.getSelectedId())
        {
            case 1: return 4.0;
            case 2: return 2.0;
            case 3: return 1.0;
            case 4: return 0.5;
            case 5: return 0.25;
            case 6: return 0.125;
            case 7: return 1.0 / 3.0;
            case 8: return 1.0 / 6.0;
            default: return 0.0;
        }
    }

    double PianoRollView::snappedBeat (double beat, bool bypassSnap) const
    {
        const double step = snapBeats();
        if (bypassSnap || step <= 0.0) return beat;
        return std::round (beat / step) * step;
    }

    bool PianoRollView::isNoteInScale (int midiNote) const
    {
        const int root = ctx.session.getKeyRoot();
        if (root < 0) return false;
        const int semi = (((midiNote - root) % 12) + 12) % 12;
        if (ctx.session.isMinorKey())
            return semi == 0 || semi == 2 || semi == 3 || semi == 5 || semi == 7 || semi == 8 || semi == 10;
        return semi == 0 || semi == 2 || semi == 4 || semi == 5 || semi == 7 || semi == 9 || semi == 11;
    }

    bool PianoRollView::isScaleRoot (int midiNote) const
    {
        const int root = ctx.session.getKeyRoot();
        return root >= 0 && ((((midiNote - root) % 12) + 12) % 12) == 0;
    }

    int PianoRollView::nearestScalePitch (int midiNote) const
    {
        if (ctx.session.getKeyRoot() < 0 || isNoteInScale (midiNote))
            return midiNote;
        for (int d = 1; d <= 6; ++d)
        {
            if (midiNote - d >= minPitch && isNoteInScale (midiNote - d)) return midiNote - d;
            if (midiNote + d <= maxPitch && isNoteInScale (midiNote + d)) return midiNote + d;
        }
        return midiNote;
    }

    Array<int> PianoRollView::stampIntervals() const
    {
        switch (stampCombo.getSelectedId())
        {
            case 2:  return { 0, 4, 7 };         // Major
            case 3:  return { 0, 3, 7 };         // Minor
            case 4:  return { 0, 4, 7, 11 };     // Maj7
            case 5:  return { 0, 3, 7, 10 };     // Min7
            case 6:  return { 0, 4, 7, 10 };     // Dom7
            case 7:  return { 0, 2, 7 };         // Sus2
            case 8:  return { 0, 5, 7 };         // Sus4
            case 9:  return { 0, 7 };            // Power 5th
            case 10: return { 0, 12 };           // Octave
            default: return { 0 };               // Single note
        }
    }

    Array<te::MidiNote*> PianoRollView::targetNotes (te::MidiClip& clip) const
    {
        Array<te::MidiNote*> out;
        const bool onlySelected = ! selectedNoteStates.isEmpty();
        for (auto* n : clip.getSequence().getNotes())
            if (! onlySelected || isNoteSelected (n))
                out.add (n);
        return out;
    }

    void PianoRollView::auditionNoteOn (int midiNote, float velocity)
    {
        auto* clip = getClip();
        if (clip == nullptr) return;
        auto* track = clip->getAudioTrack();
        if (track == nullptr) return;

        auto& dm = ctx.engine.getDeviceManager();
        if (dm.deviceManager.getCurrentAudioDevice() != nullptr)
            ctx.session.getEdit().getTransport().ensureContextAllocated();

        auto synth = ctx.session.ensureTrackSynth (*track);
        if (synth == nullptr) return;

        if (auto* ext = dynamic_cast<te::ExternalPlugin*> (synth.get()))
        {
            if (auto* kp = dynamic_cast<kord::KordProcessor*> (ext->getAudioPluginInstance()))
            {
                kp->auditionNoteOn (midiNote, velocity);
                auditioningPitch = midiNote;
                return;
            }
            track->injectLiveMidiMessage (MidiMessage::noteOn (1, jlimit (0, 127, midiNote), jlimit (0.05f, 1.0f, velocity)), {});
            auditioningPitch = midiNote;
            return;
        }
        if (auto* preview = dynamic_cast<PianoSynthPlugin*> (synth.get()))
        {
            preview->auditionNoteOn (midiNote, velocity);
            auditioningPitch = midiNote;
        }
    }

    void PianoRollView::auditionNoteOff (int midiNote)
    {
        if (auto* clip = getClip())
            if (auto* track = clip->getAudioTrack())
                if (auto* synth = ctx.session.findTrackSynth (*track))
                {
                    if (auto* ext = dynamic_cast<te::ExternalPlugin*> (synth))
                    {
                        if (auto* kp = dynamic_cast<kord::KordProcessor*> (ext->getAudioPluginInstance()))
                            kp->auditionNoteOff (midiNote);
                        else
                            track->injectLiveMidiMessage (MidiMessage::noteOff (1, jlimit (0, 127, midiNote)), {});
                    }
                    else if (auto* preview = dynamic_cast<PianoSynthPlugin*> (synth))
                    {
                        preview->auditionNoteOff (midiNote);
                    }
                }
        if (auditioningPitch == midiNote) auditioningPitch = -1;
    }

    void PianoRollView::auditionAllOff()
    {
        if (auto* clip = getClip())
            if (auto* track = clip->getAudioTrack())
                if (auto* synth = ctx.session.findTrackSynth (*track))
                {
                    if (auto* ext = dynamic_cast<te::ExternalPlugin*> (synth))
                    {
                        if (auto* kp = dynamic_cast<kord::KordProcessor*> (ext->getAudioPluginInstance()))
                            kp->auditionAllOff();
                        else
                            track->injectLiveMidiMessage (MidiMessage::allNotesOff (1), {});
                    }
                    else if (auto* preview = dynamic_cast<PianoSynthPlugin*> (synth))
                    {
                        preview->auditionAllOff();
                    }
                }
        auditioningPitch = -1;
    }

    float PianoRollView::beatToX (double beat) const   { return (float) ((beat - scrollBeat) * pixelsPerBeat); }
    double PianoRollView::xToBeat (float x) const      { return scrollBeat + (double) x / pixelsPerBeat; }
    float PianoRollView::pitchToY (int pitch) const    { return (float) ((double) (maxPitch - pitch) * rowHeight - scrollY); }
    int PianoRollView::yToPitch (float y) const        { return jlimit (minPitch, maxPitch, maxPitch - (int) std::floor (((double) y + scrollY) / rowHeight)); }

    double PianoRollView::clipLengthBeats() const
    {
        auto* clip = getClip();
        if (clip == nullptr) return 16.0;
        auto& ts = ctx.session.getEdit().tempoSequence;
        auto pos = clip->getPosition();
        return jmax (1.0, ts.toBeats (pos.getEnd()).inBeats() - ts.toBeats (pos.getStart()).inBeats());
    }

    double PianoRollView::clipStartBeatInEdit() const
    {
        auto* clip = getClip();
        if (clip == nullptr) return 0.0;
        return ctx.session.getEdit().tempoSequence.toBeats (clip->getPosition().getStart()).inBeats();
    }

    void PianoRollView::ensureClipCoversBeat (double endBeat)
    {
        auto* clip = getClip();
        if (clip == nullptr) return;
        const double curLen = clipLengthBeats();
        if (endBeat <= curLen) return;

        const double newLenBeats = std::ceil (endBeat / 4.0) * 4.0;
        auto& ts = ctx.session.getEdit().tempoSequence;
        auto startBeat = ts.toBeats (clip->getPosition().getStart());
        auto newEnd = ts.toTime (te::BeatPosition::fromBeats (startBeat.inBeats() + newLenBeats));
        clip->setEnd (newEnd, true);
        updateScrollBars();
    }

    bool PianoRollView::isNoteSelected (const te::MidiNote* n) const
    {
        return n != nullptr && selectedNoteStates.contains (n->state);
    }

    void PianoRollView::selectOnly (te::MidiNote* n)
    {
        selectedNoteStates.clear();
        if (n != nullptr) selectedNoteStates.add (n->state);
    }

    void PianoRollView::toggleSelect (te::MidiNote* n)
    {
        if (n == nullptr) return;
        if (selectedNoteStates.contains (n->state)) selectedNoteStates.removeAllInstancesOf (n->state);
        else selectedNoteStates.add (n->state);
    }

    void PianoRollView::clearSelection() { selectedNoteStates.clear(); }

    void PianoRollView::selectAll()
    {
        selectedNoteStates.clear();
        if (auto* clip = getClip())
            for (auto* n : clip->getSequence().getNotes())
                selectedNoteStates.add (n->state);
        repaint();
    }

    void PianoRollView::deleteSelected()
    {
        auto* clip = getClip();
        if (clip == nullptr || selectedNoteStates.isEmpty()) return;
        ctx.session.beginAction ("Delete notes");
        auto& um = ctx.session.getEdit().getUndoManager();
        Array<te::MidiNote*> toRemove;
        for (auto* n : clip->getSequence().getNotes())
            if (isNoteSelected (n)) toRemove.add (n);
        for (auto* n : toRemove)
            clip->getSequence().removeNote (*n, &um);
        clearSelection();
        ctx.session.notifyChanged();
        repaint();
    }

    void PianoRollView::copySelected()
    {
        auto* clip = getClip();
        if (clip == nullptr || selectedNoteStates.isEmpty()) return;
        noteClipboard.clear();
        double minBeat = 1.0e9;
        for (auto* n : clip->getSequence().getNotes())
            if (isNoteSelected (n)) minBeat = jmin (minBeat, n->getStartBeat().inBeats());
        for (auto* n : clip->getSequence().getNotes())
            if (isNoteSelected (n))
                noteClipboard.push_back ({ n->getNoteNumber(), n->getVelocity(), n->getStartBeat().inBeats() - minBeat, n->getLengthBeats().inBeats() });
        ctx.showMessage ("Copied " + String ((int) noteClipboard.size()) + " note" + (noteClipboard.size() == 1 ? "" : "s") + ".");
    }

    void PianoRollView::pasteNotes()
    {
        auto* clip = getClip();
        if (clip == nullptr || noteClipboard.empty()) return;
        auto& ts = ctx.session.getEdit().tempoSequence;
        const double playBeat = ts.toBeats (ctx.session.getEdit().getTransport().getPosition()).inBeats() - clipStartBeatInEdit();
        const double pasteAt = jmax (0.0, snappedBeat (playBeat, false));

        ctx.session.beginAction ("Paste notes");
        auto& um = ctx.session.getEdit().getUndoManager();
        clearSelection();
        double maxEnd = 0.0;
        for (auto& cn : noteClipboard)
        {
            if (auto* created = clip->getSequence().addNote (cn.pitch,
                                                             te::BeatPosition::fromBeats (pasteAt + cn.relBeat),
                                                             te::BeatDuration::fromBeats (cn.length),
                                                             cn.velocity, 0, &um))
                selectedNoteStates.add (created->state);
            maxEnd = jmax (maxEnd, pasteAt + cn.relBeat + cn.length);
        }
        ensureClipCoversBeat (maxEnd);
        ctx.session.notifyChanged();
        repaint();
    }

    void PianoRollView::duplicateSelected()
    {
        auto* clip = getClip();
        if (clip == nullptr || selectedNoteStates.isEmpty()) return;
        double minBeat = 1.0e9, maxBeat = 0.0;
        std::vector<ClipboardNote> items;
        for (auto* n : clip->getSequence().getNotes())
            if (isNoteSelected (n))
            {
                minBeat = jmin (minBeat, n->getStartBeat().inBeats());
                maxBeat = jmax (maxBeat, n->getEndBeat().inBeats());
                items.push_back ({ n->getNoteNumber(), n->getVelocity(), n->getStartBeat().inBeats(), n->getLengthBeats().inBeats() });
            }
        if (items.empty()) return;
        const double span = jmax (snapBeats() > 0.0 ? snapBeats() : 0.5, maxBeat - minBeat);

        ctx.session.beginAction ("Duplicate notes");
        auto& um = ctx.session.getEdit().getUndoManager();
        clearSelection();
        double maxEnd = 0.0;
        for (auto& it : items)
        {
            if (auto* created = clip->getSequence().addNote (it.pitch,
                                                             te::BeatPosition::fromBeats (it.relBeat + span),
                                                             te::BeatDuration::fromBeats (it.length),
                                                             it.velocity, 0, &um))
                selectedNoteStates.add (created->state);
            maxEnd = jmax (maxEnd, it.relBeat + span + it.length);
        }
        ensureClipCoversBeat (maxEnd);
        ctx.session.notifyChanged();
        repaint();
    }

    //==========================================================================
    // FL Studio Piano Roll Tools implementations
    //==========================================================================
    void PianoRollView::quantizeNotes()
    {
        auto* clip = getClip();
        if (clip == nullptr) return;
        auto notes = targetNotes (*clip);
        if (notes.isEmpty()) return;
        const double step = snapBeats() > 0.0 ? snapBeats() : 0.25;

        ctx.session.beginAction ("Quantize notes");
        auto& um = ctx.session.getEdit().getUndoManager();
        for (auto* n : notes)
        {
            const double newStart = jmax (0.0, std::round (n->getStartBeat().inBeats() / step) * step);
            n->setStartAndLength (te::BeatPosition::fromBeats (newStart), n->getLengthBeats(), &um);
        }
        ctx.session.notifyChanged();
        ctx.showMessage ("Quantized " + String (notes.size()) + " note" + (notes.size() == 1 ? "" : "s") + ".");
        repaint();
    }

    void PianoRollView::quickLegato()
    {
        auto* clip = getClip();
        if (clip == nullptr) return;
        auto notes = targetNotes (*clip);
        if (notes.size() < 2) return;

        std::vector<te::MidiNote*> sorted (notes.begin(), notes.end());
        std::sort (sorted.begin(), sorted.end(), [] (auto* a, auto* b) { return a->getStartBeat().inBeats() < b->getStartBeat().inBeats(); });

        // Group notes that start at the same beat (chords) so chords connect to the next chord cleanly
        std::vector<std::vector<te::MidiNote*>> groups;
        for (auto* n : sorted)
        {
            if (groups.empty() || std::abs (n->getStartBeat().inBeats() - groups.back().front()->getStartBeat().inBeats()) > 1.0e-3)
                groups.push_back ({ n });
            else
                groups.back().push_back (n);
        }

        ctx.session.beginAction ("Quick Legato");
        auto& um = ctx.session.getEdit().getUndoManager();
        for (size_t i = 0; i + 1 < groups.size(); ++i)
        {
            const double nextStart = groups[i + 1].front()->getStartBeat().inBeats();
            for (auto* n : groups[i])
            {
                const double len = jmax (0.03125, nextStart - n->getStartBeat().inBeats());
                n->setStartAndLength (n->getStartBeat(), te::BeatDuration::fromBeats (len), &um);
            }
        }
        ctx.session.notifyChanged();
        ctx.showMessage ("Quick Legato applied.");
        repaint();
    }

    void PianoRollView::articulateNotes (double lengthFactor, bool scalePositions)
    {
        auto* clip = getClip();
        if (clip == nullptr || lengthFactor <= 0.0) return;
        auto notes = targetNotes (*clip);
        if (notes.isEmpty()) return;

        double anchor = 1.0e9;
        for (auto* n : notes) anchor = jmin (anchor, n->getStartBeat().inBeats());

        ctx.session.beginAction (scalePositions ? "Scale note timing" : "Articulate notes");
        auto& um = ctx.session.getEdit().getUndoManager();
        double maxEnd = 0.0;
        for (auto* n : notes)
        {
            const double s = scalePositions ? (anchor + (n->getStartBeat().inBeats() - anchor) * lengthFactor)
                                            : n->getStartBeat().inBeats();
            const double l = jmax (0.03125, n->getLengthBeats().inBeats() * lengthFactor);
            n->setStartAndLength (te::BeatPosition::fromBeats (s), te::BeatDuration::fromBeats (l), &um);
            maxEnd = jmax (maxEnd, s + l);
        }
        ensureClipCoversBeat (maxEnd);
        ctx.session.notifyChanged();
        repaint();
    }

    void PianoRollView::strumNotes (double offsetPerNoteBeats, bool downStrum, float velRamp)
    {
        auto* clip = getClip();
        if (clip == nullptr) return;
        auto notes = targetNotes (*clip);
        if (notes.size() < 2) return;

        std::vector<te::MidiNote*> sorted (notes.begin(), notes.end());
        std::sort (sorted.begin(), sorted.end(), [] (auto* a, auto* b) { return a->getStartBeat().inBeats() < b->getStartBeat().inBeats(); });

        std::vector<std::vector<te::MidiNote*>> chords;
        for (auto* n : sorted)
        {
            if (chords.empty() || std::abs (n->getStartBeat().inBeats() - chords.back().front()->getStartBeat().inBeats()) > 1.0e-3)
                chords.push_back ({ n });
            else
                chords.back().push_back (n);
        }

        ctx.session.beginAction ("Strum chords");
        auto& um = ctx.session.getEdit().getUndoManager();
        int strummed = 0;
        double maxEnd = 0.0;
        for (auto& chord : chords)
        {
            if (chord.size() < 2) continue;
            std::sort (chord.begin(), chord.end(), [downStrum] (auto* a, auto* b)
            {
                return downStrum ? (a->getNoteNumber() > b->getNoteNumber()) : (a->getNoteNumber() < b->getNoteNumber());
            });
            for (size_t i = 0; i < chord.size(); ++i)
            {
                auto* n = chord[i];
                const double shift = (double) i * offsetPerNoteBeats;
                const double newStart = n->getStartBeat().inBeats() + shift;
                const double origEnd = n->getEndBeat().inBeats();
                const double newLen = jmax (0.0625, origEnd - newStart);
                n->setStartAndLength (te::BeatPosition::fromBeats (newStart), te::BeatDuration::fromBeats (newLen), &um);
                if (std::abs (velRamp) > 0.001f)
                {
                    const float mult = 1.0f - velRamp * (float) i / (float) jmax ((size_t) 1, chord.size() - 1);
                    n->setVelocity (jlimit (1, 127, roundToInt ((float) n->getVelocity() * mult)), &um);
                }
                maxEnd = jmax (maxEnd, newStart + newLen);
            }
            ++strummed;
        }
        ensureClipCoversBeat (maxEnd);
        ctx.session.notifyChanged();
        ctx.showMessage (strummed > 0 ? "Strummed " + String (strummed) + " chord" + (strummed == 1 ? "" : "s") + "."
                                      : "Strum needs chords (2+ notes starting together).");
        repaint();
    }

    void PianoRollView::flamNotes (double graceBeats, float velScale)
    {
        auto* clip = getClip();
        if (clip == nullptr) return;
        auto notes = targetNotes (*clip);
        if (notes.isEmpty()) return;

        struct Src { int pitch, vel; double start; };
        std::vector<Src> sources;
        for (auto* n : notes)
            sources.push_back ({ n->getNoteNumber(), n->getVelocity(), n->getStartBeat().inBeats() });

        ctx.session.beginAction ("Flam notes");
        auto& um = ctx.session.getEdit().getUndoManager();
        for (auto& src : sources)
        {
            const double gs = jmax (0.0, src.start - graceBeats);
            const double gl = jmax (0.03125, src.start - gs > 0.01 ? src.start - gs : graceBeats * 0.5);
            const int gv = jlimit (1, 127, roundToInt ((float) src.vel * velScale));
            clip->getSequence().addNote (src.pitch, te::BeatPosition::fromBeats (gs), te::BeatDuration::fromBeats (gl), gv, 0, &um);
        }
        ctx.session.notifyChanged();
        ctx.showMessage ("Added flam grace notes.");
        repaint();
    }

    void PianoRollView::arpeggiateNotes (ArpMode mode, double stepBeats)
    {
        auto* clip = getClip();
        if (clip == nullptr || stepBeats <= 0.0) return;
        auto notes = targetNotes (*clip);
        if (notes.isEmpty()) return;

        std::vector<te::MidiNote*> sorted (notes.begin(), notes.end());
        std::sort (sorted.begin(), sorted.end(), [] (auto* a, auto* b) { return a->getStartBeat().inBeats() < b->getStartBeat().inBeats(); });

        struct ChordGroup
        {
            double start = 0.0, end = 0.0;
            std::vector<std::pair<int, int>> pitchVel;
            std::vector<te::MidiNote*> originals;
        };
        std::vector<ChordGroup> groups;
        for (auto* n : sorted)
        {
            if (groups.empty() || std::abs (n->getStartBeat().inBeats() - groups.back().start) > 1.0e-3)
                groups.push_back ({ n->getStartBeat().inBeats(), n->getEndBeat().inBeats(), { { n->getNoteNumber(), n->getVelocity() } }, { n } });
            else
            {
                groups.back().end = jmax (groups.back().end, n->getEndBeat().inBeats());
                groups.back().pitchVel.push_back ({ n->getNoteNumber(), n->getVelocity() });
                groups.back().originals.push_back (n);
            }
        }

        ctx.session.beginAction ("Arpeggiate");
        auto& um = ctx.session.getEdit().getUndoManager();
        const bool hadSelection = ! selectedNoteStates.isEmpty();
        clearSelection();

        for (auto& g : groups)
        {
            std::sort (g.pitchVel.begin(), g.pitchVel.end(), [] (auto& a, auto& b) { return a.first < b.first; });
            std::vector<std::pair<int, int>> seq;
            if (mode == ArpMode::up)
                seq = g.pitchVel;
            else if (mode == ArpMode::down)
                seq.assign (g.pitchVel.rbegin(), g.pitchVel.rend());
            else
            {
                seq = g.pitchVel;
                for (int i = (int) g.pitchVel.size() - 2; i >= 1; --i)
                    seq.push_back (g.pitchVel[(size_t) i]);
            }
            if (seq.empty()) continue;

            for (auto* orig : g.originals)
                clip->getSequence().removeNote (*orig, &um);

            int idx = 0;
            for (double b = g.start; b + 1.0e-4 < g.end; b += stepBeats, ++idx)
            {
                const double len = jmin (stepBeats * 0.95, g.end - b);
                auto [p, v] = seq[(size_t) (idx % (int) seq.size())];
                if (auto* created = clip->getSequence().addNote (p, te::BeatPosition::fromBeats (b),
                                                                 te::BeatDuration::fromBeats (jmax (0.03125, len)), v, 0, &um))
                    if (hadSelection) selectedNoteStates.add (created->state);
            }
        }
        ctx.session.notifyChanged();
        ctx.showMessage ("Arpeggiated notes.");
        repaint();
    }

    void PianoRollView::chopNotes (double stepBeats)
    {
        auto* clip = getClip();
        if (clip == nullptr || stepBeats <= 0.0) return;
        auto notes = targetNotes (*clip);
        if (notes.isEmpty()) return;

        struct Src { te::MidiNote* ptr; int pitch, vel; bool muted; double start, end; };
        std::vector<Src> sources;
        for (auto* n : notes)
            sources.push_back ({ n, n->getNoteNumber(), n->getVelocity(), n->isMute(),
                                 n->getStartBeat().inBeats(), n->getEndBeat().inBeats() });

        ctx.session.beginAction ("Chop notes");
        auto& um = ctx.session.getEdit().getUndoManager();
        const bool hadSelection = ! selectedNoteStates.isEmpty();
        clearSelection();

        int pieces = 0;
        for (auto& s : sources)
        {
            if (s.end - s.start <= stepBeats + 1.0e-4)
            {
                if (hadSelection) selectedNoteStates.add (s.ptr->state);
                continue;
            }
            clip->getSequence().removeNote (*s.ptr, &um);
            for (double b = s.start; b + 1.0e-4 < s.end; b += stepBeats)
            {
                const double len = jmin (stepBeats, s.end - b);
                if (auto* created = clip->getSequence().addNote (s.pitch, te::BeatPosition::fromBeats (b),
                                                                 te::BeatDuration::fromBeats (jmax (0.03125, len)), s.vel, 0, &um))
                {
                    if (s.muted) created->setMute (true, &um);
                    if (hadSelection) selectedNoteStates.add (created->state);
                    ++pieces;
                }
            }
        }
        ctx.session.notifyChanged();
        ctx.showMessage ("Chopped into " + String (pieces) + " notes.");
        repaint();
    }

    void PianoRollView::flipNotes (bool horizontal, bool vertical)
    {
        auto* clip = getClip();
        if (clip == nullptr || (! horizontal && ! vertical)) return;
        auto notes = targetNotes (*clip);
        if (notes.isEmpty()) return;

        int loP = maxPitch, hiP = minPitch;
        double minStart = 1.0e9, maxEnd = 0.0;
        for (auto* n : notes)
        {
            loP = jmin (loP, n->getNoteNumber());
            hiP = jmax (hiP, n->getNoteNumber());
            minStart = jmin (minStart, n->getStartBeat().inBeats());
            maxEnd = jmax (maxEnd, n->getEndBeat().inBeats());
        }

        ctx.session.beginAction ("Flip notes");
        auto& um = ctx.session.getEdit().getUndoManager();
        for (auto* n : notes)
        {
            if (vertical)
                n->setNoteNumber (jlimit (minPitch, maxPitch, loP + hiP - n->getNoteNumber()), &um);
            if (horizontal)
            {
                const double len = n->getLengthBeats().inBeats();
                const double newStart = jmax (0.0, minStart + maxEnd - n->getEndBeat().inBeats());
                n->setStartAndLength (te::BeatPosition::fromBeats (newStart), te::BeatDuration::fromBeats (len), &um);
            }
        }
        ctx.session.notifyChanged();
        ctx.showMessage (horizontal && vertical ? "Flipped horizontally & vertically."
                       : horizontal             ? "Flipped horizontally (reversed)."
                                                : "Flipped vertically (inverted).");
        repaint();
    }

    void PianoRollView::humanizeNotes (int maxVelDelta, double maxBeatDelta)
    {
        auto* clip = getClip();
        if (clip == nullptr) return;
        auto notes = targetNotes (*clip);
        if (notes.isEmpty()) return;

        Random rng;
        ctx.session.beginAction ("Humanize notes");
        auto& um = ctx.session.getEdit().getUndoManager();
        for (auto* n : notes)
        {
            if (maxVelDelta > 0)
            {
                const int dv = rng.nextInt ({ -maxVelDelta, maxVelDelta + 1 });
                n->setVelocity (jlimit (1, 127, n->getVelocity() + dv), &um);
            }
            if (maxBeatDelta > 0.0)
            {
                const double db = (rng.nextDouble() * 2.0 - 1.0) * maxBeatDelta;
                const double newStart = jmax (0.0, n->getStartBeat().inBeats() + db);
                n->setStartAndLength (te::BeatPosition::fromBeats (newStart), n->getLengthBeats(), &um);
            }
        }
        ctx.session.notifyChanged();
        ctx.showMessage ("Humanized " + String (notes.size()) + " note" + (notes.size() == 1 ? "" : "s") + ".");
        repaint();
    }

    void PianoRollView::snapNotesToScale()
    {
        auto* clip = getClip();
        if (clip == nullptr || ctx.session.getKeyRoot() < 0) return;
        auto notes = targetNotes (*clip);
        if (notes.isEmpty()) return;

        ctx.session.beginAction ("Snap notes to key");
        auto& um = ctx.session.getEdit().getUndoManager();
        int moved = 0;
        for (auto* n : notes)
        {
            const int target = nearestScalePitch (n->getNoteNumber());
            if (target != n->getNoteNumber())
            {
                n->setNoteNumber (target, &um);
                ++moved;
            }
        }
        ctx.session.notifyChanged();
        ctx.showMessage (moved > 0 ? "Snapped " + String (moved) + " note" + (moved == 1 ? "" : "s") + " into " + ctx.session.getKeyName() + "."
                                   : "All notes are already in " + ctx.session.getKeyName() + ".");
        repaint();
    }

    void PianoRollView::sliceNotesAt (double cutBeat, int minPitchRow, int maxPitchRow)
    {
        auto* clip = getClip();
        if (clip == nullptr || cutBeat <= 0.0) return;

        struct CutTarget { te::MidiNote* note; int pitch, vel; bool muted; double start, end; };
        std::vector<CutTarget> toCut;
        for (auto* n : clip->getSequence().getNotes())
        {
            const int p = n->getNoteNumber();
            const double s = n->getStartBeat().inBeats(), e = n->getEndBeat().inBeats();
            if (p >= minPitchRow && p <= maxPitchRow && cutBeat > s + 0.015 && cutBeat < e - 0.015)
                toCut.push_back ({ n, p, n->getVelocity(), n->isMute(), s, e });
        }
        if (toCut.empty()) return;

        ctx.session.beginAction ("Slice notes");
        auto& um = ctx.session.getEdit().getUndoManager();
        for (auto& t : toCut)
        {
            t.note->setStartAndLength (te::BeatPosition::fromBeats (t.start), te::BeatDuration::fromBeats (cutBeat - t.start), &um);
            if (auto* right = clip->getSequence().addNote (t.pitch, te::BeatPosition::fromBeats (cutBeat),
                                                           te::BeatDuration::fromBeats (t.end - cutBeat), t.vel, 0, &um))
                if (t.muted) right->setMute (true, &um);
        }
        ctx.session.notifyChanged();
        ctx.showMessage ("Sliced " + String ((int) toCut.size()) + " note" + (toCut.size() == 1 ? "" : "s") + ".");
        repaint();
    }

    void PianoRollView::transposeSelected (int semitones)
    {
        auto* clip = getClip();
        if (clip == nullptr || selectedNoteStates.isEmpty() || semitones == 0) return;

        ctx.session.beginAction ("Transpose notes");
        auto& um = ctx.session.getEdit().getUndoManager();
        int lastPitch = -1;
        for (auto* n : clip->getSequence().getNotes())
            if (isNoteSelected (n))
            {
                const int p = jlimit (minPitch, maxPitch, n->getNoteNumber() + semitones);
                n->setNoteNumber (p, &um);
                lastPitch = p;
            }
        if (lastPitch >= 0)
        {
            auditionNoteOn (lastPitch, 0.8f);
            Timer::callAfterDelay (180, [safe = Component::SafePointer<PianoRollView> (this), lastPitch]
            {
                if (safe != nullptr) safe->auditionNoteOff (lastPitch);
            });
        }
        ctx.session.notifyChanged();
        repaint();
    }

    void PianoRollView::fitViewToNotes()
    {
        int centerPitch = 66;
        if (auto* clip = getClip(); clip != nullptr && ! clip->getSequence().isEmpty())
        {
            auto range = clip->getSequence().getNoteNumberRange();
            centerPitch = (range.getStart() + range.getEnd()) / 2;
        }
        const double viewH = grid != nullptr && grid->getHeight() > 0 ? (double) grid->getHeight() : 500.0;
        scrollY = jmax (0.0, (double) (maxPitch - centerPitch) * rowHeight - viewH * 0.5);
        scrollBeat = 0.0;
        updateScrollBars();
        repaint();
    }

    bool PianoRollView::pianoKey (const KeyPress& k)
    {
        if (k == KeyPress::deleteKey || k == KeyPress::backspaceKey) { deleteSelected(); return true; }
        if (k == KeyPress ('a', ModifierKeys::commandModifier, 0))   { selectAll(); return true; }
        if (k == KeyPress ('c', ModifierKeys::commandModifier, 0))   { copySelected(); return true; }
        if (k == KeyPress ('v', ModifierKeys::commandModifier, 0))   { pasteNotes(); return true; }
        if (k == KeyPress ('d', ModifierKeys::commandModifier, 0))   { duplicateSelected(); return true; }
        if (k == KeyPress ('l', ModifierKeys::commandModifier, 0))   { quickLegato(); return true; }

        // FL Piano Roll Alt+key tool shortcuts
        if (k == KeyPress ('s', ModifierKeys::altModifier, 0))       { strumNotes (0.0625, false, 0.08f); return true; }
        if (k == KeyPress ('f', ModifierKeys::altModifier, 0))       { flamNotes (0.125, 0.65f); return true; }
        if (k == KeyPress ('a', ModifierKeys::altModifier, 0))       { arpeggiateNotes (ArpMode::up, snapBeats() > 0.0 ? snapBeats() : 0.25); return true; }
        if (k == KeyPress ('u', ModifierKeys::altModifier, 0))       { chopNotes (snapBeats() > 0.0 ? snapBeats() : 0.25); return true; }
        if (k == KeyPress ('y', ModifierKeys::altModifier, 0))       { flipNotes (false, true); return true; }
        if (k == KeyPress ('r', ModifierKeys::altModifier, 0))       { humanizeNotes (12, 0.03); return true; }

        // Plain single-letter tool & action shortcuts (when no modifiers held)
        if (! k.getModifiers().isAnyModifierKeyDown())
        {
            auto ch = CharacterFunctions::toLowerCase (k.getTextCharacter());
            if (ch == 'p') { setTool (Tool::draw); return true; }
            if (ch == 'b') { setTool (Tool::paint); return true; }
            if (ch == 'd') { setTool (Tool::erase); return true; }
            if (ch == 't') { setTool (Tool::mute); return true; }
            if (ch == 'c') { setTool (Tool::slice); return true; }
            if (ch == 'e') { setTool (Tool::select); return true; }
            if (ch == 'z') { setTool (Tool::zoom); return true; }
            if (ch == 'y') { setTool (Tool::scrub); return true; }
            if (ch == 'q') { quantizeNotes(); return true; }
        }

        if (k.getKeyCode() == KeyPress::upKey)
        {
            transposeSelected (k.getModifiers().isShiftDown() ? 12 : 1);
            return true;
        }
        if (k.getKeyCode() == KeyPress::downKey)
        {
            transposeSelected (k.getModifiers().isShiftDown() ? -12 : -1);
            return true;
        }
        if (k.getKeyCode() == KeyPress::leftKey || k.getKeyCode() == KeyPress::rightKey)
        {
            auto* clip = getClip();
            if (clip == nullptr || selectedNoteStates.isEmpty()) return false;
            const double step = snapBeats() > 0.0 ? snapBeats() : 0.25;
            const double delta = (k.getKeyCode() == KeyPress::rightKey ? step : -step);
            ctx.session.beginAction ("Nudge notes");
            auto& um = ctx.session.getEdit().getUndoManager();
            double maxEnd = 0.0;
            for (auto* n : clip->getSequence().getNotes())
                if (isNoteSelected (n))
                {
                    const double s = jmax (0.0, n->getStartBeat().inBeats() + delta);
                    n->setStartAndLength (te::BeatPosition::fromBeats (s), n->getLengthBeats(), &um);
                    maxEnd = jmax (maxEnd, s + n->getLengthBeats().inBeats());
                }
            if (maxEnd > 0.0) ensureClipCoversBeat (maxEnd);
            ctx.session.notifyChanged();
            repaint();
            return true;
        }
        return false;
    }
}
