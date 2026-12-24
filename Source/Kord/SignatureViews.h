#pragma once

#include "KordViews.h"

// Each KRD plugin's own picture: a room you drag for the reverb, a VU needle for the compressor,
// a bus-comp meter for Glue, a brickwall scope for the limiter, a glowing tube or tape reels for the
// saturator, harmonics for the distortion, an XY pad for the filter and a drum hit you shape for
// the transient shaper. Every one is a Tickable display for GenericEditor.
namespace kord::ui
{
    using namespace juce;

    //==========================================================================
    // Dragging a parameter from a picture, with the host told about start and end of the gesture.
    struct ParamDrag
    {
        KordProcessor& proc;
        explicit ParamDrag (KordProcessor& p) : proc (p) {}

        float get (const char* id) const   { return proc.value (id); }
        void begin (const char* id)        { if (auto* p = proc.param (id)) p->beginChangeGesture(); }
        void end (const char* id)          { if (auto* p = proc.param (id)) p->endChangeGesture(); }
        void set (const char* id, float v)
        {
            if (auto* p = proc.param (id))
            {
                auto& range = p->getNormalisableRange();
                p->setValueNotifyingHost (p->convertTo0to1 (jlimit (range.start, range.end, v)));
            }
        }
    };

    inline void drawScrew (Graphics& g, Point<float> c, float r = 4.0f)
    {
        g.setGradientFill (ColourGradient (Colour (0xff6a6d73), c.x - r, c.y - r, Colour (0xff1c1d20), c.x + r, c.y + r, false));
        g.fillEllipse (Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (c));
        g.setColour (Colours::black.withAlpha (0.7f));
        g.drawEllipse (Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (c), 0.8f);
        g.drawLine (c.x - r * 0.6f, c.y + r * 0.2f, c.x + r * 0.6f, c.y - r * 0.2f, 1.0f);
    }

    inline void drawHint (Graphics& g, Rectangle<float> area, const String& text)
    {
        g.setColour (dim().withAlpha (0.8f));
        g.setFont (font (10.5f));
        g.drawText (text, area, Justification::centredLeft, true);
    }

    //==========================================================================
    // KRD - Reverb: a room in perspective. Drag the room sideways for size and up/down for decay;
    // drag the sound source (the dot) back for more pre-delay. Damping soaks the walls in foam,
    // width stretches the room, and every hit sends reflections across the floor.
    class RoomView final : public Component, public Tickable, private ParamDrag
    {
    public:
        explicit RoomView (KordProcessor& p) : ParamDrag (p) {}

        void tick() override
        {
            auto level = proc.inLevel.takeViewPeak();
            auto decay = get ("decay");
            for (auto& r : rings) r.age += (1.0f / 30.0f) / jlimit (0.4f, 6.0f, decay * 0.6f);
            rings.erase (std::remove_if (rings.begin(), rings.end(), [] (const Ring& r) { return r.age >= 1.0f; }), rings.end());
            auto gap = level > envelope * 1.3f ? 0.06f : 0.3f;   // hits: a burst; steady sound: a slow pulse
            if (level > 0.03f && (rings.empty() || rings.back().age > gap) && rings.size() < 24)
                rings.push_back ({ 0.0f, jlimit (0.2f, 1.0f, level * 1.5f) });
            envelope = jmax (level, envelope * 0.92f);
            haze = haze * (1.0f - 0.05f / jmax (0.3f, decay)) + level * 0.08f;
            wobble += 0.02f + 0.06f * get ("mod") / 100.0f;
            repaint();
        }

        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            drawCard (g, full, 10.0f);
            auto geo = geometry();
            auto accent = proc.accent();
            auto damp = get ("damp") / 100.0f;

            g.saveState();
            g.reduceClipRegion (full.reduced (1.0f).toNearestInt());
            g.setGradientFill (ColourGradient (Colour (0xff050608), 0.0f, full.getY(), Colour (0xff0d0f13), 0.0f, full.getBottom(), false));
            g.fillRoundedRectangle (full.reduced (1.0f), 10.0f);

            auto quad = [] (Point<float> a, Point<float> b, Point<float> c, Point<float> d)
            {
                Path p; p.startNewSubPath (a); p.lineTo (b); p.lineTo (c); p.lineTo (d); p.closeSubPath(); return p;
            };
            auto& F = geo.front;
            auto& B = geo.back;
            auto wall = accent.withSaturation (0.35f).withBrightness (0.22f);

            // Floor, ceiling, side walls and back wall: lit from the front, harder walls a little brighter.
            Path floor = quad (F.getBottomLeft(), F.getBottomRight(), B.getBottomRight(), B.getBottomLeft());
            Path ceiling = quad (F.getTopLeft(), F.getTopRight(), B.getTopRight(), B.getTopLeft());
            Path left = quad (F.getTopLeft(), B.getTopLeft(), B.getBottomLeft(), F.getBottomLeft());
            Path right = quad (F.getTopRight(), B.getTopRight(), B.getBottomRight(), F.getBottomRight());
            auto hard = 1.0f - damp;
            g.setGradientFill (ColourGradient (wall.brighter (0.25f + 0.3f * hard), 0.0f, F.getBottom(), wall.darker (0.6f), 0.0f, B.getBottom(), false));
            g.fillPath (floor);
            g.setGradientFill (ColourGradient (wall.darker (0.5f), 0.0f, F.getY(), wall.darker (0.9f), 0.0f, B.getY(), false));
            g.fillPath (ceiling);
            g.setGradientFill (ColourGradient (wall.brighter (0.1f * hard), F.getX(), 0.0f, wall.darker (0.5f), B.getX(), 0.0f, false));
            g.fillPath (left);
            g.setGradientFill (ColourGradient (wall.brighter (0.1f * hard), F.getRight(), 0.0f, wall.darker (0.5f), B.getRight(), 0.0f, false));
            g.fillPath (right);
            g.setGradientFill (ColourGradient (wall.darker (0.2f), B.getCentreX(), B.getY(), wall.darker (0.7f), B.getCentreX(), B.getBottom(), false));
            g.fillRect (B);

            // Acoustic foam on the side and back walls: more damping, more foam.
            if (damp > 0.05f)
            {
                g.setColour (Colours::black.withAlpha (0.35f * damp));
                for (int row = 0; row < 6; ++row)
                    for (int col = 0; col < 9; ++col)
                    {
                        if ((row + col) % 2 == 1) continue;
                        auto u = ((float) col + 0.5f) / 9.0f, v = ((float) row + 0.5f) / 6.0f;
                        auto c = Point<float> (B.getX() + B.getWidth() * u, B.getY() + B.getHeight() * v);
                        auto s = B.getWidth() / 11.0f * damp;
                        g.fillRect (Rectangle<float> (s, s * 0.8f).withCentre (c));
                    }
                for (auto side : { 0, 1 })
                    for (int i = 1; i < 6; ++i)
                    {
                        auto t = std::pow ((float) i / 6.0f, 1.4f);
                        auto top = side == 0 ? F.getTopLeft() + (B.getTopLeft() - F.getTopLeft()) * t : F.getTopRight() + (B.getTopRight() - F.getTopRight()) * t;
                        auto bottom = side == 0 ? F.getBottomLeft() + (B.getBottomLeft() - F.getBottomLeft()) * t : F.getBottomRight() + (B.getBottomRight() - F.getBottomRight()) * t;
                        g.setColour (Colours::black.withAlpha (0.25f * damp));
                        g.drawLine (Line<float> (top, bottom), 3.0f * damp + 1.0f);
                    }
            }

            // Panels on the back wall: hard walls shine a little
            g.setColour (Colours::white.withAlpha (0.03f + 0.06f * hard));
            for (int i = 1; i < 6; ++i)
                g.drawVerticalLine ((int) (B.getX() + B.getWidth() * (float) i / 6.0f), B.getY(), B.getBottom());
            g.setGradientFill (ColourGradient (Colours::white.withAlpha (0.10f * hard + 0.03f), B.getCentreX(), B.getY(),
                                               Colours::transparentWhite, B.getCentreX(), B.getCentreY(), false));
            g.fillRect (B.withHeight (B.getHeight() * 0.5f));

            // Floor grid, in perspective
            g.setColour (Colours::white.withAlpha (0.05f + 0.05f * hard));
            for (int i = 1; i < 8; ++i)
            {
                auto u = (float) i / 8.0f;
                g.drawLine (Line<float> (F.getBottomLeft() + (F.getBottomRight() - F.getBottomLeft()) * u,
                                         B.getBottomLeft() + (B.getBottomRight() - B.getBottomLeft()) * u), 1.0f);
            }
            for (int i = 1; i < 7; ++i)
            {
                auto t = std::pow ((float) i / 7.0f, 1.6f);
                g.drawLine (Line<float> (F.getBottomLeft() + (B.getBottomLeft() - F.getBottomLeft()) * t,
                                         F.getBottomRight() + (B.getBottomRight() - F.getBottomRight()) * t), 1.0f);
            }

