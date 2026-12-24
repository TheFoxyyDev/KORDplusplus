#include "AutomationShapes.h"
#include "Views.h"

namespace mixchive
{
    using namespace juce;

    namespace autoshapes
    {
        String name (Shape s)
        {
            switch (s)
            {
                case Shape::rampUp:      return "Ramp up";
                case Shape::rampDown:    return "Ramp down";
                case Shape::upDown:      return "Full up & down";
                case Shape::downUp:      return "Full down & up";
                case Shape::swell:       return "Swell (riser)";
                case Shape::drop:        return "Drop (falloff)";
                case Shape::wobble:      return "Wobble";
                case Shape::triangle:    return "Triangle";
                case Shape::sawUp:       return "Saw up";
                case Shape::sawDown:     return "Saw down";
                case Shape::square:      return "Square";
                case Shape::gate:        return "Trance gate";
                case Shape::pump:        return "Sidechain pump";
                case Shape::randomSteps: return "Random steps";
            }
            return {};
        }

        bool repeats (Shape s)
        {
            return s == Shape::wobble || s == Shape::triangle || s == Shape::sawUp || s == Shape::sawDown
                || s == Shape::square || s == Shape::gate || s == Shape::pump || s == Shape::randomSteps;
        }

        // Points of one shape as (x in 0..1 of the length, y in 0..1, curve) with the number of cycles.
        struct P { double x; float y; float curve; };

        static std::vector<P> points (Shape s, int cycles, uint32 seed)
        {
            std::vector<P> out;
            auto n = jmax (1, cycles);
            Random rnd ((int64) seed);

            auto perCycle = [&] (auto&& fn)
            {
                for (int c = 0; c < n; ++c)
                    fn ((double) c / n, 1.0 / n);
            };

            switch (s)
            {
                case Shape::rampUp:   out = { { 0, 0, 0 }, { 1, 1, 0 } }; break;
                case Shape::rampDown: out = { { 0, 1, 0 }, { 1, 0, 0 } }; break;
                case Shape::upDown:   out = { { 0, 0, 0 }, { 0.5, 1, 0 }, { 1, 0, 0 } }; break;
                case Shape::downUp:   out = { { 0, 1, 0 }, { 0.5, 0, 0 }, { 1, 1, 0 } }; break;
                case Shape::swell:    out = { { 0, 0, 0.75f }, { 1, 1, 0 } }; break;
                case Shape::drop:     out = { { 0, 1, -0.75f }, { 1, 0, 0 } }; break;

                case Shape::wobble:
                    perCycle ([&] (double x0, double w)
                    {
                        for (int i = 0; i < 16; ++i)
                        {
                            auto f = i / 16.0;
                            out.push_back ({ x0 + f * w, (float) (0.5 - 0.5 * std::cos (f * MathConstants<double>::twoPi)), 0 });
                        }
                    });
                    out.push_back ({ 1, 0, 0 });
                    break;

                case Shape::triangle:
                    perCycle ([&] (double x0, double w) { out.push_back ({ x0, 0, 0 }); out.push_back ({ x0 + w * 0.5, 1, 0 }); });
                    out.push_back ({ 1, 0, 0 });
                    break;

                case Shape::sawUp:
                    perCycle ([&] (double x0, double w) { out.push_back ({ x0, 0, 0 }); out.push_back ({ x0 + w * 0.999, 1, 0 }); });
                    break;

                case Shape::sawDown:
                    perCycle ([&] (double x0, double w) { out.push_back ({ x0, 1, 0 }); out.push_back ({ x0 + w * 0.999, 0, 0 }); });
                    break;

                case Shape::square:
                    perCycle ([&] (double x0, double w)
                    {
                        out.push_back ({ x0, 1, 0 });            out.push_back ({ x0 + w * 0.499, 1, 0 });
                        out.push_back ({ x0 + w * 0.5, 0, 0 });  out.push_back ({ x0 + w * 0.999, 0, 0 });
                    });
                    break;

                case Shape::gate:   // short on, mostly off: the classic chopped pad
                    perCycle ([&] (double x0, double w)
                    {
                        out.push_back ({ x0, 1, 0 });             out.push_back ({ x0 + w * 0.399, 1, 0 });
                        out.push_back ({ x0 + w * 0.4, 0, 0 });   out.push_back ({ x0 + w * 0.999, 0, 0 });
                    });
                    break;

                case Shape::pump:   // ducks on the beat, comes back up with a curve
                    perCycle ([&] (double x0, double w)
                    {
                        out.push_back ({ x0, 0, -0.6f });
                        out.push_back ({ x0 + w * 0.6, 1, 0 });
                        out.push_back ({ x0 + w * 0.999, 1, 0 });
                    });
                    break;

                case Shape::randomSteps:
                    perCycle ([&] (double x0, double w)
                    {
                        auto v = rnd.nextFloat();
                        out.push_back ({ x0, v, 0 });
                        out.push_back ({ x0 + w * 0.999, v, 0 });
                    });
                    break;
            }
            return out;
        }

