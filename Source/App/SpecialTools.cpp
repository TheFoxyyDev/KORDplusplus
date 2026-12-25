#include "FitWindow.h"
#include "SpecialTools.h"
#include "AudioHelpers.h"

namespace mixchive
{
    using namespace juce;

    namespace specialtools
    {
        static File writeWav (const File& file, const AudioBuffer<float>& audio, double sr)
        {
            WavAudioFormat wav;
            std::unique_ptr<OutputStream> os (file.createOutputStream());
            if (os == nullptr) return {};
            std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (os.get(), sr, (unsigned int) audio.getNumChannels(), 24, {}, 0));
            if (w == nullptr) return {};
            os.release();
            return w->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()) ? file : File();
        }
    }

    //==============================================================================
    namespace
    {
        using namespace specialtools;

        // Plays the effect (and the line after it) through KORD's audio device, next to the session.
        struct Player final : public AudioIODeviceCallback
        {
            void play (std::shared_ptr<const AudioBuffer<float>> b, double rate)
            {
                const SpinLock::ScopedLockType sl (lock);
                buffer = std::move (b); sourceRate = rate; pos = 0; playing = true;
            }
            // New audio at the same spot: a loop you're changing while it runs
            void swap (std::shared_ptr<const AudioBuffer<float>> b)   { const SpinLock::ScopedLockType sl (lock); std::swap (buffer, b); }
            // A pad: plays right away, over the loop, and cuts off the pad before it
            void hit (std::shared_ptr<const AudioBuffer<float>> b, double rate)
            { const SpinLock::ScopedLockType sl (lock); std::swap (shot, b); shotRate = rate; shotPos = 0; }
            void stop()   { playing = false; }

            void audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int numOut, int n, const AudioIODeviceCallbackContext&) override
            {
                for (int c = 0; c < numOut; ++c) if (out[c] != nullptr) FloatVectorOperations::clear (out[c], n);
                const SpinLock::ScopedTryLockType sl (lock);
                if (! sl.isLocked()) return;
                if (shot != nullptr)
                {
                    auto step = shotRate / jmax (1.0, deviceRate);
                    for (int i = 0; i < n && shotPos < shot->getNumSamples() - 1; ++i, shotPos += step)
                    {
                        auto i0 = (int) shotPos; auto f = (float) (shotPos - i0);
                        for (int c = 0; c < jmin (2, numOut); ++c)
                            if (out[c] != nullptr) out[c][i] += shot->getSample (c, i0) * (1.0f - f) + shot->getSample (c, i0 + 1) * f;
                    }
                }
                if (! playing || buffer == nullptr) return;
                auto& b = *buffer;
                auto step = sourceRate / jmax (1.0, deviceRate);
                auto p = pos.load();
                for (int i = 0; i < n; ++i)
                {
                    auto i0 = (int) p;
                    if (i0 >= b.getNumSamples() - 1)
                    {
                        if (! loop) { playing = false; break; }
                        p = std::fmod (p, (double) jmax (1, b.getNumSamples() - 1)); i0 = (int) p;
                    }
                    auto f = (float) (p - i0);
                    for (int c = 0; c < jmin (2, numOut); ++c)
                        if (out[c] != nullptr)
                        {
                            auto a = b.getSample (c, i0), z = b.getSample (c, i0 + 1);
                            out[c][i] += a + f * (z - a);
                        }
                    p += step;
                }
                pos = p;
            }
            void audioDeviceAboutToStart (AudioIODevice* d) override   { deviceRate = d->getCurrentSampleRate(); }
            void audioDeviceStopped() override {}

            SpinLock lock;
            std::shared_ptr<const AudioBuffer<float>> buffer, shot;
            std::atomic<bool> loop { false };
            double shotRate = 48000, shotPos = 1.0e12;
            std::atomic<bool> playing { false };
            std::atomic<double> pos { 0 };
            double sourceRate = 48000, deviceRate = 48000;
        };

        struct Peaks
        {
            std::vector<float> hi;
            void make (const AudioBuffer<float>& a, int from, int length, int columns)
            {
                hi.assign ((size_t) jmax (1, columns), 0.0f);
                for (int i = 0; i < columns; ++i)
                {
                    auto x0 = from + (int) ((int64) length * i / columns), x1 = from + (int) ((int64) length * (i + 1) / columns);
                    x0 = jlimit (0, a.getNumSamples(), x0); x1 = jlimit (x0, a.getNumSamples(), jmax (x1, x0 + 1));
                    if (x1 > x0) hi[(size_t) i] = a.getMagnitude (x0, x1 - x0);
                }
            }
        };

        // The screen: LED columns on black glass. The effect glows, the vocal around it is dim.
        struct Screen final : public Component
        {
            Peaks effect, vocal;
            double effectSeconds = 1, totalSeconds = 2, effectAt = 0, lineAt = 1, beat = 0.5, head = -1;
            String title, info, empty;
            bool busy = false;
            Colour colour { 0xff4fe3c1 };

            void paint (Graphics& g) override
            {
                auto r = getLocalBounds().toFloat();
                g.setColour (Colour (0xff030506));
                g.fillRoundedRectangle (r, 8.0f);
                auto in = r.reduced (12.0f, 0).withTrimmedTop (26.0f).withTrimmedBottom (22.0f);
                auto xOf = [&] (double t) { return in.getX() + (float) (t / jmax (0.01, totalSeconds)) * in.getWidth(); };

                if (empty.isNotEmpty())
                {
                    g.setColour (colour.withAlpha (0.8f));
                    g.setFont (theme::mono (13.0f));
                    g.drawFittedText (empty, getLocalBounds().reduced (30), Justification::centred, 4);
                    drawGlass (g, r);
                    return;
                }

                // Beat grid, counted from where the line starts
                for (int k = -64; k < 64; ++k)
                {
                    auto t = lineAt + k * beat;
                    if (t < -0.001 || t > totalSeconds) continue;
                    g.setColour (colour.withAlpha (k % 4 == 0 ? 0.2f : 0.09f));
                    g.fillRect (xOf (t), in.getY(), 1.0f, in.getHeight());
                }
                g.setColour (colour.withAlpha (0.16f));
                g.fillRect (in.getX(), in.getCentreY() - 0.5f, in.getWidth(), 1.0f);

                auto bars = [&] (const Peaks& p, double from, double length, float scale, Colour c, float alpha)
                {
                    const auto n = (int) p.hi.size();
                    if (n == 0 || scale <= 0) return;
                    constexpr float col = 4.0f, cell = 4.0f;
                    auto x0 = xOf (from), x1 = xOf (from + length);
                    for (float x = x0; x < x1 - 1.0f; x += col)
                    {
                        auto i0 = jlimit (0, n - 1, (int) ((x - x0) / jmax (1.0f, x1 - x0) * (float) n));
                        auto i1 = jlimit (i0, n - 1, (int) ((x + col - x0) / jmax (1.0f, x1 - x0) * (float) n));
                        float v = 0; for (int i = i0; i <= i1; ++i) v = jmax (v, p.hi[(size_t) i]);
                        auto half = std::pow (jlimit (0.0f, 1.0f, v * scale), 0.7f) * in.getHeight() * 0.48f;
                        auto lit = head >= 0 && x <= xOf (head) ? 1.0f : 0.85f;
                        auto cells = jmax (1, (int) (half / cell));
                        for (int k = 0; k < cells; ++k)
                        {
                            auto up = (float) k / (float) jmax (1, (int) (in.getHeight() * 0.48f / cell));
                            g.setColour (c.interpolatedWith (Colours::white, up * 0.5f).withAlpha (alpha * lit));
                            g.fillRect (x, in.getCentreY() - (float) (k + 1) * cell + 1.0f, col - 1.0f, cell - 1.0f);
                            g.setColour (c.withAlpha (alpha * lit * 0.55f));
                            g.fillRect (x, in.getCentreY() + (float) k * cell + 1.0f, col - 1.0f, cell - 1.0f);
                        }
                    }
                };
                float top = 0.05f;
                for (auto v : effect.hi) top = jmax (top, v);
                for (auto v : vocal.hi) top = jmax (top, v);
                bars (vocal, 0, totalSeconds, 0.95f / top, Colour (0xff8a93a0), 0.42f);
                bars (effect, effectAt, effectSeconds, 0.95f / top, colour, 0.95f);

                // Where the line starts
                g.setColour (Colours::white.withAlpha (0.85f));
                auto lx = xOf (lineAt);
                g.fillRect (lx - 0.75f, in.getY() - 4.0f, 1.5f, in.getHeight() + 8.0f);
                g.setFont (theme::mono (10.0f));
                g.drawText ("LINE", Rectangle<float> (lx - 30, in.getBottom() + 4, 60, 13), Justification::centred);

                if (head >= 0)
                {
                    g.setColour (colour.withAlpha (0.25f));
                    g.fillRect (xOf (head) - 4.0f, in.getY(), 5.0f, in.getHeight());
                    g.setColour (Colours::white);
                    g.fillRect (xOf (head), in.getY(), 1.5f, in.getHeight());
                }

                g.setColour (colour);
                g.setFont (theme::mono (11.5f));
                g.drawText (title, r.reduced (12, 0).removeFromTop (26), Justification::centredLeft);
                g.setColour (colour.withAlpha (0.75f));
                g.drawText (busy ? String ("RENDERING") : info, r.reduced (12, 0).removeFromTop (26), Justification::centredRight);
                drawGlass (g, r);
            }

            void drawGlass (Graphics& g, Rectangle<float> r)
            {
                g.setColour (Colours::black.withAlpha (0.22f));
                for (float y = r.getY(); y < r.getBottom(); y += 3.0f) g.fillRect (r.getX(), y, r.getWidth(), 1.0f);
                g.setGradientFill (ColourGradient (Colours::white.withAlpha (0.05f), 0, r.getY(), Colours::transparentWhite, 0, r.getY() + r.getHeight() * 0.45f, false));
                g.fillRoundedRectangle (r, 8.0f);
                g.setColour (Colours::black);
                g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, 1.5f);
                g.setColour (Colours::white.withAlpha (0.07f));
                g.drawRoundedRectangle (r.reduced (1.5f), 7.0f, 1.0f);
            }
        };

        // The source clip, small: click or drag to say where the line (or the slice) starts.
        struct Source final : public Component, public SettableTooltipClient
        {
            Peaks peaks;
            double seconds = 0, mark = 0, length = 0.4;
            Colour colour { 0xff4fe3c1 };
            std::vector<double> cuts;   // slices (vocal chops)
            std::function<void()> onMark;
            Source() { setMouseCursor (MouseCursor::LeftRightResizeCursor); setTooltip ("Your vocal clip. Click or drag to where the line starts."); }

            void paint (Graphics& g) override
            {
                auto r = getLocalBounds().toFloat();
                g.setColour (theme::bg.darker (0.4f));
                g.fillRoundedRectangle (r, 6.0f);
                if (seconds > 0)
                {
                    auto in = r.reduced (6, 5);
                    float top = 0.02f; for (auto v : peaks.hi) top = jmax (top, v);
                    auto x = in.getX() + (float) (mark / seconds) * in.getWidth();
                    auto w = jmax (2.0f, (float) (length / seconds) * in.getWidth());
                    g.setColour (colour.withAlpha (0.2f));
                    g.fillRect (Rectangle<float> (x, in.getY(), w, in.getHeight()).getIntersection (in));
                    for (size_t i = 0; i < peaks.hi.size(); ++i)
                    {
                        auto px = in.getX() + in.getWidth() * (float) i / (float) peaks.hi.size();
                        auto h = jmax (1.0f, peaks.hi[i] / top * in.getHeight());
                        g.setColour (px >= x && px <= x + w ? colour : theme::dim.withAlpha (0.55f));
                        g.fillRect (px, in.getCentreY() - h * 0.5f, 1.0f, h);
                    }
                    g.setColour (colour.brighter (0.4f));
                    for (auto t : cuts) g.fillRect (in.getX() + (float) (t / seconds) * in.getWidth(), in.getY() - 2, 1.0f, in.getHeight() + 4);
                    g.setColour (Colours::white);
                    g.fillRect (x - 0.75f, in.getY() - 3, 1.5f, in.getHeight() + 6);
                }
                g.setColour (theme::line);
                g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.0f);
            }
            void mouseDown (const MouseEvent& e) override { mouseDrag (e); }
            void mouseDrag (const MouseEvent& e) override
            {
                if (seconds <= 0) return;
                mark = jlimit (0.0, jmax (0.0, seconds - 0.03), (e.x - 6.0) / jmax (1.0, getWidth() - 12.0) * seconds);
                repaint();
                if (onMark) onMark();
            }
        };

        struct Knob final : public Component
        {
            Slider slider { Slider::RotaryHorizontalVerticalDrag, Slider::NoTextBox };
            Param param;
            Knob (const Param& p, Colour c, std::function<void (double)> changed) : param (p)
            {
                slider.setRange (p.lo, p.hi, p.unit == Unit::count ? 1.0 : 0.0);
                if (p.mid > p.lo) slider.setSkewFactorFromMidPoint (p.mid);
                slider.setValue (p.def, dontSendNotification);
                slider.setDoubleClickReturnValue (true, p.def);
                slider.setColour (Slider::rotarySliderFillColourId, c);
                slider.setTooltip (p.tip);
                theme::dragOnly (slider);
                slider.getProperties().set ("fromStart", ! approximatelyEqual (p.lo, -p.hi));   // pitch and build light up from the middle
                slider.onValueChange = [this, changed] { repaint(); changed (slider.getValue()); };
                addAndMakeVisible (slider);
            }
            void set (double v)      { slider.setValue (v, dontSendNotification); repaint(); }
            void resized() override  { slider.setBounds (getLocalBounds().withTrimmedTop (15).withTrimmedBottom (16)); }
            void paint (Graphics& g) override
            {
                g.setColour (theme::dim);
                g.setFont (theme::ui (11.0f, true));
                g.drawText (param.name, getLocalBounds().removeFromTop (15), Justification::centred);
                g.setColour (theme::text);
                g.setFont (theme::mono (11.0f));
                g.drawText (format (param.unit, slider.getValue()), getLocalBounds().removeFromBottom (15), Justification::centred);
            }
        };

        // A row of choices, one lit.
        struct ChoiceRow final : public Component, public SettableTooltipClient
        {
            StringArray items; int selected = 0; String label; Colour colour; std::function<void (int)> onPick;
            ChoiceRow (const String& l, StringArray i, int s, Colour c, const String& tip, std::function<void (int)> f)
                : items (std::move (i)), selected (s), label (l), colour (c), onPick (std::move (f)) { setTooltip (tip); setMouseCursor (MouseCursor::PointingHandCursor); }
            Rectangle<int> area() const { return getLocalBounds().withTrimmedLeft (label.isEmpty() ? 0 : 62); }
            void paint (Graphics& g) override
            {
                g.setColour (theme::dim);
                g.setFont (theme::ui (11.5f, true));
                g.drawText (label, getLocalBounds(), Justification::centredLeft);
                auto a = area().toFloat();
                g.setColour (theme::bg.darker (0.4f));
                g.fillRoundedRectangle (a, 5.0f);
                auto w = a.getWidth() / (float) items.size();
                for (int i = 0; i < items.size(); ++i)
                {
                    auto cell = a.withX (a.getX() + w * (float) i).withWidth (w).reduced (2.0f);
                    if (i == selected)
                    {
                        g.setColour (colour.withAlpha (0.22f)); g.fillRoundedRectangle (cell, 4.0f);
                        g.setColour (colour.withAlpha (0.8f));  g.drawRoundedRectangle (cell.reduced (0.5f), 4.0f, 1.0f);
                    }
                    g.setColour (i == selected ? theme::text : theme::dim);
                    g.setFont (theme::ui (11.5f, i == selected));
                    g.drawFittedText (items[i], cell.toNearestInt(), Justification::centred, 1, 0.8f);
                }
                g.setColour (theme::line);
                g.drawRoundedRectangle (a.reduced (0.5f), 5.0f, 1.0f);
            }
            void mouseDown (const MouseEvent& e) override
            {
                auto a = area();
                if (! a.contains (e.getPosition())) return;
                selected = jlimit (0, items.size() - 1, (e.x - a.getX()) * items.size() / jmax (1, a.getWidth()));
                repaint();
                onPick (selected);
            }
        };

        // Vocal chops: eight pads and their steps. Click a pad (or its key) to hear it, click steps to place it.
        struct PadGrid final : public Component, public SettableTooltipClient
        {
            static constexpr int side = 132;
            Values* values = nullptr;
            std::vector<Peaks> shapes { (size_t) numPads };
            Colour colour; String empty;
            std::array<float, numPads> glow {};
            double head = -1;   // 0..1 through the pattern
            bool busy = false, recording = false;
            std::function<void (int)> onPad;
            std::function<void()> onEdit;
            bool painting = false, paintOn = false;

            PadGrid() { setMouseCursor (MouseCursor::PointingHandCursor); setTooltip ("Click a pad to hear it, right-click to tune it. Click or drag over the steps to place it."); }
            float rowH() const { return (float) getHeight() / (float) numPads; }
            int steps() const  { return chopSteps (*values); }

            void paint (Graphics& g) override
            {
                auto r = getLocalBounds().toFloat();
                g.setColour (Colour (0xff030506));
                g.fillRoundedRectangle (r, 8.0f);
                auto h = rowH();
                auto n = steps();
                auto gw = (r.getWidth() - (float) side - 10.0f) / (float) n;
                static const char keys[] = "ASDFGHJK";
                for (int p = 0; p < numPads; ++p)
                {
                    auto row = Rectangle<float> (0, h * (float) p, r.getWidth(), h);
                    auto tone = colour.withRotatedHue ((float) p * 0.035f);
                    auto pad = row.removeFromLeft ((float) side).reduced (6.0f, 3.0f);
                    g.setGradientFill (ColourGradient (Colour (0xff25272c).interpolatedWith (tone, 0.12f + 0.6f * glow[(size_t) p]), 0, pad.getY(), Colour (0xff121316).interpolatedWith (tone, 0.6f * glow[(size_t) p]), 0, pad.getBottom(), false));
                    g.fillRoundedRectangle (pad, 5.0f);
                    g.setColour (tone.withAlpha (0.35f + 0.65f * glow[(size_t) p]));
                    g.drawRoundedRectangle (pad.reduced (0.5f), 5.0f, 1.0f);
                    auto in = pad.reduced (7.0f, 3.0f);
                    g.setColour (theme::text);
                    g.setFont (theme::mono (12.0f));
                    g.drawText (String::charToString (keys[p]), in.removeFromLeft (14), Justification::centredLeft);
                    auto st = roundToInt ((*values)[padPitchId (p)]);
                    if (st != 0)
                    {
                        g.setColour (tone);
                        g.setFont (theme::mono (10.0f));
                        g.drawText ((st > 0 ? "+" : "") + String (st), in.removeFromRight (24), Justification::centredRight);
                    }
                    auto& hi = shapes[(size_t) p].hi;
                    float top = 0.02f; for (auto v : hi) top = jmax (top, v);
                    g.setColour (tone);
                    for (int x = 0; x < (int) in.getWidth(); x += 3)
                        if (! hi.empty())
                        {
                            auto v = hi[(size_t) jmin ((int) hi.size() - 1, (int) ((float) x / in.getWidth() * (float) hi.size()))] / top * in.getHeight() * 0.85f;
                            g.fillRect (in.getX() + (float) x, in.getCentreY() - jmax (1.0f, v) * 0.5f, 2.0f, jmax (1.0f, v));
                        }
                    for (int s = 0; s < n; ++s)
                    {
                        auto cell = Rectangle<float> ((float) side + gw * (float) s, row.getY(), gw, h).reduced (n > 16 ? 1.0f : 2.0f, 3.0f);
                        auto on = stepOn (*values, p, s);
                        auto now = head >= 0 && (int) (head * n) == s;
                        g.setColour (on ? tone.brighter (now ? 0.7f : 0.0f) : Colours::white.withAlpha (now ? 0.16f : s / 4 % 2 == 0 ? 0.075f : 0.04f));
                        g.fillRoundedRectangle (cell, 3.0f);
                        if (on) { g.setColour (Colours::white.withAlpha (0.35f)); g.drawLine (cell.getX() + 3, cell.getY() + 1, cell.getRight() - 3, cell.getY() + 1, 1.0f); }
                    }
                }
                if (head >= 0)
                {
                    g.setColour (recording ? theme::bad : Colours::white);
                    g.fillRect ((float) side + (float) head * gw * (float) n, 2.0f, 1.5f, r.getHeight() - 4.0f);
                }
                if (empty.isNotEmpty())
                {
                    g.setColour (Colour (0xe0030506)); g.fillRoundedRectangle (r, 8.0f);
                    g.setColour (colour); g.setFont (theme::mono (13.0f));
                    g.drawFittedText (empty, getLocalBounds().reduced (30), Justification::centred, 4);
                }
                g.setColour (recording ? theme::bad : Colours::black);
                g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, 1.5f);
            }

            std::pair<int, int> at (Point<int> p) const   // pad, step (-1: the pad itself)
            {
                auto pad = jlimit (0, numPads - 1, (int) ((float) p.y / rowH()));
                if (p.x < side) return { pad, -1 };
                return { pad, jlimit (0, steps() - 1, (int) ((float) (p.x - side) / ((float) getWidth() - (float) side - 10.0f) * (float) steps())) };
            }
            void mouseDown (const MouseEvent& e) override
            {
                if (empty.isNotEmpty()) return;
                auto [pad, step] = at (e.getPosition());
                painting = false;
                if (step < 0)
                {
                    if (e.mods.isPopupMenu()) { tune (pad); return; }
                    onPad (pad);
                    return;
                }
                painting = true;
                paintOn = ! stepOn (*values, pad, step);
                setStep (*values, pad, step, paintOn);
                if (paintOn && head < 0) onPad (pad);
                repaint(); onEdit();
            }
            void mouseDrag (const MouseEvent& e) override
            {
                if (! painting) return;
                auto [pad, step] = at (e.getPosition());
                if (step < 0 || stepOn (*values, pad, step) == paintOn) return;
                setStep (*values, pad, step, paintOn);
                repaint(); onEdit();
            }
            void tune (int pad)
            {
                PopupMenu m;
                m.addSectionHeader ("Tune this pad");
                auto now = roundToInt ((*values)[padPitchId (pad)]);
                for (int st = 12; st >= -12; --st) m.addItem (100 + st, st == 0 ? String ("As cut") : (st > 0 ? "+" : "") + String (st) + " st", true, st == now);
                m.showMenuAsync (PopupMenu::Options().withMousePosition(), [safe = SafePointer<PadGrid> (this), pad] (int r)
                {
                    if (safe == nullptr || r == 0) return;
                    (*safe->values)[padPitchId (pad)] = r - 100;
                    safe->onEdit();
                });
            }
        };

        // Press and drag: the rendered effect goes along as an audio file.
        struct DragChip final : public Component, public SettableTooltipClient
        {
            std::function<File()> makeFile; Colour colour; bool dragging = false;
            DragChip() { setMouseCursor (MouseCursor::DraggingHandCursor); setTooltip ("Drag this onto a track in the playlist (or an empty spot for a new track). Near its line it snaps into time."); }
            void paint (Graphics& g) override
            {
                auto r = getLocalBounds().toFloat().reduced (1.0f);
                g.setColour (colour.withAlpha (isMouseOver() ? 0.26f : 0.15f));
                g.fillRoundedRectangle (r, 6.0f);
                Path p; p.addRoundedRectangle (r, 6.0f);
                float dash[] = { 5.0f, 3.0f };
                Path dashed; PathStrokeType (1.3f).createDashedStroke (dashed, p, dash, 2);
                g.setColour (colour); g.fillPath (dashed);
                for (int i = 0; i < 6; ++i) g.fillEllipse (r.getX() + 12.0f + (float) (i % 2) * 5.0f, r.getCentreY() - 7.0f + (float) (i / 2) * 5.5f, 2.6f, 2.6f);
                g.setColour (theme::text);
                g.setFont (theme::ui (13.0f, true));
                g.drawText ("Drag to the playlist", r.withTrimmedLeft (28), Justification::centred);
            }
            void mouseEnter (const MouseEvent&) override { repaint(); }
            void mouseExit (const MouseEvent&) override  { repaint(); }
            void mouseUp (const MouseEvent&) override    { dragging = false; }
            void mouseDrag (const MouseEvent& e) override
            {
                if (dragging || e.getDistanceFromDragStart() < 5 || ! makeFile) return;
                dragging = true;
                if (auto f = makeFile(); f.existsAsFile())
                    DragAndDropContainer::performExternalDragDropOfFiles ({ f.getFullPathName() }, false, this, [safe = SafePointer<DragChip> (this)] { if (safe != nullptr) safe->dragging = false; });
            }
        };

        //==========================================================================
        struct Panel final : public Component, private Timer
        {
            Panel (AppContext& c, SpecialTool k) : ctx (c), tool (toolFor (k)), colour (tool.colour), chops (k == SpecialTool::chops)
            {
                setLookAndFeel (&LookAndFeel::getDefaultLookAndFeel());
                setWantsKeyboardFocus (true);
                values = defaults (tool);
                screen.colour = source.colour = drag.colour = pads.colour = colour;
                pads.values = &values;
                pads.onPad = [this] (int p) { hitPad (p); };
                pads.onEdit = [this] { changed(); };
                addAndMakeVisible (chops ? (Component&) pads : (Component&) screen);
                for (auto* x : std::initializer_list<Component*> { &source, &drag, &play, &with, &place, &useClip, &presetButton, &diceButton }) addAndMakeVisible (x);
                for (auto* b : { &play, &with, &place, &useClip, &presetButton, &diceButton, &record }) b->setWantsKeyboardFocus (false);
                source.onMark = [this] { changed(); };
                useClip.setButtonText ("Use selected clip");
                useClip.setTooltip ("Click a vocal clip in the playlist, then this.");
                useClip.onClick = [this] { takeClip(); };
                play.setButtonText ("Play");
                play.setTooltip ("Space plays and stops");
                play.onClick = [this] { togglePlay(); };
                with.setButtonText (chops ? "With a click" : "With the vocal");
                with.setClickingTogglesState (true);
                with.setToggleState (! chops, dontSendNotification);
                with.setColour (TextButton::buttonOnColourId, colour.withAlpha (0.5f));
                with.setTooltip (chops ? "A metronome under the pattern" : "Play the effect together with the line it belongs to, or on its own.");
                with.onClick = [this] { if (player.playing && result != nullptr) player.swap (mixdown()); };
                place.setColour (TextButton::buttonColourId, colour.darker (0.75f));
                place.onClick = [this] { placeIt(); };
                presetButton.setButtonText ("Presets");
                presetButton.setTooltip ("Ready-made settings, and your own");
                presetButton.onClick = [this] { showPresets(); };
                diceButton.setButtonText ("Surprise me");
                diceButton.setTooltip ("Random settings that still stay in time");
                diceButton.onClick = [this] { use (dice (tool, random), "Surprise"); };
                if (chops)
                {
                    addAndMakeVisible (record);
                    record.setButtonText ("Record pads");
                    record.setClickingTogglesState (true);
                    record.setColour (TextButton::buttonOnColourId, theme::bad);
                    record.setTooltip ("The pattern loops with a click. Play A S D F G H J K and every hit lands on the nearest step.");
                    record.onClick = [this] { setRecording (record.getToggleState()); };
                }
                drag.makeFile = [this] { return writeFile(); };

                for (auto& p : tool.params)
                    addAndMakeVisible (knobs.add (new Knob (p, colour, [this, id = p.id] (double v) { values[id] = v; changed(); })));
                for (auto& ch : tool.choices)
                    addAndMakeVisible (choices.add (new ChoiceRow (ch.label, ch.items, ch.def, colour, ch.tip, [this, id = ch.id] (int i) { values[id] = i; changed(); })));

                auto rows = (choices.size() + 1) / 2;
                setSize (800, (chops ? 540 : 440) + rows * 34);
                startTimerHz (30);
            }

            ~Panel() override
            {
                stopTimer();
                stop();
                pool.removeAllJobs (true, 20000);
                if (callbackOn) ctx.engine.getDeviceManager().deviceManager.removeAudioCallback (&player);
                setLookAndFeel (nullptr);
            }

            //== Source ===============================================================
            void takeClip()
            {
                te::Clip::Ptr c;
                if (ctx.session.selectedClip) c = ctx.session.selectedClip();
                auto head = ctx.session.getEdit().getTransport().getPosition().inSeconds();
                auto usable = [] (te::Clip* x) { return dynamic_cast<te::WaveAudioClip*> (x) != nullptr; };
                if (! usable (c.get()))
                {
                    // Nothing selected: the clip at (or the first after) the playhead on the selected track.
                    c = nullptr;
                    if (auto* t = dynamic_cast<te::AudioTrack*> (ctx.session.getSelected()); t != nullptr && ! ctx.session.isReturn (*t))
                        for (auto* x : t->getClips())
                            if (usable (x) && ! x->isMuted() && audiohelp::endOf (*x) > head + 0.05) { c = x; break; }
                }
                AudioBuffer<float> a; double rate = 0;
                if (c == nullptr || ! audiohelp::readClip (*c, audiohelp::startOf (*c), audiohelp::endOf (*c), a, rate))
                {
                    if (vocal == nullptr) { screen.empty = pads.empty = "Click a vocal clip in the playlist,\nthen press \"Use selected clip\"."; repaint(); }
                    else ctx.showMessage ("Click a vocal clip in the playlist first.");
                    refreshEnabled();
                    return;
                }
                clip = c;
                clipName = c->getName();
                auto start = audiohelp::startOf (*c);
                setAudio (std::move (a), rate, start, head > start + 0.02 && head < audiohelp::endOf (*c) - 0.05 ? head - start : -1.0);
            }

            void setAudio (AudioBuffer<float> a, double rate, double startsAt, double markAt)
            {
                stop();
                sr = rate; clipStart = startsAt;
                source.seconds = a.getNumSamples() / sr;
                lastMode = roundToInt (values.count ("mode") > 0 ? values["mode"] : 0.0);
                source.mark = markAt >= 0 ? markAt : (lastMode == 1 ? firstSound (a, sr) : defaultStart (tool.kind, a, sr, bpm())) / sr;
                source.peaks.make (a, 0, a.getNumSamples(), 760);
                vocal = std::make_shared<AudioBuffer<float>> (std::move (a));
                result = nullptr;
                screen.empty = pads.empty = {};
                changed();
            }

            //== Rendering ============================================================
            struct Rendered { Result out; std::vector<std::shared_ptr<AudioBuffer<float>>> voices; std::vector<Range<int>> slices; };
            struct Job { SpecialTool kind; std::shared_ptr<AudioBuffer<float>> vocal; double sr; int start; double bpm; int root; bool minor; Values values; };

            double bpm()   { return jmax (20.0, ctx.session.getBpm()); }
            Job jobNow()   { return { tool.kind, vocal, sr, roundToInt (source.mark * sr), bpm(), ctx.session.getKeyRoot(), ctx.session.isMinorKey(), values }; }

            static std::shared_ptr<Rendered> run (const Job& j)
            {
                auto r = std::make_shared<Rendered>();
                Input in { *j.vocal, j.sr, j.start, j.bpm, j.root, j.minor };
                if (j.kind == SpecialTool::chops)
                {
                    auto pads = chopVoices (in, j.values);
                    r->slices = chopSlices (in, j.values);
                    r->out.audio = chopPattern (pads, j.values, j.sr, j.bpm);
                    for (auto& p : pads) r->voices.push_back (std::make_shared<AudioBuffer<float>> (std::move (p)));
                }
                else r->out = specialtools::render (j.kind, in, j.values);
                return r;
            }

            void changed()
            {
                // A spin-up leads into the first word, a stop belongs to the last: the marker moves along with the switch.
                if (auto m = roundToInt (values.count ("mode") > 0 ? values["mode"] : 0.0); m != lastMode && vocal != nullptr)
                {
                    lastMode = m;
                    source.mark = (m == 1 ? firstSound (*vocal, sr) : defaultStart (tool.kind, *vocal, sr, bpm())) / sr;
                }
                source.length = sourceSeconds (tool.kind, values, bpm());
                source.repaint();
                ++wanted;
                file = File();
                if (vocal == nullptr) { refreshEnabled(); return; }
                dirtyTicks = 2;   // a moment after the last move of a knob
                screen.busy = true;
                screen.repaint();
                refreshEnabled();
            }

            void startRender()
            {
                pool.removeAllJobs (false, 0);   // waiting ones are out of date
                pool.addJob ([safe = SafePointer<Panel> (this), job = wanted, j = jobNow()]
                {
                    auto r = run (j);
                    MessageManager::callAsync ([safe, job, r] { if (safe != nullptr && job == safe->wanted) safe->rendered (r); });
                });
            }

            void renderNow()   { rendered (run (jobNow())); dirtyTicks = 0; }

            void rendered (std::shared_ptr<Rendered> r)
            {
                result = std::make_shared<AudioBuffer<float>> (std::move (r->out.audio));
                offset = r->out.offset; instead = r->out.instead;
                auto secs = result->getNumSamples() / sr;
                auto lead = jmax (0.2, 0.08 - offset);
                auto after = jmin (jmax (0.6, 2.0 * 60.0 / bpm()), jmax (0.3, source.seconds - source.mark));
                screen.effectSeconds = secs;
                screen.lineAt = lead;
                screen.effectAt = lead + offset;
                screen.totalSeconds = lead + jmax (after, offset + secs + 0.1);
                screen.beat = 60.0 / bpm();
                screen.effect.make (*result, 0, result->getNumSamples(), 700);
                // The vocal around it: silent before the clip, after it, and where the effect takes over
                AudioBuffer<float> around (1, jmax (1, roundToInt (screen.totalSeconds * sr)));
                around.clear();
                auto from = roundToInt ((source.mark - lead) * sr), at = roundToInt (screen.effectAt * sr);
                for (int i = 0; i < around.getNumSamples(); ++i)
                    if (from + i >= 0 && from + i < vocal->getNumSamples() && ! (instead && i >= at && i < at + result->getNumSamples()))
                        around.setSample (0, i, vocal->getSample (0, from + i));
                screen.vocal.make (around, 0, around.getNumSamples(), 700);
                screen.title = tool.name.toUpperCase() + "  " + clipName.toUpperCase().substring (0, 34);
                screen.info = String (secs, 2) + " s   " + String (bpm(), 1) + " BPM   " + (offset < 0 ? "ENDS " + timeText (lineTime()) : "STARTS " + timeText (lineTime() + offset));
                screen.busy = false;
                screen.repaint();
                if (chops)
                {
                    voices = std::move (r->voices);
                    source.cuts.clear();
                    for (size_t i = 0; i < r->slices.size(); ++i)
                    {
                        source.cuts.push_back (r->slices[i].getStart() / sr);
                        if (i < voices.size()) pads.shapes[i].make (*voices[i], 0, voices[i]->getNumSamples(), 90);
                    }
                    pads.repaint(); source.repaint();
                }
                refreshEnabled();
                if (playWhenReady) { playWhenReady = false; startPlaying(); }
                else if (chops && player.playing) player.swap (mixdown());   // the loop goes on with the change in it
            }

            double lineTime() const    { return clipStart + source.mark; }
            double effectTime() const  { return lineTime() + offset; }
            static String timeText (double t)
            {
                return String ((int) t / 60) + ":" + String ((int) t % 60).paddedLeft ('0', 2) + "." + String ((int) (t * 10) % 10);
            }

            //== Presets ==============================================================
            File presetFolder() const   { return paths::appSupport().getChildFile ("Special tools").getChildFile (tool.id); }

            void use (const Values& v, const String& name)
            {
                values = v;
                for (auto* k : knobs) k->set (values[k->param.id]);
                for (int i = 0; i < choices.size(); ++i) { choices[i]->selected = roundToInt (values[tool.choices[(size_t) i].id]); choices[i]->repaint(); }
                pads.repaint();
                presetButton.setButtonText (name.length() > 16 ? name.substring (0, 15) + "..." : name);
                if (! chops && vocal != nullptr && ! ctx.session.isRecording() && player.playing) playWhenReady = true;
                changed();
            }

            void showPresets()
            {
                auto files = presetFolder().findChildFiles (File::findFiles, false, "*.xml");
                files.sort();
                PopupMenu m;
                m.addItem (1, "Start over (default)");
                if (! tool.presets.empty()) m.addSectionHeader ("KORD");
                for (size_t i = 0; i < tool.presets.size(); ++i) m.addItem (100 + (int) i, tool.presets[i].name);
                m.addSectionHeader ("Yours");
                for (int i = 0; i < files.size(); ++i) m.addItem (1000 + i, files[i].getFileNameWithoutExtension());
                m.addItem (2, "Save these settings as a preset...");
                if (! files.isEmpty())
                {
                    PopupMenu del;
                    for (int i = 0; i < files.size(); ++i) del.addItem (5000 + i, files[i].getFileNameWithoutExtension());
                    m.addSubMenu ("Move a preset to the Trash", del);
                }
                m.showMenuAsync (PopupMenu::Options().withTargetComponent (&presetButton), [safe = SafePointer<Panel> (this), files] (int r)
                {
                    if (safe == nullptr || r == 0) return;
                    auto& t = safe->tool;
                    if (r == 1) { safe->use (defaults (t), "Presets"); return; }
                    if (r == 2) { safe->askToSave(); return; }
                    if (r >= 5000) { files[r - 5000].moveToTrash(); safe->ctx.showMessage ("Moved \"" + files[r - 5000].getFileNameWithoutExtension() + "\" to the Trash."); return; }
                    if (r >= 1000)
                    {
                        if (auto v = loadPreset (files[r - 1000], t)) safe->use (*v, files[r - 1000].getFileNameWithoutExtension());
                        else safe->ctx.showMessage ("That preset can't be read.");
                        return;
                    }
                    auto& p = t.presets[(size_t) (r - 100)];
                    auto v = defaults (t);
                    for (auto& [id, x] : p.values) v[id] = x;
                    safe->use (v, p.name);
                });
            }

            void askToSave()
            {
                auto* w = new AlertWindow ("Save preset", "You can use it in every song.", MessageBoxIconType::NoIcon);
                w->addTextEditor ("name", {}, "Name:");
                w->addButton ("Save", 1, KeyPress (KeyPress::returnKey));
                w->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
                w->enterModalState (true, ModalCallbackFunction::create ([safe = SafePointer<Panel> (this), w] (int r)
                {
                    if (r == 0 || safe == nullptr) return;
                    auto name = w->getTextEditorContents ("name").trim();
                    if (name.isEmpty()) return;
                    auto target = safe->presetFolder().getChildFile (File::createLegalFileName (name) + ".xml");
                    if (target.existsAsFile()) { safe->ctx.showMessage ("There's already a preset called \"" + name + "\". Pick another name, or move that one to the Trash first."); return; }
                    if (savePreset (safe->presetFolder(), name, safe->tool, safe->values))
                    {
                        safe->presetButton.setButtonText (name.length() > 16 ? name.substring (0, 15) + "..." : name);
                        safe->ctx.showMessage ("Saved preset \"" + name + "\".");
                    }
                    else safe->ctx.showMessage ("Couldn't save the preset.");
                }), true);
            }

            //== Listening ============================================================
            void togglePlay()
            {
                if (player.playing) { stop(); return; }
                if (vocal == nullptr) return;
                if (screen.busy) { playWhenReady = true; return; }
                startPlaying();
            }

            std::shared_ptr<AudioBuffer<float>> mixdown()
            {
                auto mix = std::make_shared<AudioBuffer<float>>();
                if (chops)   // the loop, with a click if you want one
                {
                    mix->makeCopyOf (*result);
                    if (with.getToggleState() || pads.recording)
                    {
                        auto beat = 60.0 / bpm() * sr;
                        for (int k = 0; k * beat < mix->getNumSamples(); ++k)
                            for (int i = 0; i < (int) (0.03 * sr); ++i)
                                if (auto n = (int) (k * beat) + i; n < mix->getNumSamples())
                                {
                                    auto s = 0.22f * (float) (std::sin (MathConstants<double>::twoPi * (k % 4 == 0 ? 1760.0 : 1180.0) * i / sr) * std::exp (-i / (0.006 * sr)));
                                    mix->addSample (0, n, s); mix->addSample (1, n, s);
                                }
                    }
                }
                else
                {
                    auto n = jmax (1, roundToInt (screen.totalSeconds * sr)), at = roundToInt (screen.effectAt * sr);
                    mix->setSize (2, n);
                    mix->clear();
                    if (with.getToggleState())
                    {
                        auto from = roundToInt ((source.mark - screen.lineAt) * sr);
                        for (int i = 0; i < n; ++i)
                        {
                            if (from + i < 0 || from + i >= vocal->getNumSamples()) continue;
                            if (instead && i >= at && i < at + result->getNumSamples()) continue;
                            for (int c = 0; c < 2; ++c) mix->setSample (c, i, vocal->getSample (jmin (c, vocal->getNumChannels() - 1), from + i));
                        }
                    }
                    for (int c = 0; c < 2; ++c)
                        if (auto len = jmin (result->getNumSamples(), n - at); len > 0) mix->addFrom (c, at, *result, c, 0, len);
                }
                auto peak = mix->getMagnitude (0, mix->getNumSamples());
                if (peak > 0.95f) mix->applyGain (0.95f / peak);
                return mix;
            }

            bool readyToSound()
            {
                if (ctx.session.isRecording()) { ctx.showMessage ("Stop recording first."); return false; }
                if (! callbackOn) { ctx.engine.getDeviceManager().deviceManager.addAudioCallback (&player); callbackOn = true; }
                return true;
            }

            void startPlaying()
            {
                if (vocal == nullptr || result == nullptr || ! readyToSound()) return;
                ctx.session.stopTransport();
                player.loop = chops;
                player.play (mixdown(), sr);
                play.setButtonText ("Stop");
            }

            void stop()
            {
                player.stop(); playWhenReady = false;
                if (pads.recording) { pads.recording = false; record.setToggleState (false, dontSendNotification); pads.repaint(); }
            }

            //== Pads =================================================================
            void setRecording (bool on)
            {
                if (on && (vocal == nullptr || ! readyToSound())) { record.setToggleState (false, dontSendNotification); return; }
                pads.recording = on;
                pads.repaint();
                grabKeyboardFocus();
                if (! on) { if (player.playing && result != nullptr) player.swap (mixdown()); return; }
                if (screen.busy || result == nullptr) playWhenReady = true; else startPlaying();
            }

            void hitPad (int p)
            {
                if (p < 0 || p >= (int) voices.size() || ! readyToSound()) return;
                auto g = Decibels::decibelsToGain ((float) values["level"]);
                auto v = std::make_shared<AudioBuffer<float>>(); v->makeCopyOf (*voices[(size_t) p]); v->applyGain (g);
                player.hit (v, sr);
                pads.glow[(size_t) p] = 1.0f;
                pads.repaint();
                if (pads.recording && player.playing)
                {
                    auto n = chopSteps (values);
                    auto step = roundToInt (player.pos.load() / jmax (1, result->getNumSamples()) * n) % n;
                    setStep (values, p, step, true);
                    changed();
                }
            }

            bool keyPressed (const KeyPress& k) override
            {
                if (k == KeyPress::spaceKey) { togglePlay(); return true; }
                if (! chops || k.getModifiers().isAnyModifierKeyDown()) return false;
                auto i = String ("ASDFGHJK").indexOfChar (CharacterFunctions::toUpperCase ((juce_wchar) k.getKeyCode()));
                if (i < 0) return false;
                if (! held[(size_t) i]) { held[(size_t) i] = true; hitPad (i); }   // holding a key doesn't repeat it
                return true;
            }
            bool keyStateChanged (bool) override
            {
                for (int i = 0; i < numPads; ++i)
                    if (held[(size_t) i] && ! KeyPress::isKeyCurrentlyDown ("ASDFGHJK"[i])) held[(size_t) i] = false;
                return false;
            }

            //== Into the song ========================================================
            File writeFile()
            {
                if (vocal == nullptr) return {};
                if (screen.busy || result == nullptr) renderNow();
                if (! file.existsAsFile())
                {
                    auto folder = ctx.session.audioFilesFolder();
                    folder.createDirectory();
                    file = specialtools::writeWav (folder.getNonexistentChildFile (File::createLegalFileName (clipName + " " + tool.name), ".wav", false), *result, sr);
                    if (file == File()) ctx.showMessage ("Couldn't write the audio file. Check the drive has space.");
                }
                ctx.session.dropHint = { file, jmax (0.0, effectTime()) };   // dropped near its line, it snaps to it
                return file;
            }

            void placeIt()
            {
                if (ctx.session.isRecording()) { ctx.showMessage ("Stop recording first."); return; }
                auto f = writeFile();
                if (f == File()) return;
                String message;
                auto ok = ctx.session.placeEffect (f, effectTime(), instead && clip != nullptr && clip->getClipTrack() != nullptr ? clip.get() : nullptr, message);
                ctx.showMessage (message);
                if (ok) { place.setButtonText ("Placed"); placedTicks = 45; }
            }

            void refreshEnabled()
            {
                auto has = vocal != nullptr;
                for (auto* c : std::initializer_list<Component*> { &play, &place, &drag, &diceButton, &record }) c->setEnabled (has);
                drag.setAlpha (has ? 1.0f : 0.4f);
                if (placedTicks == 0) place.setButtonText (instead ? "Put it in the vocal" : offset < 0 ? "Place before the line" : "Place it in the song");
            }

            void timerCallback() override
            {
                if (dirtyTicks > 0 && --dirtyTicks == 0) startRender();
                if (placedTicks > 0 && --placedTicks == 0) refreshEnabled();
                auto playing = player.playing.load();
                if (! playing && play.getButtonText() != "Play") play.setButtonText ("Play");
                if (chops)
                {
                    auto h = playing && result != nullptr ? player.pos.load() / jmax (1, result->getNumSamples()) : -1.0;
                    auto dirty = std::abs (h - pads.head) > 1.0e-4;
                    for (auto& g : pads.glow) if (g > 0.01f) { g *= 0.82f; dirty = true; } else g = 0;
                    pads.head = h;
                    if (dirty) pads.repaint();
                }
                else if (auto h = playing ? player.pos.load() / sr : -1.0; std::abs (h - screen.head) > 1.0e-4) { screen.head = h; screen.repaint(); }
            }

            //== Layout ===============================================================
            void paint (Graphics& g) override
            {
                g.fillAll (theme::bg);
                auto r = getLocalBounds().reduced (16, 0).withTrimmedTop (12).removeFromTop (40).withTrimmedRight (380);
                g.setColour (theme::text);
                g.setFont (theme::ui (19.0f, true));
                g.drawText (tool.name, r.removeFromTop (23), Justification::centredLeft);
                g.setColour (theme::dim);
                g.setFont (theme::ui (12.0f));
                g.drawFittedText (tool.what, r.withHeight (30), Justification::topLeft, 2, 1.0f);
                g.setColour (theme::panel);
                g.fillRoundedRectangle (knobArea.toFloat(), 8.0f);
                g.setColour (theme::line);
                g.drawRoundedRectangle (knobArea.toFloat().reduced (0.5f), 8.0f, 1.0f);
            }

            void resized() override
            {
                auto r = getLocalBounds().reduced (16, 12);
                auto top = r.removeFromTop (40).withSizeKeepingCentre (r.getWidth(), 28);
                useClip.setBounds (top.removeFromRight (136)); top.removeFromRight (8);
                diceButton.setBounds (top.removeFromRight (104)); top.removeFromRight (8);
                presetButton.setBounds (top.removeFromRight (116));
                r.removeFromTop (14);
                source.setBounds (r.removeFromTop (50));
                r.removeFromTop (8);
                auto bottom = r.removeFromBottom (36);
                play.setBounds (bottom.removeFromLeft (84)); bottom.removeFromLeft (8);
                if (chops) { record.setBounds (bottom.removeFromLeft (116)); bottom.removeFromLeft (8); }
                with.setBounds (bottom.removeFromLeft (118)); bottom.removeFromLeft (8);
                drag.setBounds (bottom.removeFromRight (190)); bottom.removeFromRight (8);
                place.setBounds (bottom.removeFromRight (180));
                r.removeFromBottom (10);
                auto rows = (choices.size() + 1) / 2;
                auto block = r.removeFromBottom (rows * 34);
                for (int i = 0; i < choices.size(); i += 2)
                {
                    auto line = block.removeFromTop (34).withTrimmedBottom (6);
                    if (i + 1 < choices.size()) { choices[i + 1]->setBounds (line.removeFromRight (line.getWidth() / 2 - 8)); line.removeFromRight (16); }
                    choices[i]->setBounds (line);
                }
                r.removeFromBottom (6);
                knobArea = r.removeFromBottom (102);
                r.removeFromBottom (8);
                (chops ? (Component&) pads : (Component&) screen).setBounds (r);
                auto k = knobArea.reduced (8, 7);
                auto w = jmin (120, k.getWidth() / jmax (1, knobs.size()));
                k = k.withSizeKeepingCentre (w * knobs.size(), k.getHeight());
                for (auto* x : knobs) x->setBounds (k.removeFromLeft (w));
            }

            AppContext& ctx;
            const Tool& tool;
            Colour colour;
            const bool chops;
            Values values;
            double offset = 0;
            bool instead = false, playWhenReady = false, callbackOn = false;
            int lastMode = 0, wanted = 0, dirtyTicks = 0, placedTicks = 0;
            std::array<bool, numPads> held {};
            Random random;
            te::Clip::Ptr clip;
            String clipName { "Vocal" };
            double sr = 48000, clipStart = 0;
            std::shared_ptr<AudioBuffer<float>> vocal, result;
            std::vector<std::shared_ptr<AudioBuffer<float>>> voices;
            File file;
            Player player;
            Screen screen;
            PadGrid pads;
            Source source;
            OwnedArray<Knob> knobs;
            OwnedArray<ChoiceRow> choices;
            Rectangle<int> knobArea;
            TextButton play, with, place, useClip, presetButton, diceButton, record;
            DragChip drag;
            ThreadPool pool { 1 };
        };

        struct Window final : public FittedWindow
        {
            Window (AppContext& c, SpecialTool t) : FittedWindow (toolFor (t).name, theme::bg, DocumentWindow::closeButton), tool (t)
            {
                setUsingNativeTitleBar (true);
                setContentOwned (new Panel (c, t), true);
                setResizable (false, false);
                fitToScreen ({ getWidth(), getHeight() }, { getWidth(), getHeight() });
            }
            void closeButtonPressed() override   { MessageManager::callAsync ([t = tool] { all().erase (t); }); }
            static std::map<SpecialTool, std::unique_ptr<Window>>& all()
            {
                static std::map<SpecialTool, std::unique_ptr<Window>> windows;
                return windows;
            }
            SpecialTool tool;
        };
    }

    void showSpecialTool (AppContext& ctx, SpecialTool tool)
    {
        auto& w = Window::all()[tool];
        if (w == nullptr) w = std::make_unique<Window> (ctx, tool);
        w->setVisible (true);
        w->toFront (true);
        if (auto* p = dynamic_cast<Panel*> (w->getContentComponent())) { p->takeClip(); p->grabKeyboardFocus(); }
    }

    void closeSpecialTools()   { Window::all().clear(); }

    Image renderSpecialToolPreview (AppContext& ctx, SpecialTool tool, const AudioBuffer<float>& vocal, double sr)
    {
        Panel p (ctx, tool);
        p.clipName = "Main Vocal 1";
        if (vocal.getNumSamples() > 0)
        {
            AudioBuffer<float> a; a.makeCopyOf (vocal);
            p.setAudio (std::move (a), sr, 20.0, -1.0);
            p.renderNow();
        }
        else p.takeClip();
        return p.createComponentSnapshot (p.getLocalBounds(), true, 1.5f);
    }

    //==============================================================================
    class SpecialToolsMenu::Card final : public Component, private Timer
    {
    public:
        Card (const Tool& t, std::function<void()> f)
            : tool (t.kind), name (t.name), what (t.what), colour (t.colour), onClick (std::move (f))
        { setMouseCursor (MouseCursor::PointingHandCursor); }

        void paint (Graphics& g) override
        {
            auto over = isMouseOver();
            auto r = getLocalBounds().toFloat().reduced (3.0f, 4.0f);
            g.setColour (Colours::black.withAlpha (0.45f));
            g.fillRoundedRectangle (r.translated (0.0f, 3.0f), 9.0f);
            g.setGradientFill (ColourGradient (theme::raised.brighter (over ? 0.1f : 0.04f), 0, r.getY(), theme::raised.darker (0.2f), 0, r.getBottom(), false));
            g.fillRoundedRectangle (r, 9.0f);
            g.setColour (Colours::white.withAlpha (0.07f));
            g.drawLine (r.getX() + 10, r.getY() + 1, r.getRight() - 10, r.getY() + 1, 1.0f);
            g.setColour (over ? colour : Colours::black.withAlpha (0.85f));
            g.drawRoundedRectangle (r.reduced (0.5f), 9.0f, over ? 1.6f : 1.0f);

            auto in = r.reduced (10.0f);
            auto words = in.removeFromBottom (76.0f);
            drawScreen (g, in);
            words.removeFromTop (8);
            auto title = words.removeFromTop (20);
            g.setColour (colour);
            g.fillEllipse (title.getX() + 1, title.getCentreY() - 3.0f, 6, 6);
            g.setColour (theme::text);
            g.setFont (theme::ui (14.5f, true));
            g.drawText (name, title.withTrimmedLeft (13), Justification::centredLeft);
            g.setColour (theme::dim);
            g.setFont (theme::ui (11.5f));
            g.drawFittedText (what, words.toNearestInt(), Justification::topLeft, 3, 1.0f);
        }

        void mouseEnter (const MouseEvent&) override { sweep = 0; startTimerHz (30); repaint(); }
        void mouseExit (const MouseEvent&) override  { stopTimer(); sweep = -1; repaint(); }
        void mouseUp (const MouseEvent& e) override  { if (getLocalBounds().contains (e.getPosition())) onClick(); }

    private:
        // What the effect looks like, on the same LED screen as the tool. A light runs through it while you hover.
        void drawScreen (Graphics& g, Rectangle<float> r)
        {
            g.setColour (Colour (0xff030506));
            g.fillRoundedRectangle (r, 7.0f);
            auto in = r.reduced (9, 8);
            constexpr float cell = 4.0f, line = 0.6f;
            auto columns = (int) (in.getWidth() / cell);
            for (int i = 0; i < columns; ++i)
            {
                auto x = (float) i / (float) columns;
                auto wave = 0.75f + 0.13f * std::sin (x * 97.0f) + 0.09f * std::sin (x * 41.0f);
                auto word = [&] (float from, float decay) { return x < from ? 0.0f : std::exp (-(x - from) * decay) * wave; };
                auto effect = true;
                float v = 0;
                switch (tool)
                {
                    case SpecialTool::reverseReverb: effect = x < line; v = effect ? std::pow (x / line, 2.2f) * wave : word (line, 5.5f); break;
                    case SpecialTool::stutter:
                    {
                        effect = x < line;
                        auto s = std::fmod (x / line * 6.0f, 1.0f);
                        v = ! effect ? word (line, 5.5f) : s < 0.7f ? (0.45f + 0.45f * x / line) * std::exp (-s * 1.3f) : 0.0f;
                        break;
                    }
                    case SpecialTool::tapeStop:      // waves that stretch out and die
                        effect = x > 0.3f;
                        v = (effect ? (1.0f - (x - 0.3f) / 0.7f) : 1.0f) * (0.25f + 0.65f * std::abs (std::sin (effect ? 27.0f + 30.0f * std::pow (x - 0.3f, 0.5f) : x * 90.0f)));
                        break;
                    case SpecialTool::delayThrow:
                    {
                        effect = x > 0.2f;
                        auto k = (int) (x * 5.0f); auto s = std::fmod (x * 5.0f, 1.0f);
                        v = s < 0.75f ? std::exp (-s * 2.6f) * std::pow (0.68f, (float) k) * 0.95f : 0.0f;
                        break;
                    }
                    case SpecialTool::riser:  effect = x < 0.8f; v = effect ? (0.05f + 0.9f * std::pow (x / 0.8f, 1.6f)) * wave : word (0.8f, 8.0f); break;
                    case SpecialTool::impact: v = std::exp (-x * 3.0f) * (0.8f + 0.2f * std::sin (24.0f * std::sqrt (x))); break;
                    case SpecialTool::chops:
                    {
                        static const float heights[] = { 0.9f, 0.0f, 0.6f, 0.8f, 0.4f, 0.0f, 0.95f, 0.55f };
                        auto s = std::fmod (x * 8.0f, 1.0f);
                        v = s < 0.8f ? heights[jlimit (0, 7, (int) (x * 8.0f))] * (1.0f - s * 0.45f) : 0.0f;
                        break;
                    }
                    case SpecialTool::formant: v = 0.12f + 0.8f * std::exp (-std::pow ((x - 0.3f) * 7.0f, 2.0f)) + 0.5f * std::exp (-std::pow ((x - 0.68f) * 9.0f, 2.0f)); break;
                    case SpecialTool::freeze:  effect = x > 0.16f; v = effect ? jmin (1.0f, (x - 0.16f) * 6.0f) * (0.5f + 0.06f * std::sin (x * 19.0f)) : word (0.0f, 6.0f); break;
                    case SpecialTool::lofi:    v = (std::fmod (x * 3.0f, 1.0f) < 0.8f ? 0.5f : 0.08f) * (0.85f + 0.15f * std::sin (x * 220.0f)); break;
                }
                auto cells = jmax (1, (int) (v * in.getHeight() * 0.5f / cell));
                auto lit = sweep >= 0 && std::abs (x - sweep) < 0.035f;
                auto c = effect ? colour : Colour (0xff8a93a0).withAlpha (0.45f);
                if (lit) c = c.brighter (0.9f).withAlpha (1.0f);
                for (int k = 0; k < cells; ++k)
                {
                    g.setColour (c);
                    g.fillRect (in.getX() + (float) i * cell, in.getCentreY() - (float) (k + 1) * cell, cell - 1, cell - 1);
                    g.setColour (c.withMultipliedAlpha (0.5f));
                    g.fillRect (in.getX() + (float) i * cell, in.getCentreY() + (float) k * cell, cell - 1, cell - 1);
                }
            }
            g.setColour (Colours::black);
            g.drawRoundedRectangle (r.reduced (0.5f), 7.0f, 1.2f);
        }

        void timerCallback() override { sweep += 0.02f; if (sweep > 1.1f) sweep = -0.05f; repaint(); }

        SpecialTool tool;
        String name, what;
        Colour colour;
        std::function<void()> onClick;
        float sweep = -1;
    };

    SpecialToolsMenu::SpecialToolsMenu (String selectedClipName, std::function<void (SpecialTool)> open, std::function<void()> close)
        : clipName (std::move (selectedClipName)), onClose (std::move (close))
    {
        setWantsKeyboardFocus (true);
        for (auto& t : tools())
            addAndMakeVisible (cards.add (new Card (t, [open, k = t.kind] { open (k); })));
        closeButton.onClick = [this] { onClose(); };
        addAndMakeVisible (closeButton);
    }

    SpecialToolsMenu::~SpecialToolsMenu() = default;

    void SpecialToolsMenu::paint (Graphics& g)
    {
        g.fillAll (Colours::black.withAlpha (0.72f));
        auto p = panel.toFloat();
        for (int i = 4; i >= 1; --i)
        {
            g.setColour (Colours::black.withAlpha (0.12f));
            g.fillRoundedRectangle (p.expanded ((float) i * 3.0f).translated (0.0f, (float) i * 2.0f), 16.0f);
        }
        g.setGradientFill (ColourGradient (theme::panel.brighter (0.04f), 0.0f, p.getY(), theme::panel.darker (0.1f), 0.0f, p.getBottom(), false));
        g.fillRoundedRectangle (p, 12.0f);
        g.setColour (Colours::white.withAlpha (0.07f));
        g.drawLine (p.getX() + 12.0f, p.getY() + 1.0f, p.getRight() - 12.0f, p.getY() + 1.0f, 1.0f);
        g.setColour (Colours::black);
        g.drawRoundedRectangle (p.reduced (0.5f), 12.0f, 1.0f);

        auto in = panel.reduced (28, 22);
        g.setColour (theme::text);
        g.setFont (theme::ui (22.0f, true));
        g.drawText ("Special tools", in.removeFromTop (30), Justification::centredLeft);
        g.setColour (theme::dim);
        g.setFont (theme::ui (12.5f));
        g.drawText ("Effects made from a vocal clip. Tweak them, then place them or drag them into the playlist.", in.removeFromTop (20), Justification::centredLeft);
        auto foot = in.removeFromBottom (34).withTrimmedRight (130);
        g.setColour (clipName.isNotEmpty() ? theme::good : theme::dim);
        g.fillEllipse ((float) foot.getX() + 1, (float) foot.getCentreY() - 3.5f, 7, 7);
        g.setColour (clipName.isNotEmpty() ? theme::text : theme::dim);
        g.setFont (theme::ui (12.5f));
        g.drawText (clipName.isNotEmpty() ? "Selected clip: " + clipName : String ("No clip selected. You can still open a tool and pick one after."),
                    foot.withTrimmedLeft (16), Justification::centredLeft);
    }

    void SpecialToolsMenu::resized()
    {
        panel = getLocalBounds().withSizeKeepingCentre (jmin (1160, getWidth() - 40), jmin (600, getHeight() - 40));
        auto r = panel.reduced (28, 22);
        r.removeFromTop (66);
        closeButton.setBounds (r.removeFromBottom (34).removeFromRight (110));
        r.removeFromBottom (14);
        constexpr int across = 5, gap = 10;
        auto down = (cards.size() + across - 1) / across;
        auto w = (r.getWidth() - gap * (across - 1)) / across, h = (r.getHeight() - gap * (down - 1)) / jmax (1, down);
        for (int i = 0; i < cards.size(); ++i)
            cards[i]->setBounds (r.getX() + (i % across) * (w + gap), r.getY() + (i / across) * (h + gap), w, h);
    }

    void SpecialToolsMenu::mouseUp (const MouseEvent& e)   { if (! panel.contains (e.getPosition())) onClose(); }
    bool SpecialToolsMenu::keyPressed (const KeyPress& k)
    {
        if (k == KeyPress::escapeKey) { onClose(); return true; }
        return false;
    }

    //==============================================================================
    bool SessionController::placeEffect (const File& f, double at, te::Clip* muteUnder, String& message)
    {
        te::AudioFile af (engine, f);
        if (! af.isValid()) { message = "Couldn't read " + f.getFileName() + "."; return false; }
        auto length = af.getLength();
        auto skip = jmax (0.0, -at);   // starts before the song does: keep the end, which is what lines up
        if (length - skip < 0.02) { message = "There's no room before the line: it starts at the very beginning of the song."; return false; }

        beginAction ("Place " + f.getFileNameWithoutExtension());
        te::AudioTrack* target = nullptr;
        // "Instead of the vocal" goes on the vocal's own track, so it keeps the same plugins and level. The piece it
        // lands on is cut away, like any clip dropped on another (not on REC: there the piece is muted, and it goes to FX).
        auto* own = muteUnder != nullptr ? dynamic_cast<te::AudioTrack*> (muteUnder->getClipTrack()) : nullptr;
        if (own != nullptr && ! isRecTrack (*own)) { target = own; muteUnder = nullptr; }
        for (auto* t : getTracks())
            if (target == nullptr && t->getName().containsIgnoreCase ("fx") && ! isReturn (*t) && ! isRecTrack (*t)) target = t;
        if (target == nullptr)
        {
            auto keep = selectedTrackID;
            target = addTrack ("Vocal FX", nullptr);
            selectedTrackID = keep;
        }
        if (target == nullptr) { message = "Couldn't make a track for it."; return false; }

        te::ClipPosition pos { { te::TimePosition::fromSeconds (at + skip), te::TimePosition::fromSeconds (at + length) }, te::TimeDuration::fromSeconds (skip) };
        auto clip = target->insertWaveClip (f.getFileNameWithoutExtension(), f, pos, false);
        if (clip == nullptr) { message = "Couldn't add " + f.getFileName() + "."; return false; }
        clip->getSourceFileReference().setToDirectFileReference (f, false);
        cutUnder ({ te::Clip::Ptr (clip.get()) });

        // From a take on REC: that piece of the vocal goes quiet (muted, not deleted).
        if (muteUnder != nullptr)
            if (auto* track = dynamic_cast<te::AudioTrack*> (muteUnder->getClipTrack()))
            {
                auto from = te::TimePosition::fromSeconds (at + skip), to = te::TimePosition::fromSeconds (at + length);
                te::Clip* middle = muteUnder;
                if (from > middle->getPosition().getStart() + te::TimeDuration::fromSeconds (0.002)) middle = track->splitClip (*middle, from);
                if (middle != nullptr)
                {
                    if (to < middle->getPosition().getEnd()) track->splitClip (*middle, to);
                    middle->setMuted (true);
                }
            }
        notifyChanged();
        message = own == target ? "Put in \"" + target->getName() + "\", in place of that part of the vocal. Cmd+Z undoes."
                                : "Placed on \"" + target->getName() + "\", in time with the line. Cmd+Z undoes.";
        return true;
    }
}