            // The tail: a haze that fills the room as it rings
            g.setColour (accent.withAlpha (jlimit (0.0f, 0.22f, haze * (0.4f + get ("decay") / 8.0f))));
            g.fillPath (floor);
            g.fillRect (B);

            // Reflections: rings across the floor from the source, and rays to the walls
            auto src = geo.source;
            for (auto& r : rings)
            {
                auto radius = r.age * F.getWidth() * (0.35f + 0.4f * get ("size") / 100.0f);
                auto alpha = r.strength * (1.0f - r.age) * (0.5f + 0.5f * hard);
                auto squash = 0.28f + 0.04f * std::sin (wobble + r.age * 6.0f);
                g.setColour (accent.withAlpha (alpha * 0.8f));
                g.drawEllipse (Rectangle<float> (radius * 2.0f, radius * 2.0f * squash).withCentre (src), 1.6f);
            }
            g.setColour (accent.withAlpha (jlimit (0.0f, 0.5f, envelope * 0.8f)));
            for (auto corner : { B.getTopLeft(), B.getTopRight(), B.getBottomLeft(), B.getBottomRight(),
                                 Point<float> (B.getCentreX(), B.getY()), Point<float> (F.getX(), (F.getY() + F.getBottom()) * 0.5f),
                                 Point<float> (F.getRight(), (F.getY() + F.getBottom()) * 0.5f) })
            {
                float dashes[] = { 3.0f, 5.0f };
                g.drawDashedLine (Line<float> (src, corner), dashes, 2, 1.0f);
            }

            // Edges of the room
            g.setColour (Colours::white.withAlpha (0.18f + 0.25f * hard));
            for (auto& l : { Line<float> (F.getTopLeft(), B.getTopLeft()), Line<float> (F.getTopRight(), B.getTopRight()),
                             Line<float> (F.getBottomLeft(), B.getBottomLeft()), Line<float> (F.getBottomRight(), B.getBottomRight()) })
                g.drawLine (l, 1.2f);
            g.drawRect (B, 1.2f);

            // A light over the source, pooling on the floor
            {
                auto pool = Rectangle<float> (F.getWidth() * 0.34f, F.getWidth() * 0.34f * 0.28f).withCentre (src.translated (0.0f, 6.0f));
                g.setGradientFill (ColourGradient (accent.withAlpha (0.28f + 0.3f * envelope), pool.getCentreX(), pool.getCentreY(),
                                                   accent.withAlpha (0.0f), pool.getRight(), pool.getCentreY(), true));
                g.fillEllipse (pool);
                g.setColour (Colours::black.withAlpha (0.5f));
                g.fillEllipse (Rectangle<float> (22.0f, 6.0f).withCentre (src.translated (0.0f, 10.0f)));
            }

            // The source: a glowing dot
            auto glow = 10.0f + 18.0f * envelope;
            g.setGradientFill (ColourGradient (accent.withAlpha (0.55f), src.x, src.y, accent.withAlpha (0.0f), src.x + glow, src.y, true));
            g.fillEllipse (Rectangle<float> (glow * 2.0f, glow * 2.0f).withCentre (src));
            g.setColour (dragging == Target::source || hoverSource ? Colours::white : accent.brighter (0.4f));
            g.fillEllipse (Rectangle<float> (16.0f, 16.0f).withCentre (src));
            g.setColour (Colours::black.withAlpha (0.8f));
            g.drawEllipse (Rectangle<float> (16.0f, 16.0f).withCentre (src), 1.0f);
            g.setColour (Colours::black.withAlpha (0.55f));
            g.fillEllipse (Rectangle<float> (6.0f, 6.0f).withCentre (src));
            g.restoreState();

            // Readouts and the hint
            auto top = full.reduced (14.0f, 10.0f).removeFromTop (16.0f);
            g.setColour (dim());
            g.setFont (font (10.0f, true));
            g.drawText ("ROOM", top, Justification::centredLeft);
            g.setColour (text());
            g.setFont (mono (11.0f));
            g.drawText ("SIZE " + String (roundToInt (get ("size"))) + "%   DECAY " + String (get ("decay"), 1) + " s   PRE-DELAY "
                        + String (roundToInt (get ("predelay"))) + " ms   WIDTH " + String (roundToInt (get ("width"))) + "%",
                        top, Justification::centredRight);
            drawHint (g, full.reduced (14.0f, 8.0f).removeFromBottom (14.0f),
                      "Drag the room: sideways for size, up and down for decay.  Drag the dot: pre-delay.  Double-click: back to the default.");
        }

        void mouseMove (const MouseEvent& e) override
        {
            auto over = e.position.getDistanceFrom (geometry().source) < 16.0f;
            if (over != hoverSource) { hoverSource = over; repaint(); }
            setMouseCursor (over ? MouseCursor::PointingHandCursor : MouseCursor::DraggingHandCursor);
        }

        void mouseDown (const MouseEvent& e) override
        {
            start = e.position;
            startSize = get ("size"); startDecay = get ("decay");
            if (e.position.getDistanceFrom (geometry().source) < 16.0f) { dragging = Target::source; begin ("predelay"); }
            else { dragging = Target::room; begin ("size"); begin ("decay"); }
        }

        void mouseDrag (const MouseEvent& e) override
        {
            if (dragging == Target::source)
            {
                auto geo = geometry();
                auto t = jlimit (0.0f, 1.0f, (geo.front.getBottom() - 18.0f - e.position.y) / jmax (1.0f, geo.front.getBottom() - 18.0f - geo.back.getBottom()));
                set ("predelay", t * 200.0f);
            }
            else if (dragging == Target::room)
            {
                auto fine = e.mods.isShiftDown() ? 0.25f : 1.0f;
                set ("size", startSize + (e.position.x - start.x) * 0.3f * fine);
                set ("decay", startDecay * std::pow (2.0f, (start.y - e.position.y) / 70.0f * fine));
            }
        }

        void mouseUp (const MouseEvent&) override
        {
            if (dragging == Target::source) end ("predelay");
            if (dragging == Target::room) { end ("size"); end ("decay"); }
            dragging = Target::none;
        }

        void mouseDoubleClick (const MouseEvent&) override
        {
            for (auto* id : { "size", "decay", "predelay" })
                if (auto* p = proc.param (id)) { p->beginChangeGesture(); p->setValueNotifyingHost (p->getDefaultValue()); p->endChangeGesture(); }
        }

    private:
        struct Ring { float age, strength; };
        std::vector<Ring> rings;
        float envelope = 0, haze = 0, wobble = 0;
        enum class Target { none, room, source } dragging = Target::none;
        bool hoverSource = false;
        Point<float> start;
        float startSize = 50, startDecay = 1.8f;