        static int cyclesFor (const Options& o)
        {
            if (! repeats (o.shape)) return 1;
            return jlimit (1, 512, roundToInt (o.lengthSeconds / jmax (0.01, o.cycleSeconds)));
        }

        int apply (te::AutomatableParameter& param, const Options& o)
        {
            if (o.lengthSeconds <= 0.0)
                return 0;

            auto& curve = param.getCurve();
            auto range = param.getValueRange();
            auto start = te::TimePosition::fromSeconds (jmax (0.0, o.startSeconds));
            auto end = te::TimePosition::fromSeconds (jmax (0.0, o.startSeconds) + o.lengthSeconds);

            if (o.replace)
                curve.removePointsInRegion (te::TimeRange (start, end + te::TimeDuration::fromSeconds (0.0005)));

            int added = 0;
            for (auto& p : points (o.shape, cyclesFor (o), o.seed))
            {
                auto norm = jlimit (0.0f, 1.0f, o.low + (o.high - o.low) * p.y);
                auto value = range.getStart() + norm * range.getLength();
                curve.addPoint (start + te::TimeDuration::fromSeconds (p.x * o.lengthSeconds), value, p.curve);
                ++added;
            }
            return added;
        }

        Path preview (Shape s, Rectangle<float> r)
        {
            Options o;
            o.shape = s;
            o.lengthSeconds = 1.0;
            o.cycleSeconds = 0.25;
            Path path;
            auto pts = points (s, cyclesFor (o), 7);
            for (size_t i = 0; i < pts.size(); ++i)
            {
                auto pt = Point<float> (r.getX() + (float) pts[i].x * r.getWidth(), r.getBottom() - pts[i].y * r.getHeight());
                if (i == 0) { path.startNewSubPath (pt); continue; }

                auto& prev = pts[i - 1];
                if (prev.curve != 0.0f)
                {
                    // Bend like Tracktion's curve: positive bows toward the end value late, negative early.
                    auto from = Point<float> (r.getX() + (float) prev.x * r.getWidth(), r.getBottom() - prev.y * r.getHeight());
                    auto c = prev.curve > 0 ? Point<float> (pt.x, from.y) : Point<float> (from.x, pt.y);
                    path.quadraticTo (from + (c - from) * std::abs (prev.curve) + (from + (pt - from) * 0.5f - from) * (1.0f - std::abs (prev.curve)), pt);
                }
                else
                {
                    path.lineTo (pt);
                }
            }
            return path;
        }
    }

    //==========================================================================
    namespace
    {
        using autoshapes::Shape;
        int lastLength = 5, lastRate = 3, lastShape = 6;   // remembered while KORD runs

        struct Tile : public Component
        {
            Tile (Shape s, std::function<void (Shape)> pick) : shape (s), onPick (std::move (pick))
            {
                setTooltip (autoshapes::name (s));
            }

            void setTooltip (const String& t) { tip = t; }

            void paint (Graphics& g) override
            {
                auto r = getLocalBounds().toFloat().reduced (1.0f);
                g.setColour (selected ? theme::accent.withAlpha (0.18f) : theme::bg);
                g.fillRoundedRectangle (r, 4.0f);
                g.setColour (selected ? theme::accent : (isMouseOver() ? theme::text.withAlpha (0.5f) : theme::line));
                g.drawRoundedRectangle (r, 4.0f, selected ? 1.6f : 1.0f);

                auto area = r.reduced (8.0f, 6.0f);
                auto label = area.removeFromBottom (13.0f);
                g.setColour (selected ? theme::accent : theme::text);
                g.strokePath (autoshapes::preview (shape, area.reduced (0.0f, 3.0f)), PathStrokeType (1.8f, PathStrokeType::curved, PathStrokeType::rounded));
                g.setColour (selected ? theme::text : theme::dim);
                g.setFont (theme::ui (10.0f, selected));
                g.drawText (autoshapes::name (shape), label, Justification::centred, true);
            }

            void mouseEnter (const MouseEvent&) override { repaint(); }
            void mouseExit (const MouseEvent&) override  { repaint(); }
            void mouseUp (const MouseEvent& e) override  { if (! e.mouseWasDraggedSinceMouseDown()) onPick (shape); }

            Shape shape;
            bool selected = false;
            String tip;
            std::function<void (Shape)> onPick;
        };

        class PresetPanel : public Component
        {
        public:
            PresetPanel (AppContext& c, te::AutomatableParameter::Ptr p, std::function<void()> applied)
                : ctx (c), param (std::move (p)), onApplied (std::move (applied))
            {
                for (int i = 0; i < autoshapes::numShapes; ++i)
                    addAndMakeVisible (tiles.add (new Tile ((Shape) i, [this] (Shape s) { pick (s); })));

                lengthBox.addItemList ({ "1 beat", "2 beats", "1 bar", "2 bars", "4 bars", "8 bars", "16 bars", "Loop range" }, 1);
                rateBox.addItemList ({ "1/32", "1/16", "1/8", "1/4 (beat)", "1/2", "1 bar", "2 bars" }, 1);
                lengthBox.setSelectedId (lastLength, dontSendNotification);
                rateBox.setSelectedId (lastRate, dontSendNotification);
                lengthBox.onChange = [this] { lastLength = lengthBox.getSelectedId(); };
                rateBox.onChange = [this] { lastRate = rateBox.getSelectedId(); };

                for (auto* s : { &lowSlider, &highSlider })
                {
                    s->setSliderStyle (Slider::LinearHorizontal);
                    s->setTextBoxStyle (Slider::TextBoxRight, false, 44, 18);
                    s->setRange (0.0, 100.0, 1.0);
                    s->setTextValueSuffix ("%");
                    theme::dragOnly (*s);
                    addAndMakeVisible (s);
                }
                lowSlider.setValue (0.0, dontSendNotification);
                highSlider.setValue (100.0, dontSendNotification);
                lowSlider.onValueChange = [this] { if (lowSlider.getValue() > highSlider.getValue()) highSlider.setValue (lowSlider.getValue()); };
                highSlider.onValueChange = [this] { if (highSlider.getValue() < lowSlider.getValue()) lowSlider.setValue (highSlider.getValue()); };

                startBox.addItemList ({ "Playhead (to the bar)", "Playhead (exact)", "Start of loop" }, 1);
                startBox.setSelectedId (1, dontSendNotification);

                apply.onClick = [this] { doApply(); };
                for (auto* c2 : std::initializer_list<Component*> { &lengthBox, &rateBox, &startBox, &apply })
                    addAndMakeVisible (c2);

                pick ((Shape) jlimit (0, autoshapes::numShapes - 1, lastShape));
                setSize (4 * 104 + 24, 380);
            }

            void paint (Graphics& g) override
            {
                g.fillAll (theme::panel);
                g.setColour (theme::text);
                g.setFont (theme::ui (14.0f, true));
                g.drawText ("Automation preset", 12, 8, getWidth() - 24, 18, Justification::centredLeft);
                g.setColour (theme::dim);
                g.setFont (theme::ui (11.0f));
                g.drawText (targetName(), 12, 26, getWidth() - 24, 16, Justification::centredLeft, true);

                g.setFont (theme::ui (11.0f, true));
                auto label = [&] (Component& c2, const String& s) { g.drawText (s, 12, c2.getY(), 70, c2.getHeight(), Justification::centredLeft); };
                label (lengthBox, "Length");
                label (rateBox, "Repeat every");
                label (startBox, "Starts at");
                label (lowSlider, "Low");
                label (highSlider, "High");
                if (! autoshapes::repeats (current))
                {
                    g.setColour (theme::dim.withAlpha (0.6f));
                    g.setFont (theme::ui (10.0f));
                    g.drawText ("(one move over the length)", rateBox.getBounds().translated (0, 0), Justification::centredRight);
                }
            }