        struct Geometry { Rectangle<float> front, back; Point<float> source; };
        Geometry geometry() const
        {
            auto area = getLocalBounds().toFloat().reduced (14.0f, 30.0f);
            area.removeFromBottom (0.0f);
            auto size = get ("size") / 100.0f, width = get ("width") / 100.0f;
            auto front = area.withSizeKeepingCentre (area.getWidth() * (0.78f + 0.2f * width), area.getHeight());
            auto depth = 0.62f - 0.36f * size;   // bigger room: the back wall is further away
            auto back = Rectangle<float> (front.getWidth() * depth * (0.7f + 0.3f * width), front.getHeight() * depth)
                            .withCentre ({ front.getCentreX(), front.getY() + front.getHeight() * 0.42f });
            auto t = get ("predelay") / 200.0f;   // the further back, the longer before the first reflection
            auto nearY = front.getBottom() - 18.0f;
            auto source = Point<float> (front.getCentreX(), nearY + (back.getBottom() - nearY) * t);
            return { front, back, source };
        }
    };

    //==========================================================================
    // A vintage VU meter that shows gain reduction. Its face changes with the compressor's character.
    class VuMeter final : public Component
    {
    public:
        float grDb = 0;                    // 0..20+
        Colour face = Colour (0xfff1e6c8);
        String label = "GAIN REDUCTION";
        String mode;                       // drawn small in the top corner of the face
        String brand = "KRD";

        void advance (float target)
        {
            // VU-like ballistics: a quick swing in, a slower settle back
            auto k = target > grDb ? 0.45f : 0.12f;
            grDb += (target - grDb) * k;
        }

        void paint (Graphics& g) override
        {
            auto r = getLocalBounds().toFloat().reduced (2.0f);
            // Bezel
            g.setColour (Colours::black.withAlpha (0.6f));
            g.fillRoundedRectangle (r.translated (0.0f, 3.0f), 9.0f);
            g.setGradientFill (ColourGradient (Colour (0xff3b3e44), 0.0f, r.getY(), Colour (0xff121316), 0.0f, r.getBottom(), false));
            g.fillRoundedRectangle (r, 9.0f);
            g.setColour (Colours::black);
            g.drawRoundedRectangle (r.reduced (0.5f), 9.0f, 1.0f);
            for (auto c : { r.getTopLeft() + Point<float> (9, 9), r.getTopRight() + Point<float> (-9, 9),
                            r.getBottomLeft() + Point<float> (9, -9), r.getBottomRight() + Point<float> (-9, -9) })
                drawScrew (g, c, 3.5f);

            // Face, backlit from below
            auto faceArea = r.reduced (20.0f, 18.0f);
            g.setGradientFill (ColourGradient (face.brighter (0.15f), faceArea.getCentreX(), faceArea.getBottom(),
                                               face.darker (0.35f), faceArea.getCentreX(), faceArea.getY() - faceArea.getHeight() * 0.3f, true));
            g.fillRoundedRectangle (faceArea, 4.0f);
            g.setColour (Colours::black.withAlpha (0.8f));
            g.drawRoundedRectangle (faceArea, 4.0f, 1.5f);

            g.saveState();
            g.reduceClipRegion (faceArea.toNearestInt());
            auto pivot = Point<float> (faceArea.getCentreX(), faceArea.getBottom() + faceArea.getHeight() * 0.42f);
            auto radius = faceArea.getHeight() * 1.12f;
            const float a0 = -0.78f, a1 = 0.78f;     // left end (most reduction) .. right end (0 dB)
            auto angleFor = [&] (float db) { return a1 - (a1 - a0) * std::pow (jlimit (0.0f, 20.0f, db) / 20.0f, 0.62f); };
            auto ink = face.getPerceivedBrightness() > 0.5f ? Colour (0xff1a1a1a) : Colours::white.withAlpha (0.9f);

            // Scale arc, red end (heavy reduction), ticks and numbers
            Path arc;
            arc.addCentredArc (pivot.x, pivot.y, radius, radius, 0.0f, a0, a1, true);
            g.setColour (ink);
            g.strokePath (arc, PathStrokeType (1.4f));
            Path red;
            red.addCentredArc (pivot.x, pivot.y, radius + 3.0f, radius + 3.0f, 0.0f, a0, angleFor (10.0f), true);
            g.setColour (Colour (0xffc8382d));
            g.strokePath (red, PathStrokeType (5.0f));
            g.setFont (font (11.0f, true));
            for (auto db : { 0, 1, 2, 3, 5, 7, 10, 15, 20 })
            {
                auto a = angleFor ((float) db);
                g.setColour (db >= 10 ? Colour (0xffc8382d) : ink);
                g.drawLine (Line<float> (pivot.getPointOnCircumference (radius, a), pivot.getPointOnCircumference (radius - 9.0f, a)), 1.6f);
                auto tp = pivot.getPointOnCircumference (radius - 20.0f, a);
                g.drawText (db == 0 ? "0" : "-" + String (db), Rectangle<float> (30.0f, 14.0f).withCentre (tp), Justification::centred);
            }
            for (float db = 0.5f; db < 20.0f; db += db < 5 ? 0.5f : 1.0f)
                g.drawLine (Line<float> (pivot.getPointOnCircumference (radius, angleFor (db)), pivot.getPointOnCircumference (radius - 4.0f, angleFor (db))), 0.8f);

            g.setColour (ink.withAlpha (0.8f));
            g.setFont (font (10.0f, true));
            g.drawText (label, faceArea.withTrimmedTop (faceArea.getHeight() * 0.52f).removeFromTop (16.0f), Justification::centred);
            if (mode.isNotEmpty())
            {
                g.setFont (font (9.5f, true));
                g.drawText (mode, faceArea.reduced (10.0f, 8.0f).removeFromTop (12.0f), Justification::topRight);
            }
            g.setFont (font (13.0f, true));
            g.drawText (brand, faceArea.withTrimmedTop (faceArea.getHeight() * 0.66f).removeFromTop (18.0f), Justification::centred);

            // Needle with its shadow
            auto tip = pivot.getPointOnCircumference (radius + 6.0f, angleFor (grDb));
            g.setColour (Colours::black.withAlpha (0.25f));
            g.drawLine (Line<float> (pivot.translated (3.0f, 2.0f), tip.translated (3.0f, 2.0f)), 2.0f);
            g.setColour (Colour (0xff111111));
            g.drawLine (Line<float> (pivot, tip), 1.8f);

            // Glass: a soft reflection across the top
            g.setGradientFill (ColourGradient (Colours::white.withAlpha (0.22f), 0.0f, faceArea.getY(), Colours::white.withAlpha (0.0f), 0.0f, faceArea.getCentreY(), false));
            g.fillRect (faceArea.withHeight (faceArea.getHeight() * 0.5f));
            g.restoreState();

            g.setColour (Colours::white.withAlpha (0.85f));
            g.setFont (mono (12.0f));
            g.drawText ("-" + String (grDb, 1) + " dB", r.removeFromBottom (18.0f).translated (0.0f, -1.0f), Justification::centred);
        }
    };

    //==========================================================================
    // KRD - Kompressor: a VU needle for gain reduction (its face follows Clean / Punch / Smooth) and the
    // compression curve. Drag the knee point: sideways for threshold, up and down for ratio.
    class CompressorView final : public Component, public Tickable, private ParamDrag
    {
    public:
        CompressorView (KordProcessor& p, std::function<float (float)> transfer) : ParamDrag (p), curve (std::move (transfer))
        {
            addAndMakeVisible (vu);
        }

        void tick() override
        {
            auto ch = roundToInt (get ("char"));
            vu.face = ch == 1 ? Colour (0xffffcf7a) : ch == 2 ? Colour (0xffd6ebc6) : Colour (0xfff1e6c8);
            vu.mode = ch == 1 ? "PUNCH" : ch == 2 ? "SMOOTH" : "CLEAN";
            vu.advance (proc.gainReductionDb.load());
            vu.repaint();
            auto in = proc.inLevel.takeViewPeak();
            inDb = jmax (Decibels::gainToDecibels (in, -60.0f), inDb - 1.5f);
            repaint();
        }

        void resized() override
        {
            auto r = getLocalBounds();
            vu.setBounds (r.removeFromLeft (jmin (r.getWidth() / 2, (int) (r.getHeight() * 1.7f))));
        }

        void paint (Graphics& g) override
        {
            auto box = graphArea();
            drawCard (g, box.expanded (10.0f), 10.0f);
            auto accent = proc.accent();
            g.setColour (Colours::black.withAlpha (0.35f));
            g.fillRoundedRectangle (box, 6.0f);
            g.setColour (line());
            for (int db = -60; db <= 0; db += 12)
            {
                g.drawVerticalLine ((int) xFor ((float) db), box.getY(), box.getBottom());
                g.drawHorizontalLine ((int) yFor ((float) db), box.getX(), box.getRight());
            }
            g.setColour (dim().withAlpha (0.5f));
            g.drawLine (xFor (-60), yFor (-60), xFor (0), yFor (0), 1.0f);

            // Region above the threshold
            auto thr = get ("thr");
            g.setColour (accent.withAlpha (0.07f));
            g.fillRect (Rectangle<float>::leftTopRightBottom (xFor (thr), box.getY(), box.getRight(), box.getBottom()));

            Path p;
            for (int i = 0; i <= 120; ++i)
            {
                auto db = -60.0f + 60.0f * (float) i / 120.0f;
                auto pt = Point<float> (xFor (db), yFor (curve (db)));
                if (i == 0) p.startNewSubPath (pt); else p.lineTo (pt);
            }
            g.setColour (accent.withAlpha (0.3f));
            g.strokePath (p, PathStrokeType (6.0f));
            g.setColour (accent);
            g.strokePath (p, PathStrokeType (2.2f));

            // The live level riding the curve
            if (inDb > -59.0f)
            {
                auto pt = Point<float> (xFor (inDb), yFor (curve (inDb)));
                g.setColour (Colours::white);
                g.fillEllipse (Rectangle<float> (8.0f, 8.0f).withCentre (pt));
            }

            // The knee handle
            auto knee = kneePoint();
            g.setColour (accent.withAlpha (hover || dragging ? 0.45f : 0.25f));
            g.fillEllipse (Rectangle<float> (26.0f, 26.0f).withCentre (knee));
            g.setColour (accent.brighter (0.3f));
            g.fillEllipse (Rectangle<float> (12.0f, 12.0f).withCentre (knee));
            g.setColour (Colours::black);
            g.drawEllipse (Rectangle<float> (12.0f, 12.0f).withCentre (knee), 1.0f);

            g.setColour (text());
            g.setFont (mono (11.0f));
            g.drawText (String (thr, 1) + " dB   " + String (get ("ratio"), 1) + ":1",
                        box.reduced (8.0f, 6.0f).removeFromTop (14.0f), Justification::centredLeft);
            drawHint (g, box.reduced (8.0f, 4.0f).removeFromBottom (14.0f), "Drag the dot: sideways threshold, up/down ratio");
        }

        void mouseMove (const MouseEvent& e) override
        {
            auto over = e.position.getDistanceFrom (kneePoint()) < 18.0f;
            if (over != hover) { hover = over; repaint(); }
            setMouseCursor (over ? MouseCursor::PointingHandCursor : MouseCursor::NormalCursor);
        }
        void mouseDown (const MouseEvent& e) override
        {
            if (! graphArea().expanded (8.0f).contains (e.position)) return;
            dragging = true; start = e.position; startThr = get ("thr"); startRatio = get ("ratio");
            begin ("thr"); begin ("ratio");
        }
        void mouseDrag (const MouseEvent& e) override
        {
            if (! dragging) return;
            auto fine = e.mods.isShiftDown() ? 0.25f : 1.0f;
            set ("thr", startThr + (e.position.x - start.x) / graphArea().getWidth() * 60.0f * fine);
            set ("ratio", startRatio * std::pow (2.0f, (start.y - e.position.y) / 60.0f * fine));
        }
        void mouseUp (const MouseEvent&) override   { if (dragging) { end ("thr"); end ("ratio"); } dragging = false; }

    private:
        std::function<float (float)> curve;
        VuMeter vu;
        float inDb = -60.0f;
        bool hover = false, dragging = false;
        Point<float> start;
        float startThr = 0, startRatio = 4;

        Rectangle<float> graphArea() const
        {
            auto r = getLocalBounds().toFloat();
            r.removeFromLeft ((float) vu.getWidth() + 14.0f);
            r = r.reduced (10.0f);
            return r.withSizeKeepingCentre (jmin (r.getWidth(), r.getHeight() * 1.5f), r.getHeight());
        }
        float xFor (float db) const   { auto a = graphArea(); return jmap (db, -60.0f, 0.0f, a.getX(), a.getRight()); }
        float yFor (float db) const   { auto a = graphArea(); return jmap (jlimit (-60.0f, 6.0f, db), -60.0f, 0.0f, a.getBottom(), a.getY()); }
        Point<float> kneePoint() const { auto thr = get ("thr"); return { xFor (thr), yFor (curve (thr)) }; }
    };

    //==========================================================================
    // KRD - Glue: a black bus-compressor meter (white needle, 0-20 dB) with an LED ladder under it,
    // beside the scrolling history of in, out and reduction.
    class GlueView final : public Component, public Tickable
    {
    public:
        GlueView (KordProcessor& p, std::unique_ptr<History> h) : proc (p), history (std::move (h))
        {
            addAndMakeVisible (*history);
        }

        void tick() override
        {
            auto target = proc.gainReductionDb.load();
            needle += (target - needle) * (target > needle ? 0.5f : 0.15f);
            history->tick();
            repaint();
        }

        void resized() override
        {
            auto r = getLocalBounds();
            meterArea = r.removeFromLeft (jmin (r.getWidth() / 2, (int) (r.getHeight() * 1.45f)));
            r.removeFromLeft (12);
            history->setBounds (r);
        }

        void paint (Graphics& g) override
        {
            auto r = meterArea.toFloat().reduced (2.0f);
            g.setColour (Colours::black.withAlpha (0.6f));
            g.fillRoundedRectangle (r.translated (0.0f, 3.0f), 8.0f);
            g.setGradientFill (ColourGradient (Colour (0xff2d3036), 0.0f, r.getY(), Colour (0xff0d0e10), 0.0f, r.getBottom(), false));
            g.fillRoundedRectangle (r, 8.0f);
            g.setColour (Colours::black);
            g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, 1.0f);
            for (auto c : { r.getTopLeft() + Point<float> (8, 8), r.getTopRight() + Point<float> (-8, 8) })
                drawScrew (g, c, 3.0f);

            auto ladder = r.removeFromBottom (34.0f).reduced (18.0f, 9.0f);
            auto face = r.reduced (18.0f, 16.0f);
            g.setColour (Colour (0xff050505));
            g.fillRoundedRectangle (face, 4.0f);
            g.setColour (Colours::white.withAlpha (0.12f));
            g.drawRoundedRectangle (face.reduced (0.5f), 4.0f, 1.0f);

            g.saveState();
            g.reduceClipRegion (face.toNearestInt());
            auto pivot = Point<float> (face.getCentreX(), face.getBottom() + face.getHeight() * 0.35f);
            auto radius = face.getHeight() * 1.05f;
            const float a0 = -0.72f, a1 = 0.72f;
            auto angleFor = [&] (float db) { return a1 - (a1 - a0) * jlimit (0.0f, 20.0f, db) / 20.0f; };
            g.setFont (font (11.0f, true));
            for (int db = 0; db <= 20; db += 2)
            {
                auto major = db % 4 == 0;
                auto a = angleFor ((float) db);
                g.setColour (Colours::white.withAlpha (major ? 0.9f : 0.5f));
                g.drawLine (Line<float> (pivot.getPointOnCircumference (radius, a), pivot.getPointOnCircumference (radius - (major ? 10.0f : 5.0f), a)), major ? 1.6f : 1.0f);
                if (major)
                    g.drawText (String (db), Rectangle<float> (26.0f, 14.0f).withCentre (pivot.getPointOnCircumference (radius - 22.0f, a)), Justification::centred);
            }
            g.setColour (Colours::white.withAlpha (0.7f));
            g.setFont (font (9.5f, true));
            g.drawText ("COMPRESSION", face.withTrimmedTop (face.getHeight() * 0.55f).removeFromTop (14.0f), Justification::centred);
            auto tip = pivot.getPointOnCircumference (radius + 4.0f, angleFor (needle));
            g.setColour (proc.accent().withAlpha (0.35f));
            g.drawLine (Line<float> (pivot, tip), 5.0f);
            g.setColour (Colours::white);
            g.drawLine (Line<float> (pivot, tip), 1.6f);
            g.restoreState();

            // LED ladder: 1 dB steps to 12 dB, green, then amber, then red
            const int leds = 12;
            auto w = ladder.getWidth() / (float) leds;
            for (int i = 0; i < leds; ++i)
            {
                auto led = Rectangle<float> (ladder.getX() + w * (float) i, ladder.getY(), w, ladder.getHeight()).reduced (2.0f, 1.0f);
                auto c = i < 5 ? Colour (0xff3bd16f) : i < 9 ? Colour (0xffffc23d) : Colour (0xffff4a3d);
                auto on = needle >= (float) i + 0.5f;
                g.setColour (on ? c : c.withAlpha (0.12f));
                g.fillRoundedRectangle (led, 2.0f);
                if (on)
                {
                    g.setColour (c.withAlpha (0.3f));
                    g.fillRoundedRectangle (led.expanded (2.0f), 3.0f);
                }
            }
        }

    private:
        KordProcessor& proc;
        std::unique_ptr<History> history;
        Rectangle<int> meterArea;
        float needle = 0;
    };

    //==========================================================================
    // KRD - Limiter: the brickwall. A scrolling waveform after the gain, the ceiling as a wall, the
    // peaks it catches in red, and a tall reduction ladder with the biggest catch held.
    class LimiterView final : public Component, public Tickable
    {
    public:
        explicit LimiterView (KordProcessor& p) : proc (p) {}

        void tick() override
        {
            auto in = proc.inLevel.takeViewPeak();
            auto out = proc.outLevel.takeViewPeak();
            pre[(size_t) head] = Decibels::gainToDecibels (in, -80.0f) + proc.value ("gain");
            post[(size_t) head] = Decibels::gainToDecibels (out, -80.0f);
            head = (head + 1) % frames;
            gr = proc.gainReductionDb.load();
            if (gr >= hold) { hold = gr; holdTicks = 60; }
            else if (--holdTicks < 0) hold = jmax (gr, hold - 0.2f);
            repaint();
        }

        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            drawCard (g, full, 10.0f);
            auto a = full.reduced (14.0f);
            auto ladder = a.removeFromRight (86.0f);
            a.removeFromRight (14.0f);
            auto accent = proc.accent();
            auto ceil = proc.value ("ceil");

            g.setColour (Colours::black.withAlpha (0.4f));
            g.fillRoundedRectangle (a, 6.0f);
            auto cy = a.getCentreY();
            auto half = a.getHeight() * 0.46f;
            auto toH = [&] (float db) { return jlimit (0.0f, 1.0f, jmap (db, -36.0f, 6.0f, 0.0f, 1.0f)) * half; };
            const auto caught = Colour (0xffffc23d);
            auto ceilH = toH (ceil);

            // The waveform, newest on the right
            auto colW = a.getWidth() / (float) frames;
            for (int i = 0; i < frames; ++i)
            {
                auto idx = (size_t) ((head + i) % frames);
                auto x = a.getX() + colW * (float) i;
                auto hp = toH (pre[idx]), ho = toH (post[idx]);
                if (hp > ceilH)
                {
                    g.setColour (caught.withAlpha (0.9f));
                    g.fillRect (x, cy - hp, jmax (1.0f, colW - 0.5f), hp - ceilH);
                    g.fillRect (x, cy + ceilH, jmax (1.0f, colW - 0.5f), hp - ceilH);
                }
                g.setGradientFill (ColourGradient (accent.brighter (0.2f), 0.0f, cy - ceilH, accent.withAlpha (0.45f), 0.0f, cy, false));
                g.fillRect (x, cy - ho, jmax (1.0f, colW - 0.5f), ho);
                g.setGradientFill (ColourGradient (accent.withAlpha (0.45f), 0.0f, cy, accent.brighter (0.2f), 0.0f, cy + ceilH, false));
                g.fillRect (x, cy, jmax (1.0f, colW - 0.5f), ho);
            }

            // The wall
            for (auto y : { cy - ceilH, cy + ceilH })
            {
                g.setColour (Colours::white.withAlpha (0.12f));
                g.fillRect (a.getX(), y - 2.0f, a.getWidth(), 4.0f);
                g.setColour (Colours::white.withAlpha (0.85f));
                g.drawHorizontalLine ((int) y, a.getX(), a.getRight());
            }
            g.setColour (text());
            g.setFont (mono (11.0f));
            g.drawText ("CEILING " + String (ceil, 1) + " dB" + (proc.value ("tp") > 0.5f ? "  TRUE PEAK" : ""),
                        Rectangle<float> (a.getX() + 8.0f, cy - ceilH - 18.0f, 300.0f, 14.0f), Justification::centredLeft);
            auto legend = full.reduced (14.0f, 0.0f).withHeight (14.0f).withY (full.getY() + 1.0f);
            legend = legend.withRight (a.getRight());
            g.setColour (caught);
            g.drawText ("CAUGHT BY THE LIMITER", Rectangle<float> (a.getRight() - 360.0f, cy - ceilH - 18.0f, 352.0f, 14.0f), Justification::centredRight);
            g.setColour (dim());
            g.drawText ("+" + String (proc.value ("gain"), 1) + " dB INTO THE WALL", Rectangle<float> (a.getX() + 8.0f, cy + ceilH + 4.0f, 300.0f, 14.0f), Justification::centredLeft);

            // Reduction ladder 0..12 dB from the top, with the held maximum
            g.setColour (Colours::black.withAlpha (0.5f));
            g.fillRoundedRectangle (ladder, 6.0f);
            auto inner = ladder.reduced (10.0f, 26.0f);
            const int leds = 24;
            auto h = inner.getHeight() / (float) leds;
            for (int i = 0; i < leds; ++i)
            {
                auto db = (float) (i + 1) * 0.5f;
                auto led = Rectangle<float> (inner.getX(), inner.getY() + h * (float) i, inner.getWidth() * 0.55f, h).reduced (0.0f, 1.0f);
                auto c = db <= 3.0f ? Colour (0xffffc23d) : db <= 6.0f ? Colour (0xffff8a3d) : Colour (0xffff4a3d);
                g.setColour (gr >= db - 0.25f ? c : c.withAlpha (0.1f));
                g.fillRoundedRectangle (led, 1.5f);
                if (i % 4 == 3)
                {
                    g.setColour (dim());
                    g.setFont (mono (9.0f));
                    g.drawText (String ((int) db), led.withX (led.getRight() + 4.0f).withWidth (24.0f), Justification::centredLeft);
                }
            }
            auto holdY = inner.getY() + h * jlimit (0.0f, (float) leds, hold * 2.0f);
            g.setColour (Colours::white);
            g.fillRect (inner.getX(), holdY - 1.0f, inner.getWidth() * 0.55f, 2.0f);
            g.setColour (text());
            g.setFont (mono (13.0f));
            g.drawText (hold < 0.05f ? String ("0.0") : "-" + String (hold, 1), ladder.removeFromBottom (22.0f), Justification::centred);
            g.setColour (dim());
            g.setFont (font (9.5f, true));
            g.drawText ("GR dB", ladder.removeFromTop (20.0f), Justification::centred);
        }

        void mouseDown (const MouseEvent&) override   { hold = gr; }   // click to reset the held value

    private:
        KordProcessor& proc;
        static constexpr int frames = 300;
        std::array<float, frames> pre {}, post {};
        int head = 0, holdTicks = 0;
        float gr = 0, hold = 0;
    };

    //==========================================================================
    // KRD - Saturator: tape reels for Tape, a glowing valve for Tube and Warm (it glows with the drive
    // and the music), next to the curve and the output.
    class SaturatorView final : public Component, public Tickable
    {
    public:
        SaturatorView (KordProcessor& p, std::function<float (float)> curve) : proc (p), shaper (p, std::move (curve))
        {
            addAndMakeVisible (shaper);
        }

        void tick() override
        {
            auto in = proc.inLevel.takeViewPeak();
            level = jmax (in, level * 0.9f);
            reel += 0.08f + 0.05f * level;
            flicker = 0.92f + 0.08f * random.nextFloat();
            shaper.tick();
            repaint();
        }

        void resized() override
        {
            auto r = getLocalBounds();
            art = r.removeFromLeft (jmin (r.getWidth() * 2 / 5, (int) (r.getHeight() * 1.35f)));
            r.removeFromLeft (12);
            shaper.setBounds (r);
        }

        void paint (Graphics& g) override
        {
            auto r = art.toFloat();
            drawCard (g, r, 10.0f);
            auto mode = roundToInt (proc.value ("mode"));
            auto drive = proc.value ("drive") / 30.0f;
            auto area = r.reduced (16.0f, 14.0f);
            auto title = area.removeFromTop (16.0f);
            g.setColour (dim());
            g.setFont (font (10.0f, true));
            g.drawText (mode == 0 ? "TAPE" : mode == 1 ? "TUBE" : "WARM", title, Justification::centredLeft);
            g.setColour (text());
            g.setFont (mono (11.0f));
            g.drawText ("+" + String (proc.value ("drive"), 1) + " dB", title, Justification::centredRight);

            if (mode == 0) paintTape (g, area, drive);
            else           paintTube (g, area, drive, mode == 2);
        }

    private:
        KordProcessor& proc;
        ShaperView shaper;
        Rectangle<int> art;
        float level = 0, reel = 0, flicker = 1;
        Random random;

        void paintTube (Graphics& g, Rectangle<float> area, float drive, bool warm)
        {
            auto glass = area.withSizeKeepingCentre (jmin (area.getWidth() * 0.42f, area.getHeight() * 0.55f), area.getHeight() * 0.86f).translated (0.0f, -6.0f);
            auto heat = jlimit (0.0f, 1.0f, (0.25f + 0.75f * drive) * (0.45f + 0.55f * jmin (1.0f, level * 2.0f)) * flicker);
            auto glowColour = warm ? Colour (0xffff8a2a) : Colour (0xffffa84a);

            // Halo behind the glass
            auto core = Point<float> (glass.getCentreX(), glass.getY() + glass.getHeight() * 0.48f);
            g.setGradientFill (ColourGradient (glowColour.withAlpha (0.45f * heat), core.x, core.y,
                                               glowColour.withAlpha (0.0f), core.x + area.getWidth() * 0.5f, core.y, true));
            g.fillEllipse (Rectangle<float> (area.getWidth(), area.getWidth()).withCentre (core));

            // Socket and pins
            auto base = Rectangle<float> (glass.getWidth() * 1.1f, area.getHeight() * 0.12f).withCentre ({ glass.getCentreX(), glass.getBottom() + area.getHeight() * 0.04f });
            g.setGradientFill (ColourGradient (Colour (0xff2a2a2e), 0.0f, base.getY(), Colour (0xff0b0b0c), 0.0f, base.getBottom(), false));
            g.fillRoundedRectangle (base, 4.0f);
            g.setColour (Colour (0xffb08a4a));
            for (int i = 0; i < 5; ++i)
                g.fillRect (base.getX() + base.getWidth() * (0.2f + 0.15f * (float) i) - 1.0f, base.getBottom(), 2.0f, 6.0f);

            // Envelope: a domed glass tube
            Path tube;
            tube.addRoundedRectangle (glass.getX(), glass.getY(), glass.getWidth(), glass.getHeight(), glass.getWidth() * 0.45f, glass.getWidth() * 0.45f,
                                      true, true, false, false);
            g.setColour (Colours::white.withAlpha (0.06f));
            g.fillPath (tube);

            // Inside: the plate, the grid and the glowing cathode
            auto plate = glass.reduced (glass.getWidth() * 0.22f, glass.getHeight() * 0.22f).translated (0.0f, glass.getHeight() * 0.05f);
            g.setGradientFill (ColourGradient (Colour (0xff5a5d63), plate.getX(), 0.0f, Colour (0xff25272b), plate.getRight(), 0.0f, false));
            g.fillRect (plate);
            g.setColour (Colours::black.withAlpha (0.5f));
            g.drawRect (plate, 1.0f);
            g.setColour (Colour (0xff8a8d93).withAlpha (0.6f));
            for (int i = 1; i < 9; ++i)
            {
                auto y = plate.getY() + plate.getHeight() * (float) i / 9.0f;
                g.drawLine (plate.getX() + 4.0f, y, plate.getRight() - 4.0f, y, 0.7f);
            }
            auto cathode = plate.withSizeKeepingCentre (plate.getWidth() * 0.18f, plate.getHeight() * 0.9f);
            g.setGradientFill (ColourGradient (glowColour.brighter (0.6f).withAlpha (0.4f + 0.6f * heat), cathode.getCentreX(), cathode.getCentreY(),
                                               glowColour.withAlpha (0.0f), cathode.getCentreX() + cathode.getWidth() * 3.0f, cathode.getCentreY(), true));
            g.fillRect (cathode.expanded (cathode.getWidth() * 3.0f, 0.0f));
            g.setColour (glowColour.brighter (0.3f + heat).withAlpha (0.5f + 0.5f * heat));
            g.fillRoundedRectangle (cathode, 2.0f);
            // Getter: the silver top
            g.setGradientFill (ColourGradient (Colour (0xffc9ccd2).withAlpha (0.6f), glass.getX(), glass.getY(), Colour (0xff4a4d53).withAlpha (0.4f), glass.getRight(), glass.getY(), false));
            g.fillEllipse (glass.withHeight (glass.getWidth() * 0.4f).reduced (glass.getWidth() * 0.12f, 4.0f).translated (0.0f, 4.0f));

            // Glass edge and its highlight
            g.setColour (Colours::white.withAlpha (0.35f));
            g.strokePath (tube, PathStrokeType (1.3f));
            g.setGradientFill (ColourGradient (Colours::white.withAlpha (0.3f), glass.getX(), 0.0f, Colours::white.withAlpha (0.0f), glass.getX() + glass.getWidth() * 0.3f, 0.0f, false));
            g.fillRect (glass.withWidth (glass.getWidth() * 0.18f).reduced (0.0f, glass.getWidth() * 0.5f).translated (glass.getWidth() * 0.08f, 0.0f));
        }

        void paintTape (Graphics& g, Rectangle<float> area, float drive)
        {
            auto reelSize = jmin (area.getWidth() * 0.42f, area.getHeight() * 0.62f);
            auto leftC = Point<float> (area.getX() + area.getWidth() * 0.27f, area.getY() + reelSize * 0.6f);
            auto rightC = Point<float> (area.getRight() - area.getWidth() * 0.27f, leftC.y);
            auto head = Rectangle<float> (area.getWidth() * 0.16f, area.getHeight() * 0.14f).withCentre ({ area.getCentreX(), area.getBottom() - area.getHeight() * 0.12f });

            // Tape path
            g.setColour (Colour (0xff3a2a1c));
            Path tape;
            tape.startNewSubPath (leftC.x - reelSize * 0.32f, leftC.y);
            tape.quadraticTo (leftC.x - reelSize * 0.3f, head.getCentreY(), head.getX(), head.getY() + 3.0f);
            tape.lineTo (head.getRight(), head.getY() + 3.0f);
            tape.quadraticTo (rightC.x + reelSize * 0.3f, head.getCentreY(), rightC.x + reelSize * 0.32f, rightC.y);
            g.strokePath (tape, PathStrokeType (3.0f));

            // Head, glowing with the drive
            g.setGradientFill (ColourGradient (Colour (0xff8e9197), 0.0f, head.getY(), Colour (0xff3c3e43), 0.0f, head.getBottom(), false));
            g.fillRoundedRectangle (head, 3.0f);
            auto heat = jlimit (0.0f, 1.0f, drive * (0.4f + 0.6f * jmin (1.0f, level * 2.0f)));
            g.setColour (proc.accent().withAlpha (0.3f + 0.7f * heat));
            g.fillRect (head.withSizeKeepingCentre (head.getWidth() * 0.7f, 2.5f).withY (head.getY() + 1.0f));

            for (auto [c, amount] : { std::pair<Point<float>, float> { leftC, 0.62f }, std::pair<Point<float>, float> { rightC, 0.42f } })
            {
                auto outer = Rectangle<float> (reelSize, reelSize).withCentre (c);
                g.setColour (Colours::black.withAlpha (0.5f));
                g.fillEllipse (outer.translated (0.0f, 3.0f));
                // Wound tape
                g.setColour (Colour (0xff2a1d12));
                g.fillEllipse (outer.reduced (reelSize * (0.5f - amount * 0.5f)));
                // Flange with cut-outs that turn
                g.setGradientFill (ColourGradient (Colour (0xffb7bbc2).withAlpha (0.55f), outer.getX(), outer.getY(), Colour (0xff4a4d53).withAlpha (0.55f), outer.getRight(), outer.getBottom(), false));
                Path flange;
                flange.addEllipse (outer);
                for (int k = 0; k < 3; ++k)
                {
                    auto a = reel + MathConstants<float>::twoPi * (float) k / 3.0f;
                    Path hole;
                    hole.addPieSegment (outer.reduced (reelSize * 0.16f), a, a + 1.2f, 0.38f);
                    flange.addPath (hole);
                }
                flange.setUsingNonZeroWinding (false);
                g.fillPath (flange);
                g.setColour (Colours::white.withAlpha (0.35f));
                g.drawEllipse (outer, 1.2f);
                g.setColour (Colour (0xff1a1b1e));
                g.fillEllipse (Rectangle<float> (reelSize * 0.18f, reelSize * 0.18f).withCentre (c));
                g.setColour (Colours::white.withAlpha (0.5f));
                g.drawEllipse (Rectangle<float> (reelSize * 0.18f, reelSize * 0.18f).withCentre (c), 1.0f);
            }
        }
    };

    //==========================================================================
    // KRD - Distortion: the harmonics the curve adds (odd and even, measured from a sine through the
    // shaper), with the mode in big letters, next to the curve and the output.
    class DistortionView final : public Component, public Tickable
    {
    public:
        DistortionView (KordProcessor& p, std::function<float (float)> f) : proc (p), shape (f), shaper (p, f)
        {
            addAndMakeVisible (shaper);
        }

        void tick() override
        {
            // Harmonics of a sine through the curve (a 256-point DFT for the first 12)
            const int n = 256;
            std::array<float, 12> h {};
            for (int k = 1; k <= 12; ++k)
            {
                double re = 0, im = 0;
                for (int i = 0; i < n; ++i)
                {
                    auto ph = MathConstants<double>::twoPi * i / n;
                    auto y = (double) shape ((float) (0.8 * std::sin (ph)));
                    re += y * std::cos (ph * k);
                    im += y * std::sin (ph * k);
                }
                h[(size_t) k - 1] = (float) (2.0 * std::sqrt (re * re + im * im) / n);
            }
            auto fund = jmax (1.0e-6f, h[0]);
            for (size_t k = 0; k < h.size(); ++k)
            {
                auto db = Decibels::gainToDecibels (h[k] / fund, -72.0f);
                bars[k] += (db - bars[k]) * 0.35f;
            }
            auto in = proc.inLevel.takeViewPeak();
            level = jmax (in, level * 0.88f);
            shaper.tick();
            repaint();
        }

        void resized() override
        {
            auto r = getLocalBounds();
            art = r.removeFromLeft (r.getWidth() * 2 / 5);
            r.removeFromLeft (12);
            shaper.setBounds (r);
        }

        void paint (Graphics& g) override
        {
            auto r = art.toFloat();
            drawCard (g, r, 10.0f);
            auto accent = proc.accent();
            auto a = r.reduced (16.0f, 12.0f);
            auto mode = roundToInt (proc.value ("mode"));
            const char* names[] = { "DRIVE", "FUZZ", "RECTIFY", "CRUSH" };

            // The mode, big and slightly shaking with the signal
            auto top = a.removeFromTop (a.getHeight() * 0.3f);
            auto shake = level * 2.5f;
            g.setColour (accent.withAlpha (0.18f));
            g.setFont (font (top.getHeight() * 0.9f, true));
            g.drawText (names[jlimit (0, 3, mode)], top.translated (shake, -shake * 0.5f), Justification::centredLeft);
            g.setColour (accent);
            g.drawText (names[jlimit (0, 3, mode)], top, Justification::centredLeft);
            g.setColour (dim());
            g.setFont (font (10.0f, true));
            g.drawText ("HARMONICS", a.removeFromTop (16.0f), Justification::centredLeft);

            // Bars: H1..H12, odd harmonics in the accent, even in white
            a.removeFromBottom (14.0f);
            auto w = a.getWidth() / 12.0f;
            for (int k = 0; k < 12; ++k)
            {
                auto hgt = jmap (jlimit (-72.0f, 0.0f, bars[(size_t) k]), -72.0f, 0.0f, 0.0f, a.getHeight());
                auto bar = Rectangle<float> (a.getX() + w * (float) k, a.getBottom() - hgt, w, hgt).reduced (w * 0.18f, 0.0f);
                auto c = (k % 2 == 0) ? accent : Colours::white.withAlpha (0.85f);
                g.setColour (c.withAlpha (0.18f));
                g.fillRect (bar.expanded (2.0f, 0.0f).withTop (bar.getY() - 2.0f));
                g.setGradientFill (ColourGradient (c, 0.0f, bar.getY(), c.withAlpha (0.35f), 0.0f, bar.getBottom(), false));
                g.fillRect (bar);
                g.setColour (dim());
                g.setFont (mono (9.0f));
                g.drawText (String (k + 1), Rectangle<float> (a.getX() + w * (float) k, a.getBottom() + 1.0f, w, 12.0f), Justification::centred);
            }
            for (int db = -60; db < 0; db += 12)
            {
                auto y = jmap ((float) db, -72.0f, 0.0f, a.getBottom(), a.getY());
                g.setColour (Colours::white.withAlpha (0.05f));
                g.drawHorizontalLine ((int) y, a.getX(), a.getRight());
            }
        }

    private:
        KordProcessor& proc;
        std::function<float (float)> shape;
        ShaperView shaper;
        Rectangle<int> art;
        std::array<float, 12> bars {};
        float level = 0;
    };

    //==========================================================================
    // KRD - Filter: an XY pad over the response. Drag the puck: sideways for cutoff, up and down for
    // resonance. When the sweep is on, a ghost puck shows where the LFO is taking it.
    class FilterPadView final : public Component, public Tickable, private ParamDrag
    {
    public:
        FilterPadView (KordProcessor& p, std::function<float (float)> r) : ParamDrag (p), response (std::move (r)) {}

        void tick() override
        {
            post.update (proc.postTap, proc.getSampleRateSafe(), 0.8f);
            const float beats[] = { 0.25f, 0.5f, 1.0f, 2.0f, 4.0f, 8.0f, 16.0f };
            auto cycle = beats[(size_t) jlimit (0, 6, roundToInt (get ("rate")))] * 0.5f;   // seconds at 120 BPM
            lfo += (1.0f / 30.0f) / jmax (0.05f, cycle);
            trail.push_back (puck());
            if (trail.size() > 18) trail.erase (trail.begin());
            repaint();
        }

        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            drawCard (g, full, 10.0f);
            auto a = pad();
            auto accent = proc.accent();
            g.saveState();
            g.reduceClipRegion (full.reduced (1.0f).toNearestInt());
            drawFrequencyGrid (g, a, 24.0f, -24.0f, 12.0f);
            if (post.hasData())
            {
                g.setColour (dim().withAlpha (0.14f));
                g.fillPath (post.path (a, 6.0f, -90.0f, true));
            }

            // Response, filled
            Path p, fill;
            auto toY = [&] (float db) { return jmap (jlimit (-36.0f, 36.0f, db), 24.0f, -24.0f, a.getY(), a.getBottom()); };
            for (int i = 0; i <= 300; ++i)
            {
                auto hz = 20.0f * std::pow (1000.0f, (float) i / 300.0f);
                auto pt = Point<float> (freqToX (hz, a), toY (response (hz)));
                if (i == 0) { p.startNewSubPath (pt); fill.startNewSubPath (pt.x, a.getBottom()); } else p.lineTo (pt);
                fill.lineTo (pt);
            }
            fill.lineTo (a.getRight(), a.getBottom());
            fill.closeSubPath();
            g.setGradientFill (ColourGradient (accent.withAlpha (0.3f), 0.0f, a.getY(), accent.withAlpha (0.03f), 0.0f, a.getBottom(), false));
            g.fillPath (fill);
            g.setColour (accent.withAlpha (0.3f));
            g.strokePath (p, PathStrokeType (6.0f));
            g.setColour (accent);
            g.strokePath (p, PathStrokeType (2.0f));

            // Crosshair, sweep range and the ghost
            auto pk = puck();
            g.setColour (Colours::white.withAlpha (0.1f));
            g.drawVerticalLine ((int) pk.x, a.getY(), a.getBottom());
            g.drawHorizontalLine ((int) pk.y, a.getX(), a.getRight());
            auto depth = get ("depth");
            if (depth > 0.01f)
            {
                auto cut = get ("cutoff");
                auto lo = freqToX (cut / std::pow (2.0f, depth), a), hi = freqToX (jmin (20000.0f, cut * std::pow (2.0f, depth)), a);
                g.setColour (accent.withAlpha (0.12f));
                g.fillRect (Rectangle<float>::leftTopRightBottom (lo, pk.y - 8.0f, hi, pk.y + 8.0f));
                auto wave = roundToInt (get ("wave")) == 0 ? std::sin (lfo * MathConstants<float>::twoPi) : (std::fmod (lfo, 1.0f) * 2.0f - 1.0f);
                auto ghostX = freqToX (jlimit (20.0f, 20000.0f, cut * std::pow (2.0f, depth * wave)), a);
                g.setColour (accent.withAlpha (0.45f));
                g.drawEllipse (Rectangle<float> (16.0f, 16.0f).withCentre ({ ghostX, pk.y }), 1.5f);
            }
            for (size_t i = 0; i < trail.size(); ++i)
            {
                g.setColour (accent.withAlpha (0.25f * (float) i / (float) trail.size()));
                g.fillEllipse (Rectangle<float> (6.0f, 6.0f).withCentre (trail[i]));
            }
            g.setGradientFill (ColourGradient (accent.withAlpha (0.5f), pk.x, pk.y, accent.withAlpha (0.0f), pk.x + 28.0f, pk.y, true));
            g.fillEllipse (Rectangle<float> (56.0f, 56.0f).withCentre (pk));
            g.setColour (dragging ? Colours::white : accent.brighter (0.5f));
            g.fillEllipse (Rectangle<float> (16.0f, 16.0f).withCentre (pk));
            g.setColour (Colours::black);
            g.drawEllipse (Rectangle<float> (16.0f, 16.0f).withCentre (pk), 1.2f);
            g.restoreState();

            const char* types[] = { "LOW PASS", "HIGH PASS", "BAND", "NOTCH" };
            auto top = full.reduced (14.0f, 10.0f).removeFromTop (14.0f);
            g.setColour (dim());
            g.setFont (font (10.0f, true));
            g.drawText (types[jlimit (0, 3, roundToInt (get ("type")))], top, Justification::centredLeft);
            g.setColour (text());
            g.setFont (mono (11.0f));
            auto cut = get ("cutoff");
            g.drawText ((cut >= 1000.0f ? String (cut / 1000.0f, 2) + " kHz" : String (roundToInt (cut)) + " Hz") + "   RES " + String (roundToInt (get ("res"))) + "%",
                        top, Justification::centredRight);
            drawHint (g, full.reduced (14.0f, 8.0f).removeFromBottom (14.0f), "Drag anywhere: sideways for cutoff, up and down for resonance. Shift for fine.");
        }

        void mouseDown (const MouseEvent& e) override
        {
            dragging = true;
            begin ("cutoff"); begin ("res");
            moveTo (e.position, e.mods.isShiftDown());
        }
        void mouseDrag (const MouseEvent& e) override   { moveTo (e.position, e.mods.isShiftDown()); }
        void mouseUp (const MouseEvent&) override       { dragging = false; end ("cutoff"); end ("res"); }
        void mouseMove (const MouseEvent&) override     { setMouseCursor (MouseCursor::CrosshairCursor); }

    private:
        std::function<float (float)> response;
        Spectrum post;
        float lfo = 0;
        bool dragging = false;
        std::vector<Point<float>> trail;
        Point<float> last;

        Rectangle<float> pad() const   { return getLocalBounds().toFloat().reduced (1.0f).withTrimmedTop (26.0f).withTrimmedBottom (22.0f); }
        Point<float> puck() const
        {
            auto a = pad();
            return { freqToX (get ("cutoff"), a), jmap (get ("res"), 0.0f, 100.0f, a.getBottom() - 12.0f, a.getY() + 12.0f) };
        }
        void moveTo (Point<float> pos, bool fine)
        {
            auto a = pad();
            if (fine && dragging && last != Point<float>())
                pos = puck() + (pos - last) * 0.25f;
            last = pos;
            set ("cutoff", xToFreq (jlimit (a.getX(), a.getRight(), pos.x), a));
            set ("res", jmap (jlimit (a.getY() + 12.0f, a.getBottom() - 12.0f, pos.y), a.getBottom() - 12.0f, a.getY() + 12.0f, 0.0f, 100.0f));
        }
    };

    //==========================================================================
    // KRD - Transient: a drum hit before (outline) and after (filled). Drag the attack handle on the
    // peak and the sustain handle on the tail up or down; the speed sets where one turns into the other.
    class TransientView final : public Component, public Tickable, private ParamDrag
    {
    public:
        explicit TransientView (KordProcessor& p) : ParamDrag (p) {}

        void tick() override
        {
            auto in = proc.inLevel.takeViewPeak();
            flash = jmax (in > envelope * 1.4f && in > 0.05f ? 1.0f : 0.0f, flash * 0.85f);
            envelope = jmax (in, envelope * 0.9f);
            repaint();
        }

        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            drawCard (g, full, 10.0f);
            auto a = area();
            auto accent = proc.accent();
            auto cy = a.getCentreY();

            g.setColour (Colours::black.withAlpha (0.35f));
            g.fillRoundedRectangle (a, 6.0f);
            g.setColour (Colours::white.withAlpha (0.06f));
            g.drawHorizontalLine ((int) cy, a.getX(), a.getRight());

            // The hit: a textured, mirrored waveform. Before: outline. After: filled.
            Path before, after;
            const int n = 260;
            Random rnd (11);
            std::vector<Point<float>> top, topAfter;
            for (int i = 0; i <= n; ++i)
            {
                auto t = (float) i / (float) n * span;
                auto x = a.getX() + a.getWidth() * (float) i / (float) n;
                auto tex = 0.7f + 0.3f * rnd.nextFloat();
                top.push_back ({ x, cy - hit (t) * tex * a.getHeight() * 0.44f });
                topAfter.push_back ({ x, cy - jmin (1.15f, hit (t) * gainAt (t)) * tex * a.getHeight() * 0.44f });
            }
            auto mirror = [&] (const std::vector<Point<float>>& pts)
            {
                Path p;
                p.startNewSubPath (pts.front());
                for (auto& q : pts) p.lineTo (q);
                for (auto it = pts.rbegin(); it != pts.rend(); ++it) p.lineTo (it->x, 2.0f * cy - it->y);
                p.closeSubPath();
                return p;
            };
            after = mirror (topAfter);
            before = mirror (top);
            g.setGradientFill (ColourGradient (accent.withAlpha (0.85f), a.getX(), 0.0f, accent.withAlpha (0.35f), a.getRight(), 0.0f, false));
            g.fillPath (after);
            g.setColour (Colours::white.withAlpha (0.45f));
            g.strokePath (before, PathStrokeType (1.0f));

            // Where attack turns into sustain
            auto tr = transition();
            auto xT = a.getX() + a.getWidth() * jlimit (0.0f, 1.0f, tr * 2.5f / span);
            float dashes[] = { 3.0f, 4.0f };
            g.setColour (dim().withAlpha (0.6f));
            g.drawDashedLine ({ xT, a.getY() + 6.0f, xT, a.getBottom() - 6.0f }, dashes, 2, 1.0f);

            // Handles
            for (auto which : { 0, 1 })
            {
                auto pt = handle (which);
                auto active = dragging == which || hover == which;
                g.setColour (accent.withAlpha (active ? 0.45f : 0.22f));
                g.fillEllipse (Rectangle<float> (26.0f, 26.0f).withCentre (pt));
                g.setColour (Colours::white);
                g.fillEllipse (Rectangle<float> (12.0f, 12.0f).withCentre (pt));
                g.setColour (Colours::black);
                g.drawEllipse (Rectangle<float> (12.0f, 12.0f).withCentre (pt), 1.0f);
                auto v = get (which == 0 ? "attack" : "sustain");
                g.setColour (text());
                g.setFont (mono (11.0f));
                g.drawText (String (which == 0 ? "ATTACK " : "SUSTAIN ") + (v > 0 ? "+" : "") + String (v, 1) + " dB",
                            Rectangle<float> (pt.x + 16.0f, pt.y - 22.0f, 150.0f, 14.0f), Justification::centredLeft);
            }

            // A hit light: flashes on each transient coming in
            auto led = Rectangle<float> (10.0f, 10.0f).withCentre ({ full.getRight() - 22.0f, full.getY() + 18.0f });
            g.setColour (accent.withAlpha (0.15f + 0.85f * flash));
            g.fillEllipse (led);
            if (flash > 0.1f) { g.setColour (accent.withAlpha (0.3f * flash)); g.fillEllipse (led.expanded (5.0f)); }
            g.setColour (dim());
            g.setFont (font (10.0f, true));
            g.drawText ("HIT", Rectangle<float> (40.0f, 14.0f).withRightX (led.getX() - 6.0f).withCentre ({ led.getX() - 26.0f, led.getCentreY() }), Justification::centredRight);
            g.drawText ("SHAPE", full.reduced (14.0f, 10.0f).removeFromTop (14.0f), Justification::centredLeft);
            drawHint (g, full.reduced (14.0f, 6.0f).removeFromBottom (14.0f), "Drag the dots up or down: the attack on the peak, the sustain on the tail.");
        }

        void mouseMove (const MouseEvent& e) override
        {
            auto h = hit (e.position);
            if (h != hover) { hover = h; repaint(); }
            setMouseCursor (h >= 0 ? MouseCursor::UpDownResizeCursor : MouseCursor::NormalCursor);
        }
        void mouseDown (const MouseEvent& e) override
        {
            dragging = hit (e.position);
            if (dragging < 0) dragging = e.position.x < handle (0).x + (handle (1).x - handle (0).x) * 0.5f ? 0 : 1;
            startY = e.position.y;
            startValue = get (dragging == 0 ? "attack" : "sustain");
            begin (dragging == 0 ? "attack" : "sustain");
        }
        void mouseDrag (const MouseEvent& e) override
        {
            if (dragging < 0) return;
            auto fine = e.mods.isShiftDown() ? 0.25f : 1.0f;
            set (dragging == 0 ? "attack" : "sustain", startValue + (startY - e.position.y) * 0.08f * fine);
        }
        void mouseUp (const MouseEvent&) override
        {
            if (dragging >= 0) end (dragging == 0 ? "attack" : "sustain");
            dragging = -1;
        }
        void mouseDoubleClick (const MouseEvent& e) override
        {
            auto which = hit (e.position);
            if (which < 0) return;
            if (auto* p = proc.param (which == 0 ? "attack" : "sustain")) { p->beginChangeGesture(); p->setValueNotifyingHost (p->getDefaultValue()); p->endChangeGesture(); }
        }

    private:
        static constexpr float span = 0.45f;   // seconds shown
        float envelope = 0, flash = 0, startY = 0, startValue = 0;
        int dragging = -1, hover = -1;

        Rectangle<float> area() const   { return getLocalBounds().toFloat().reduced (14.0f).withTrimmedTop (18.0f).withTrimmedBottom (16.0f); }
        float transition() const        { return 0.008f + 0.07f * (1.0f - get ("speed") / 100.0f); }
        static float hit (float t)      { return (1.0f - std::exp (-t / 0.0025f)) * std::exp (-t / 0.11f); }
        float gainAt (float t) const
        {
            auto w = std::exp (-t / transition());
            return Decibels::decibelsToGain (get ("attack") * w + get ("sustain") * (1.0f - w));
        }
        Point<float> handle (int which) const
        {
            auto a = area();
            auto t = which == 0 ? 0.008f : 0.22f;
            auto x = a.getX() + a.getWidth() * t / span;
            return { x, a.getCentreY() - jmin (1.15f, hit (t) * gainAt (t)) * a.getHeight() * 0.44f * 0.85f };
        }
        int hit (Point<float> p) const
        {
            for (int i = 0; i < 2; ++i) if (p.getDistanceFrom (handle (i)) < 16.0f) return i;
            return -1;
        }
    };
}