            void resized() override
            {
                int x0 = 12, y = 50, tw = 104, th = 58;
                for (int i = 0; i < tiles.size(); ++i)
                    tiles[i]->setBounds (x0 + (i % 4) * tw, y + (i / 4) * th, tw - 4, th - 4);
                y += ((tiles.size() + 3) / 4) * th + 10;
                auto row = [&] (Component& c2) { c2.setBounds (96, y, getWidth() - 108, 22); y += 28; };
                row (lengthBox);
                row (rateBox);
                row (startBox);
                row (lowSlider);
                row (highSlider);
                apply.setBounds (getWidth() - 132, getHeight() - 34, 120, 26);
            }

        private:
            String targetName() const
            {
                if (param == nullptr) return {};
                String s;
                if (auto* p = param->getPlugin()) s << p->getName() << ": ";
                s << param->getParameterName();
                if (auto* t = param->getTrack()) s << "  on " << t->getName();
                return s;
            }

            void pick (Shape s)
            {
                current = s;
                lastShape = (int) s;
                for (auto* t : tiles) { t->selected = t->shape == s; t->repaint(); }
                rateBox.setEnabled (autoshapes::repeats (s));
                repaint();
            }

            double beat() const { return 60.0 / jmax (20.0, ctx.session.getBpm()); }

            void doApply()
            {
                if (param == nullptr) return;
                auto& transport = ctx.session.getEdit().getTransport();
                auto loop = transport.getLoopRange();

                autoshapes::Options o;
                o.shape = current;
                o.low = (float) lowSlider.getValue() / 100.0f;
                o.high = (float) highSlider.getValue() / 100.0f;
                o.seed = (uint32) Time::getMillisecondCounter();

                const double lengths[] = { 1, 2, 4, 8, 16, 32, 64 };
                auto li = lengthBox.getSelectedId();
                o.lengthSeconds = li >= 1 && li <= 7 ? lengths[li - 1] * beat() : loop.getLength().inSeconds();

                const double rates[] = { 0.125, 0.25, 0.5, 1, 2, 4, 8 };
                auto ri = jlimit (1, 7, rateBox.getSelectedId());
                o.cycleSeconds = rates[ri - 1] * beat();

                auto pos = transport.getPosition().inSeconds();
                switch (startBox.getSelectedId())
                {
                    case 2:  o.startSeconds = pos; break;
                    case 3:  o.startSeconds = loop.getStart().inSeconds(); break;
                    default: o.startSeconds = std::floor (pos / (4.0 * beat()) + 1.0e-6) * 4.0 * beat(); break;
                }
                if (li == 8)
                    o.startSeconds = loop.getStart().inSeconds();

                if (o.lengthSeconds < 0.05)
                {
                    ctx.showMessage ("Set a loop range first, or pick a length in bars.");
                    return;
                }

                ctx.session.beginAction ("Automation preset: " + autoshapes::name (current));
                autoshapes::apply (*param, o);
                ctx.session.notifyChanged();
                ctx.showMessage (autoshapes::name (current) + " drawn on " + targetName() + ". Cmd+Z undoes it.");
                if (onApplied) onApplied();
                if (auto* box = findParentComponentOfClass<CallOutBox>())
                    box->dismiss();
            }

            AppContext& ctx;
            te::AutomatableParameter::Ptr param;
            std::function<void()> onApplied;
            OwnedArray<Tile> tiles;
            Shape current = Shape::wobble;
            ComboBox lengthBox, rateBox, startBox;
            Slider lowSlider, highSlider;
            TextButton apply { "Draw it" };
        };
    }

    void showAutomationPresets (AppContext& ctx, te::AutomatableParameter::Ptr param, Component& anchor, std::function<void()> onApplied)
    {
        if (param == nullptr)
            return;
        auto panel = std::make_unique<PresetPanel> (ctx, std::move (param), std::move (onApplied));
        CallOutBox::launchAsynchronously (std::move (panel), anchor.getScreenBounds(), nullptr);
    }
}
