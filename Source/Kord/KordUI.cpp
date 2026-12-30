#include "KordUI.h"
#include "PresetLibrary.h"
#include "KordViews.h"
#include "../App/Theme.h"
#include "../App/KordLogo.h"

namespace kord::ui
{
    using namespace juce;
    namespace th = mixchive::theme;

    Font font (float size, bool bold)  { return th::ui (size, bold); }
    Font mono (float size)             { return th::mono (size); }
    Colour bg()      { return th::bg; }
    Colour panel()   { return th::panel; }
    Colour raised()  { return th::raised; }
    Colour line()    { return th::line; }
    Colour text()    { return th::text; }
    Colour dim()     { return th::dim; }

    void drawCard (Graphics& g, Rectangle<float> r, float radius)
    {
        g.setGradientFill (ColourGradient (panel().brighter (0.035f), r.getX(), r.getY(), panel().darker (0.15f), r.getX(), r.getBottom(), false));
        g.fillRoundedRectangle (r, radius);
        g.setColour (line());
        g.drawRoundedRectangle (r.reduced (0.5f), radius, 1.0f);
        g.setColour (Colours::white.withAlpha (0.045f));
        g.drawHorizontalLine ((int) r.getY() + 1, r.getX() + radius, r.getRight() - radius);
    }

    void drawSectionTitle (Graphics& g, Rectangle<int> r, const String& title, Colour accent)
    {
        g.setColour (accent);
        g.fillRoundedRectangle ((float) r.getX(), (float) r.getCentreY() - 5.0f, 3.0f, 10.0f, 1.5f);
        g.setColour (dim());
        g.setFont (font (11.0f, true));
        g.drawText (title.toUpperCase(), r.withTrimmedLeft (9), Justification::centredLeft);
    }

    //==========================================================================
    Knob::Knob (KordProcessor& p, const char* paramId, String lbl, Size sz)
        : proc (p), parameter (p.param (paramId)), size (sz), accent (p.accent())
    {
        jassert (parameter != nullptr);
        label = lbl.isNotEmpty() ? lbl : (parameter != nullptr ? parameter->getName (32) : String (paramId));
        knob.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
        knob.setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
        knob.setRotaryParameters (MathConstants<float>::pi * 1.25f, MathConstants<float>::pi * 2.75f, true);
        knob.setScrollWheelEnabled (false);
        knob.setSliderSnapsToMousePosition (false);
        knob.setMouseDragSensitivity (220);
        knob.setPopupDisplayEnabled (false, false, nullptr);
        if (parameter != nullptr)
        {
            attachment = std::make_unique<Attachment::SliderAttachment> (p.params(), paramId, knob);
            knob.setDoubleClickReturnValue (true, parameter->convertFrom0to1 (parameter->getDefaultValue()));
        }
        knob.onValueChange = [this] { repaint(); };
        knob.setTooltip ("Drag to change. Shift-drag for fine steps, double-click for the default, Cmd-click to type a value.");
        addAndMakeVisible (knob);
    }

    int Knob::preferredWidth() const
    {
        return size == Size::large ? 96 : size == Size::medium ? 74 : 58;
    }

    void Knob::resized()
    {
        auto r = getLocalBounds();
        r.removeFromTop (16);
        r.removeFromBottom (18);
        auto side = jmin (r.getWidth(), r.getHeight());
        knob.setBounds (r.withSizeKeepingCentre (side, side));
    }

    String Knob::valueText() const
    {
        if (parameter == nullptr) return {};
        auto v = parameter->convertFrom0to1 (parameter->getValue());
        auto unit = parameter->getLabel();
        if (unit == "Hz")
            return v >= 1000.0f ? String (v / 1000.0f, v >= 10000.0f ? 1 : 2) + " kHz" : String (roundToInt (v)) + " Hz";
        if (unit == "dB")
            return (v > 0.005f ? "+" : "") + String (v, std::abs (v) < 10.0f ? 1 : 1) + " dB";
        if (unit == "%")
            return String (roundToInt (v)) + "%";
        if (unit == "ms")
            return v < 10.0f ? String (v, 1) + " ms" : String (roundToInt (v)) + " ms";
        if (unit == ":1")
            return String (v, v < 10.0f ? 1 : 0) + ":1";
        if (dynamic_cast<AudioParameterFloat*> (parameter) != nullptr)
            return String (v, std::abs (v) < 10.0f ? 2 : 1) + (unit.isNotEmpty() ? " " + unit : String());
        auto t = parameter->getCurrentValueAsText();
        return unit.isNotEmpty() ? t + " " + unit : t;
    }

    void Knob::paint (Graphics& g)
    {
        auto r = getLocalBounds();
        g.setColour (dim());
        g.setFont (font (size == Size::small ? 10.5f : 11.5f, true));
        g.drawText (label.toUpperCase(), r.removeFromTop (16), Justification::centred, true);
    }

    void Knob::paintOverChildren (Graphics& g)
    {
        auto r = getLocalBounds().removeFromBottom (18);
        g.setColour (knob.isMouseOverOrDragging() ? accent.brighter (0.3f) : text());
        g.setFont (mono (size == Size::small ? 11.0f : 12.0f));
        g.drawText (valueText(), r, Justification::centred, true);
    }

    void Knob::Dial::mouseDown (const MouseEvent& e)
    {
        if (e.mods.isCommandDown() && owner.parameter != nullptr)
        {
            // Type a value.
            auto* editor = new TextEditor();
            editor->setJustification (Justification::centred);
            editor->setFont (mono (13.0f));
            auto* prm = owner.parameter;
            const auto speaksForItself = dynamic_cast<AudioParameterFloat*> (prm) == nullptr;   // its text isn't its number
            editor->setText (speaksForItself ? prm->getCurrentValueAsText() : String (getValue(), 2), false);
            editor->selectAll();
            editor->setColour (TextEditor::backgroundColourId, raised());
            editor->setColour (TextEditor::outlineColourId, owner.accent);
            editor->setColour (TextEditor::textColourId, text());
            auto area = owner.getLocalBounds().removeFromBottom (20).withSizeKeepingCentre (owner.getWidth() - 4, 20);
            editor->setBounds (area);
            owner.addAndMakeVisible (editor);
            editor->grabKeyboardFocus();
            SafePointer<TextEditor> safe (editor);
            auto finish = [this, safe, prm, speaksForItself] (bool apply)
            {
                if (safe == nullptr) return;
                if (apply && speaksForItself)
                {
                    auto t = safe->getText().trim();
                    auto* choice = dynamic_cast<AudioParameterChoice*> (prm);
                    if (choice == nullptr)
                        setValue (prm->convertFrom0to1 (prm->getValueForText (t)), sendNotificationSync);
                    else if (auto i = choice->choices.indexOf (t, true); i >= 0)
                        setValue (i, sendNotificationSync);
                }
                else if (apply)
                {
                    auto t = safe->getText().trim().toLowerCase();
                    auto v = t.getDoubleValue();
                    if (t.endsWith ("k") || t.endsWith ("khz")) v *= 1000.0;
                    setValue (jlimit (getMinimum(), getMaximum(), v), sendNotificationSync);
                }
                auto* ed = safe.getComponent();
                MessageManager::callAsync ([ed, safeEd = SafePointer<TextEditor> (ed)] { if (safeEd != nullptr) delete ed; });
            };
            editor->onReturnKey = [finish] { finish (true); };
            editor->onEscapeKey = [finish] { finish (false); };
            editor->onFocusLost = [finish] { finish (true); };
            return;
        }
        setMouseDragSensitivity (e.mods.isShiftDown() ? 900 : 220);
        Slider::mouseDown (e);
    }

    void Knob::Dial::paint (Graphics& g)
    {
        auto bounds = getLocalBounds().toFloat().reduced (3.0f);
        auto radius = jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
        auto centre = bounds.getCentre();
        auto rp = getRotaryParameters();
        auto pos = (float) valueToProportionOfLength (getValue());
        auto angle = rp.startAngleRadians + pos * (rp.endAngleRadians - rp.startAngleRadians);
        auto accent = owner.accent;
        auto over = isMouseOverOrDragging();

        // Track
        auto arcR = radius - 2.0f;
        Path track;
        track.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, rp.startAngleRadians, rp.endAngleRadians, true);
        g.setColour (line().brighter (0.15f));
        g.strokePath (track, PathStrokeType (3.0f, PathStrokeType::curved, PathStrokeType::rounded));

        // Value arc (from the start, or from the middle for bipolar controls)
        auto from = owner.bipolar ? (rp.startAngleRadians + rp.endAngleRadians) * 0.5f : rp.startAngleRadians;
        if (std::abs (angle - from) > 0.001f)
        {
            Path value;
            value.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, jmin (from, angle), jmax (from, angle), true);
            g.setColour (accent.withAlpha (over ? 0.35f : 0.22f));
            g.strokePath (value, PathStrokeType (7.0f, PathStrokeType::curved, PathStrokeType::rounded));
            g.setColour (over ? accent.brighter (0.25f) : accent);
            g.strokePath (value, PathStrokeType (3.0f, PathStrokeType::curved, PathStrokeType::rounded));
        }

        // Body
        auto bodyR = radius - 8.0f;
        auto body = Rectangle<float> (bodyR * 2, bodyR * 2).withCentre (centre);
        g.setColour (Colours::black.withAlpha (0.55f));
        g.fillEllipse (body.translated (0.0f, 2.0f).expanded (1.0f));
        g.setGradientFill (ColourGradient (raised().brighter (over ? 0.22f : 0.14f), body.getX(), body.getY(),
                                           panel().darker (0.3f), body.getX(), body.getBottom(), false));
        g.fillEllipse (body);
        g.setColour (Colours::white.withAlpha (0.08f));
        g.drawEllipse (body.reduced (0.5f), 1.0f);

        // Pointer
        auto inner = bodyR * 0.35f, outer = bodyR * 0.86f;
        Point<float> a (centre.x + inner * std::sin (angle), centre.y - inner * std::cos (angle));
        Point<float> b (centre.x + outer * std::sin (angle), centre.y - outer * std::cos (angle));
        g.setColour (text());
        g.drawLine ({ a, b }, 2.2f);
    }

    //==========================================================================
    Switch::Switch (KordProcessor& p, const char* paramId, String lbl) : accent (p.accent())
    {
        setButtonText (lbl.isNotEmpty() ? lbl : (p.param (paramId) != nullptr ? p.param (paramId)->getName (32) : String (paramId)));
        setClickingTogglesState (true);
        attachment = std::make_unique<Attachment::ButtonAttachment> (p.params(), paramId, *this);
        setMouseCursor (MouseCursor::PointingHandCursor);
    }

    void Switch::paintButton (Graphics& g, bool over, bool)
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        auto on = getToggleState();
        auto pill = r.removeFromLeft (30.0f).withSizeKeepingCentre (30.0f, 16.0f);
        g.setColour (on ? accent.withAlpha (0.9f) : raised().brighter (over ? 0.15f : 0.05f));
        g.fillRoundedRectangle (pill, 8.0f);
        g.setColour (line().brighter (0.2f));
        g.drawRoundedRectangle (pill, 8.0f, 1.0f);
        auto dot = Rectangle<float> (12.0f, 12.0f).withCentre ({ on ? pill.getRight() - 8.0f : pill.getX() + 8.0f, pill.getCentreY() });
        g.setColour (on ? Colours::white : dim());
        g.fillEllipse (dot);
        g.setColour (on ? ui::text() : ui::dim());
        g.setFont (font (12.0f, true));
        g.drawText (getButtonText(), r.withTrimmedLeft (6), Justification::centredLeft, true);
    }

    //==========================================================================
    Segments::Segments (KordProcessor& p, const char* paramId, String lbl) : proc (p), id (paramId), label (lbl), accent (p.accent())
    {
        if (auto* c = dynamic_cast<AudioParameterChoice*> (p.param (paramId)))
            items = c->choices;
        p.params().addParameterListener (id, this);
        setMouseCursor (MouseCursor::PointingHandCursor);
    }

    Segments::~Segments()   { proc.params().removeParameterListener (id, this); }

    void Segments::parameterChanged (const String&, float)
    {
        MessageManager::callAsync ([safe = SafePointer<Segments> (this)] { if (safe != nullptr) safe->repaint(); });
    }

    Rectangle<int> Segments::segmentArea() const
    {
        auto r = getLocalBounds();
        if (label.isNotEmpty()) r.removeFromTop (16);
        return r.withSizeKeepingCentre (r.getWidth(), jmin (r.getHeight(), 24 * rowsNeeded()));
    }

    void Segments::paint (Graphics& g)
    {
        if (label.isNotEmpty())
        {
            g.setColour (dim());
            g.setFont (font (11.0f, true));
            g.drawText (label.toUpperCase(), getLocalBounds().removeFromTop (16), Justification::centred);
        }
        auto r = segmentArea().toFloat();
        g.setColour (raised());
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (line());
        g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.0f);
        if (items.isEmpty()) return;
        auto current = roundToInt (proc.value (id.toRawUTF8()));
        for (int i = 0; i < items.size(); ++i)
        {
            auto cell = cellFor (i, r);
            if (i == current)
            {
                g.setColour (accent.withAlpha (0.9f));
                g.fillRoundedRectangle (cell, 4.5f);
            }
            g.setColour (i == current ? Colours::black.withAlpha (0.85f) : dim());
            g.setFont (font (11.5f, true));
            g.drawText (items[i], cell, Justification::centred, true);
        }
    }

    int Segments::rowsNeeded() const
    {
        // Wrap onto two rows when the words wouldn't fit in one.
        auto f = font (11.5f, true);
        float need = 0;
        for (auto& it : items) need += (float) GlyphArrangement::getStringWidthInt (f, it) + 14.0f;
        return need > (float) getWidth() - 4.0f && items.size() > 3 ? 2 : 1;
    }

    Rectangle<float> Segments::cellFor (int i, Rectangle<float> r) const
    {
        auto rows = rowsNeeded();
        auto perRow = (items.size() + rows - 1) / rows;
        auto row = i / perRow, col = i % perRow;
        auto inRow = row == rows - 1 ? items.size() - perRow * (rows - 1) : perRow;
        auto h = r.getHeight() / (float) rows;
        auto w = r.getWidth() / (float) inRow;
        return Rectangle<float> (r.getX() + w * (float) col, r.getY() + h * (float) row, w, h).reduced (2.0f);
    }

    void Segments::mouseDown (const MouseEvent& e)
    {
        if (items.isEmpty()) return;
        auto r = segmentArea().toFloat();
        int i = -1;
        for (int k = 0; k < items.size(); ++k)
            if (cellFor (k, r).expanded (2.0f).contains (e.position)) i = k;
        if (i < 0) return;
        if (auto* p = proc.param (id.toRawUTF8()))
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost (p->convertTo0to1 ((float) i));
            p->endChangeGesture();
        }
    }

    //==========================================================================
    Meter::Meter (LevelPair* l, String lbl, Kind k, std::atomic<float>* g)
        : levels (l), gr (g), label (std::move (lbl)), kind (k), accent (th::accent) {}

    void Meter::tick()
    {
        if (kind == Kind::gainReduction)
        {
            auto v = gr != nullptr ? gr->load (std::memory_order_relaxed) : 0.0f;
            shownGr = v > shownGr ? v : shownGr * 0.82f + v * 0.18f;
        }
        else if (levels != nullptr)
        {
            auto [pl, pr] = levels->takePeaks();
            auto dl = Decibels::gainToDecibels (pl, -100.0f), dr = Decibels::gainToDecibels (pr, -100.0f);
            shownL = dl > shownL ? dl : jmax (dl, shownL - 1.2f);
            shownR = dr > shownR ? dr : jmax (dr, shownR - 1.2f);
            if (dl > holdL || dr > holdR || --holdTimer <= 0)
            {
                holdL = jmax (dl, holdTimer <= 0 ? -100.0f : holdL);
                holdR = jmax (dr, holdTimer <= 0 ? -100.0f : holdR);
                holdTimer = 45;
            }
        }
        repaint();
    }

    void Meter::paint (Graphics& g)
    {
        auto r = getLocalBounds().toFloat();
        auto lab = r.removeFromBottom (14.0f);
        g.setColour (dim());
        g.setFont (font (10.0f, true));
        g.drawText (label, lab, Justification::centred);

        auto bar = r.reduced (1.0f, 2.0f);
        g.setColour (Colours::black.withAlpha (0.5f));
        g.fillRoundedRectangle (bar, 3.0f);

        auto toY = [&] (float db) { return jmap (jlimit (-60.0f, 6.0f, db), -60.0f, 6.0f, bar.getBottom(), bar.getY()); };

        if (kind == Kind::gainReduction)
        {
            auto h = jmap (jlimit (0.0f, 24.0f, shownGr), 0.0f, 24.0f, 0.0f, bar.getHeight());
            g.setGradientFill (ColourGradient (accent, bar.getX(), bar.getY(), th::warn, bar.getX(), bar.getBottom(), false));
            g.fillRoundedRectangle (bar.withHeight (h).reduced (2.0f, 0.0f), 2.0f);
            g.setColour (text());
            g.setFont (mono (10.0f));
            g.drawText (shownGr > 0.05f ? "-" + String (shownGr, 1) : "0.0", getLocalBounds().removeFromTop (14), Justification::centred);
            return;
        }

        auto half = (bar.getWidth() - 3.0f) * 0.5f;
        for (int c = 0; c < 2; ++c)
        {
            auto col = Rectangle<float> (bar.getX() + (half + 3.0f) * (float) c, bar.getY(), half, bar.getHeight()).reduced (1.5f, 1.5f);
            auto db = c == 0 ? shownL : shownR;
            auto top = toY (db);
            auto fill = col.withTop (top);
            // Green up to -12 dB, amber toward -3 dB, red above.
            auto at = [&] (float d) { return (double) ((toY (d) - col.getBottom()) / (toY (6.0f) - col.getBottom())); };
            ColourGradient grad (th::good.darker (0.25f), 0.0f, col.getBottom(), th::bad, 0.0f, toY (6.0f), false);
            grad.addColour (at (-12.0f), th::good);
            grad.addColour (at (-3.0f), th::warn);
            g.setGradientFill (grad);
            g.fillRect (fill);
            auto hold = c == 0 ? holdL : holdR;
            if (hold > -60.0f)
            {
                g.setColour (hold > -0.1f ? th::bad : text().withAlpha (0.8f));
                g.fillRect (col.getX(), toY (hold) - 1.0f, col.getWidth(), 2.0f);
            }
        }
        g.setColour (line().brighter (0.3f));
        for (auto db : { 0.0f, -12.0f, -24.0f, -48.0f })
            g.drawHorizontalLine ((int) toY (db), bar.getX(), bar.getRight());
    }

    //==========================================================================
    Spectrum::Spectrum (int order)
        : fft (order), window ((size_t) (1 << order), dsp::WindowingFunction<float>::hann, true)
    {
        auto n = (size_t) (1 << order);
        fifo.resize (n);
        work.resize (n * 2);
        db.assign (n / 2 + 1, -120.0f);
    }

    void Spectrum::update (const AnalyzerTap& tap, double sampleRate, float smoothing)
    {
        rate = sampleRate > 0 ? sampleRate : 48000.0;
        auto w = tap.written();
        if (w == lastWritten)
        {
            // No new audio (stopped): let the picture fall away.
            for (auto& d : db) d = jmax (-120.0f, d - 1.5f);
            return;
        }
        lastWritten = w;
        auto n = (int) fifo.size();
        tap.read (fifo.data(), n);
        std::copy (fifo.begin(), fifo.end(), work.begin());
        std::fill (work.begin() + n, work.end(), 0.0f);
        window.multiplyWithWindowingTable (work.data(), (size_t) n);
        fft.performFrequencyOnlyForwardTransform (work.data(), true);
        auto norm = 4.0f / (float) n;   // Hann window coherent gain (0.5) and the one-sided spectrum
        for (size_t i = 0; i < db.size(); ++i)
        {
            auto hz = (float) i * (float) rate / (float) n;
            auto tilt = hz > 1.0f ? 4.5f * std::log2 (hz / 1000.0f) : 0.0f;   // +4.5 dB/oct, like pink-weighted analyzers
            auto v = Decibels::gainToDecibels (work[i] * norm, -120.0f) + tilt;
            db[i] = v > db[i] ? 0.4f * db[i] + 0.6f * v : smoothing * db[i] + (1.0f - smoothing) * v;
        }
        ready = true;
    }

    float Spectrum::magnitudeAt (float hz) const
    {
        auto pos = hz * (float) fifo.size() / (float) rate;
        auto i = (int) pos;
        if (i < 0 || i + 1 >= (int) db.size()) return -120.0f;
        auto f = pos - (float) i;
        return db[(size_t) i] + f * (db[(size_t) i + 1] - db[(size_t) i]);
    }

    Path Spectrum::path (Rectangle<float> area, float dbTop, float dbBottom, bool filled) const
    {
        Path p;
        const int points = jmax (64, (int) area.getWidth() / 2);
        for (int i = 0; i <= points; ++i)
        {
            auto x = area.getX() + area.getWidth() * (float) i / (float) points;
            auto hz = xToFreq (x, area);
            // At low frequencies one pixel spans less than a bin: average a few neighbours for a smooth line.
            auto m = jmax (magnitudeAt (hz), (magnitudeAt (hz * 0.97f) + magnitudeAt (hz * 1.03f)) * 0.5f);
            auto y = jmap (jlimit (dbBottom, dbTop, m), dbBottom, dbTop, area.getBottom(), area.getY());
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        if (filled)
        {
            p.lineTo (area.getRight(), area.getBottom());
            p.lineTo (area.getX(), area.getBottom());
            p.closeSubPath();
        }
        return p;
    }

    float freqToX (float hz, Rectangle<float> a)
    {
        return a.getX() + a.getWidth() * (std::log10 (jmax (1.0f, hz) / 20.0f) / 3.0f);
    }

    float xToFreq (float x, Rectangle<float> a)
    {
        return 20.0f * std::pow (10.0f, 3.0f * (x - a.getX()) / jmax (1.0f, a.getWidth()));
    }

    void drawFrequencyGrid (Graphics& g, Rectangle<float> a, float dbTop, float dbBottom, float dbStep)
    {
        g.setFont (mono (10.0f));
        for (auto hz : { 30, 50, 100, 200, 300, 500, 1000, 2000, 3000, 5000, 10000, 20000 })
        {
            auto x = freqToX ((float) hz, a);
            auto major = hz == 100 || hz == 1000 || hz == 10000;
            g.setColour (line().withAlpha (major ? 0.9f : 0.5f));
            g.drawVerticalLine ((int) x, a.getY(), a.getBottom());
            g.setColour (dim().withAlpha (0.8f));
            g.drawText (hz >= 1000 ? String (hz / 1000) + "k" : String (hz), Rectangle<float> (x + 3.0f, a.getBottom() - 15.0f, 30.0f, 13.0f), Justification::left);
        }
        for (auto db = dbTop; db >= dbBottom; db -= dbStep)
        {
            auto y = jmap (db, dbBottom, dbTop, a.getBottom(), a.getY());
            g.setColour (line().withAlpha (std::abs (db) < 0.01f ? 1.0f : 0.5f));
            g.drawHorizontalLine ((int) y, a.getX(), a.getRight());
            if (db < dbTop && db > dbBottom)
            {
                g.setColour (dim().withAlpha (0.8f));
                g.drawText ((db > 0 ? "+" : "") + String ((int) db), Rectangle<float> (a.getRight() - 32.0f, y - 7.0f, 28.0f, 14.0f), Justification::right);
            }
        }
    }

    //==========================================================================
    Header::Header (KordProcessor& p) : proc (p)
    {
        for (auto* b : { &presetButton, &saveButton, &aButton, &bButton, &copyButton })
            addAndMakeVisible (*b);
        presetButton.setButtonText (presetName + "  " + String::charToString (0x25BE));
        presetButton.onClick = [this] { showPresetMenu(); };
        presetButton.setTooltip ("Factory presets and your own");
        saveButton.setButtonText ("Save");
        saveButton.onClick = [this] { savePreset(); };
        aButton.setClickingTogglesState (false);
        aButton.onClick = [this] { switchTo (false); };
        bButton.onClick = [this] { switchTo (true); };
        copyButton.onClick = [this]
        {
            MemoryBlock now;
            proc.getStateInformation (now);
            (onB ? slotA : slotB) = now;
            copyButton.setButtonText (onB ? "B>A" : "A>B");
        };
        aButton.setTooltip ("Compare two settings: A");
        bButton.setTooltip ("Compare two settings: B");
        copyButton.setTooltip ("Copy this setting to the other slot");
        aButton.setToggleState (true, dontSendNotification);
        for (auto* b : { &aButton, &bButton })
            b->setColour (TextButton::buttonOnColourId, p.accent().withAlpha (0.85f));
    }

    void Header::switchTo (bool b)
    {
        if (b == onB) return;
        MemoryBlock now;
        proc.getStateInformation (now);
        (onB ? slotB : slotA) = now;
        auto& target = b ? slotB : slotA;
        if (target.getSize() == 0) target = now;
        proc.setStateInformation (target.getData(), (int) target.getSize());
        onB = b;
        aButton.setToggleState (! b, dontSendNotification);
        bButton.setToggleState (b, dontSendNotification);
        copyButton.setButtonText (b ? "B>A" : "A>B");
    }

    File Header::presetFolder() const
    {
        return File::getSpecialLocation (File::userApplicationDataDirectory)
           #if JUCE_MAC
            .getChildFile ("Application Support")
           #endif
            .getChildFile ("Mixchive").getChildFile ("KORD Presets").getChildFile (proc.pluginId);
    }

    void Header::showPresetMenu()
    {
        PopupMenu m;
        auto factory = proc.factoryPresets();
        // The preset library joins the plugin's own presets; both are grouped by "Category: name".
        for (auto& e : kord::presets::library (proc.pluginId))
        {
            bool dup = false;
            for (auto& f : factory) dup = dup || f.first == e.name;
            if (! dup)
                factory.add ({ e.name, [spec = e.spec] (KordProcessor& p) { kord::presets::apply (p, spec); } });
        }
        m.addItem (1, "Init (all defaults)");
        if (! factory.isEmpty())
        {
            m.addSectionHeader ("Factory (" + String (factory.size()) + ")");
            StringArray groups;
            for (auto& f : factory)
                if (f.first.contains (": ")) groups.addIfNotAlreadyThere (f.first.upToFirstOccurrenceOf (": ", false, false));
            for (auto& g : groups)
            {
                PopupMenu sub;
                for (int i = 0; i < factory.size(); ++i)
                    if (factory[i].first.upToFirstOccurrenceOf (": ", false, false) == g && factory[i].first.contains (": "))
                        sub.addItem (100 + i, factory[i].first.fromFirstOccurrenceOf (": ", false, false));
                m.addSubMenu (g, sub);
            }
            for (int i = 0; i < factory.size(); ++i)
                if (! factory[i].first.contains (": "))
                    m.addItem (100 + i, factory[i].first);
        }
        auto files = presetFolder().findChildFiles (File::findFiles, false, "*.kordpreset");
        files.sort();
        if (! files.isEmpty())
        {
            m.addSectionHeader ("Yours");
            for (int i = 0; i < files.size(); ++i)
                m.addItem (1000 + i, files[i].getFileNameWithoutExtension());
            PopupMenu del;
            for (int i = 0; i < files.size(); ++i)
                del.addItem (5000 + i, files[i].getFileNameWithoutExtension());
            m.addSubMenu ("Delete a preset", del);
        }
        m.addSeparator();
        m.addItem (2, "Show the presets folder");

        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&presetButton),
                         [this, factory, files, safe = SafePointer<Header> (this)] (int r)
        {
            if (safe == nullptr || r == 0) return;
            auto setName = [this] (const String& n) { presetName = n; presetButton.setButtonText (n + "  " + String::charToString (0x25BE)); };
            if (r == 1)
            {
                for (auto* p : proc.getParameters())
                    if (auto* rp = dynamic_cast<RangedAudioParameter*> (p))
                        rp->setValueNotifyingHost (rp->getDefaultValue());
                setName ("Default");
            }
            else if (r == 2)
            {
                presetFolder().createDirectory();
                presetFolder().revealToUser();
            }
            else if (r >= 100 && r < 100 + factory.size())
            {
                kord::presets::resetToDefaults (proc);   // keeps the song's key in Autotune
                factory[r - 100].second (proc);
                setName (factory[r - 100].first);
            }
            else if (r >= 1000 && r < 1000 + files.size())
            {
                MemoryBlock mb;
                if (files[r - 1000].loadFileAsData (mb))
                    proc.setStateInformation (mb.getData(), (int) mb.getSize());
                setName (files[r - 1000].getFileNameWithoutExtension());
            }
            else if (r >= 5000 && r < 5000 + files.size())
                files[r - 5000].moveToTrash();
        });
    }

    void Header::savePreset()
    {
        auto* w = new AlertWindow ("Save preset", "Name this setting of " + proc.getName() + ":", MessageBoxIconType::NoIcon);
        w->addTextEditor ("name", presetName == "Default" ? String() : presetName);
        w->addButton ("Save", 1, KeyPress (KeyPress::returnKey));
        w->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        w->enterModalState (true, ModalCallbackFunction::create ([this, w, safe = SafePointer<Header> (this)] (int r)
        {
            if (safe == nullptr || r != 1) return;
            auto name = File::createLegalFileName (w->getTextEditorContents ("name").trim());
            if (name.isEmpty()) return;
            presetFolder().createDirectory();
            MemoryBlock mb;
            proc.getStateInformation (mb);
            presetFolder().getChildFile (name + ".kordpreset").replaceWithData (mb.getData(), mb.getSize());
            presetName = name;
            presetButton.setButtonText (name + "  " + String::charToString (0x25BE));
        }), true);
    }

    void Header::resized()
    {
        auto r = getLocalBounds().reduced (12, 9);
        auto right = r.removeFromRight (360);
        copyButton.setBounds (right.removeFromRight (46));
        right.removeFromRight (4);
        bButton.setBounds (right.removeFromRight (30));
        right.removeFromRight (2);
        aButton.setBounds (right.removeFromRight (30));
        right.removeFromRight (12);
        saveButton.setBounds (right.removeFromRight (52));
        right.removeFromRight (4);
        presetButton.setBounds (right.removeFromRight (jmin (180, right.getWidth())));
    }

    void Header::paint (Graphics& g)
    {
        auto r = getLocalBounds().toFloat();
        g.setGradientFill (ColourGradient (raised().brighter (0.05f), 0.0f, 0.0f, panel(), 0.0f, r.getBottom(), false));
        g.fillRect (r);
        g.setColour (line());
        g.drawHorizontalLine (getHeight() - 1, 0.0f, r.getRight());
        g.setColour (proc.accent());
        g.fillRect (0.0f, r.getBottom() - 2.0f, 140.0f, 2.0f);

        auto area = getLocalBounds().reduced (14, 8);
        auto logo = mixchive::kordWordmark();
        if (logo.isValid())
        {
            auto lr = area.removeFromLeft (54).toFloat().withSizeKeepingCentre (54.0f, 13.0f);
            g.setImageResamplingQuality (Graphics::highResamplingQuality);
            g.drawImage (logo, lr, RectanglePlacement::xLeft | RectanglePlacement::yMid | RectanglePlacement::onlyReduceInSize);
        }
        area.removeFromLeft (10);
        g.setColour (line().brighter (0.3f));
        g.drawVerticalLine (area.getX(), (float) area.getY() + 4.0f, (float) area.getBottom() - 4.0f);
        area.removeFromLeft (12);

        auto shortName = proc.getName().fromFirstOccurrenceOf ("KRD - ", false, false);
        if (shortName.isEmpty()) shortName = proc.getName();
        g.setColour (text());
        g.setFont (font (17.0f, true));
        auto nameW = GlyphArrangement::getStringWidthInt (font (17.0f, true), shortName.toUpperCase()) + 4;
        g.drawText (shortName.toUpperCase(), area.removeFromLeft (nameW), Justification::centredLeft);
        if (proc.tagline().isNotEmpty())
        {
            area.removeFromLeft (12);
            g.setColour (dim());
            g.setFont (font (12.0f));
            g.drawText (proc.tagline(), area.withRight (presetButton.getX() - 10), Justification::centredLeft, true);
        }
    }

    //==========================================================================
    KordEditor::KordEditor (KordProcessor& p)
        : AudioProcessorEditor (p), proc (p), accent (p.accent()),
          inMeter (&p.inLevel, "IN"), outMeter (&p.outLevel, "OUT"), header (p)
    {
        addAndMakeVisible (header);
        if (p.param ("in") != nullptr)  { inKnob  = std::make_unique<Knob> (p, "in", "Input", Knob::Size::small);   inKnob->setBipolar (true);  addAndMakeVisible (*inKnob); }
        if (p.param ("out") != nullptr) { outKnob = std::make_unique<Knob> (p, "out", "Output", Knob::Size::small); outKnob->setBipolar (true); addAndMakeVisible (*outKnob); }
        if (p.param ("mix") != nullptr) { mixKnob = std::make_unique<Knob> (p, "mix", "Mix", Knob::Size::small);     addAndMakeVisible (*mixKnob); }
        for (auto* m : { &inMeter, &outMeter }) { m->setAccent (accent); addAndMakeVisible (*m); }
        startTimerHz (30);
    }

    KordEditor::~KordEditor()   { stopTimer(); }

    void KordEditor::timerCallback()
    {
        if (showMeters)
        {
            if (! proc.isInstrumentPlugin()) inMeter.tick();
            outMeter.tick();
        }
        tick();
    }

    void KordEditor::paint (Graphics& g)
    {
        g.setGradientFill (ColourGradient (bg().brighter (0.03f), 0.0f, 0.0f, bg(), 0.0f, (float) getHeight(), false));
        g.fillAll();
        drawCard (g, footer.toFloat().reduced (10.0f, 6.0f).withTrimmedTop (0.0f), 8.0f);
        paintContent (g, content);
    }

    void KordEditor::resized()
    {
        auto r = getLocalBounds();
        header.setBounds (r.removeFromTop (48));
        footer = r.removeFromBottom (92);
        content = r.reduced (12, 10);

        auto f = footer.reduced (22, 12);
        const bool showIn = showMeters && ! proc.isInstrumentPlugin();
        if (inKnob)  { inKnob->setBounds (f.removeFromLeft (64)); f.removeFromLeft (6); }
        inMeter.setBounds (f.removeFromLeft (showIn ? 22 : 0));
        inMeter.setVisible (showIn);
        if (outKnob) outKnob->setBounds (f.removeFromRight (64));
        f.removeFromRight (6);
        outMeter.setBounds (f.removeFromRight (showMeters ? 22 : 0));
        outMeter.setVisible (showMeters);
        if (mixKnob) { f.removeFromRight (10); mixKnob->setBounds (f.removeFromRight (64)); }
        footerSpace = f;
        layoutContent (content);
    }

    //==========================================================================
    History::History (KordProcessor& p) : proc (p)
    {
        in.fill (-100.0f); out.fill (-100.0f); gr.fill (0.0f);
    }

    void History::tick()
    {
        in[(size_t) head]  = Decibels::gainToDecibels (proc.inLevel.takeGraphPeak(), -100.0f);
        out[(size_t) head] = Decibels::gainToDecibels (proc.outLevel.takeGraphPeak(), -100.0f);
        gr[(size_t) head]  = proc.grGraphMax.exchange (0.0f, std::memory_order_relaxed);
        head = (head + 1) % frames;
        repaint();
    }

    void History::paint (Graphics& g)
    {
        auto full = getLocalBounds().toFloat();
        drawCard (g, full, 10.0f);
        auto area = full.reduced (12.0f, 12.0f);
        Rectangle<float> curveBox;
        if (transfer)
        {
            curveBox = area.removeFromRight (jmin (area.getHeight(), area.getWidth() * 0.3f));
            area.removeFromRight (14.0f);
        }
        auto labels = area.removeFromRight (34.0f);   // dB numbers beside the graph, not on it
        auto accent = proc.accent();

        // Grid
        auto toY = [&] (float db) { return jmap (jlimit (floorDb, 0.0f, db), floorDb, 0.0f, area.getBottom(), area.getY()); };
        g.setFont (mono (10.0f));
        for (float db = 0.0f; db >= floorDb; db -= 12.0f)
        {
            g.setColour (line().withAlpha (db == 0.0f ? 0.9f : 0.45f));
            g.drawHorizontalLine ((int) toY (db), area.getX(), area.getRight());
            g.setColour (dim().withAlpha (0.7f));
            g.drawText (String ((int) db), Rectangle<float> (labels.getX() + 4.0f, toY (db) - 6.0f, 28.0f, 12.0f), Justification::left);
        }

        auto step = area.getWidth() / (float) (frames - 1);
        auto pathFor = [&] (const std::array<float, frames>& v, bool fill)
        {
            Path p;
            for (int i = 0; i < frames; ++i)
            {
                auto idx = (size_t) ((head + i) % frames);
                auto x = area.getX() + step * (float) i;
                auto y = toY (v[idx]);
                if (i == 0) p.startNewSubPath (x, fill ? area.getBottom() : y);
                if (i == 0 && fill) p.lineTo (x, y); else p.lineTo (x, y);
            }
            if (fill) { p.lineTo (area.getRight(), area.getBottom()); p.closeSubPath(); }
            return p;
        };
        g.setColour (dim().withAlpha (0.25f));
        g.fillPath (pathFor (in, true));
        g.setGradientFill (ColourGradient (accent.withAlpha (0.45f), 0.0f, area.getY(), accent.withAlpha (0.08f), 0.0f, area.getBottom(), false));
        g.fillPath (pathFor (out, true));
        g.setColour (accent);
        g.strokePath (pathFor (out, false), PathStrokeType (1.4f));

        // Gain reduction hangs from the top: 0..24 dB over the top 40%.
        Path grPath;
        grPath.startNewSubPath (area.getX(), area.getY());
        for (int i = 0; i < frames; ++i)
        {
            auto idx = (size_t) ((head + i) % frames);
            grPath.lineTo (area.getX() + step * (float) i, area.getY() + area.getHeight() * 0.4f * jlimit (0.0f, 1.0f, gr[idx] / 24.0f));
        }
        grPath.lineTo (area.getRight(), area.getY());
        grPath.closeSubPath();
        g.setColour (Colour (0xffff5a5a).withAlpha (0.55f));
        g.fillPath (grPath);

        if (thresholdDb)
        {
            auto y = toY (thresholdDb());
            g.setColour (Colours::white.withAlpha (0.5f));
            float dashes[] = { 5.0f, 4.0f };
            g.drawDashedLine ({ area.getX(), y, area.getRight(), y }, dashes, 2, 1.0f);
        }

        // Last GR as a number
        auto lastGr = gr[(size_t) ((head + frames - 1) % frames)];
        g.setColour (text());
        g.setFont (mono (12.0f));
        g.drawText ("GR " + String (lastGr > 0.05f ? -lastGr : 0.0f, 1) + " dB", area.removeFromTop (16.0f).removeFromLeft (110.0f), Justification::left);

        if (! curveBox.isEmpty())
        {
            g.setColour (Colours::black.withAlpha (0.35f));
            g.fillRoundedRectangle (curveBox, 6.0f);
            auto box = curveBox.reduced (6.0f);
            auto bx = [&] (float db) { return jmap (db, -60.0f, 0.0f, box.getX(), box.getRight()); };
            auto by = [&] (float db) { return jmap (jlimit (-60.0f, 6.0f, db), -60.0f, 0.0f, box.getBottom(), box.getY()); };
            g.setColour (line());
            for (float db = -48.0f; db < 0.0f; db += 12.0f)
            {
                g.drawVerticalLine ((int) bx (db), box.getY(), box.getBottom());
                g.drawHorizontalLine ((int) by (db), box.getX(), box.getRight());
            }
            g.setColour (dim().withAlpha (0.5f));
            g.drawLine (box.getX(), box.getBottom(), box.getRight(), box.getY(), 1.0f);
            Path curve;
            for (int i = 0; i <= 60; ++i)
            {
                auto x = -60.0f + (float) i;
                auto y = transfer (x);
                if (i == 0) curve.startNewSubPath (bx (x), by (y)); else curve.lineTo (bx (x), by (y));
            }
            g.setColour (accent);
            g.strokePath (curve, PathStrokeType (2.0f));
            auto lastIn = in[(size_t) ((head + frames - 1) % frames)];
            if (lastIn > -60.0f)
            {
                g.setColour (text());
                g.fillEllipse (Rectangle<float> (7.0f, 7.0f).withCentre ({ bx (lastIn), by (transfer (lastIn)) }));
            }
            g.setColour (dim());
            g.setFont (font (10.0f, true));
            g.drawText ("IN > OUT", curveBox.removeFromBottom (14.0f), Justification::centred);
        }
    }

    //==========================================================================
    GenericEditor::GenericEditor (KordProcessor& p, std::unique_ptr<Component> d, std::vector<Section> s, int width, int height, int ctlH)
        : KordEditor (p), display (std::move (d)), sections (std::move (s)), controlsHeight (ctlH)
    {
        if (display) addAndMakeVisible (*display);
        for (auto& sec : sections)
        {
            perSection.emplace_back();
            for (auto& it : sec.items)
            {
                Component* c = nullptr;
                switch (it.kind)
                {
                    case Item::Kind::knob:
                    case Item::Kind::bigKnob:
                    case Item::Kind::smallKnob:
                    {
                        auto size = it.kind == Item::Kind::bigKnob ? Knob::Size::large : it.kind == Item::Kind::smallKnob ? Knob::Size::small : Knob::Size::medium;
                        auto* k = new Knob (p, it.param, it.label, size);
                        k->setBipolar (it.bipolar);
                        if (it.tip.isNotEmpty()) k->setTooltip (it.tip);
                        c = k;
                        break;
                    }
                    case Item::Kind::toggle:
                    {
                        auto* sw = new Switch (p, it.param, it.label);
                        if (it.tip.isNotEmpty()) sw->setTooltip (it.tip);
                        c = sw;
                        break;
                    }
                    case Item::Kind::segments:
                        c = new Segments (p, it.param, it.label);
                        break;
                }
                controls.add (c);
                perSection.back().push_back (c);
                addAndMakeVisible (c);
            }
        }
        setSize (width, height);
    }

    GenericEditor::~GenericEditor() = default;

    void GenericEditor::tick()
    {
        if (auto* h = dynamic_cast<History*> (display.get())) h->tick();
        if (auto* t = dynamic_cast<Tickable*> (display.get())) t->tick();
        if (onTick) onTick();
    }

    void GenericEditor::layoutContent (Rectangle<int> r)
    {
        auto ctl = r.removeFromBottom (display ? controlsHeight : r.getHeight());
        if (display) { r.removeFromBottom (10); display->setBounds (r); }

        sectionAreas.clear();
        float total = 0;
        for (auto& s : sections) total += s.weight;
        auto x = (float) ctl.getX();
        for (size_t i = 0; i < sections.size(); ++i)
        {
            auto w = (float) (ctl.getWidth() - 10 * ((int) sections.size() - 1)) * sections[i].weight / jmax (0.01f, total);
            auto area = Rectangle<int> ((int) x, ctl.getY(), (int) w, ctl.getHeight());
            x += w + 10.0f;
            sectionAreas.push_back (area);
            auto inner = area.reduced (12, 8);
            inner.removeFromTop (18);
            auto& items = perSection[i];
            // Switches stack in a column on the left; knobs and segments share the rest evenly.
            std::vector<Component*> toggles, others;
            for (auto* c : items) (dynamic_cast<Switch*> (c) != nullptr ? toggles : others).push_back (c);
            if (! toggles.empty())
            {
                auto col = inner.removeFromLeft (jmin (150, inner.getWidth() / 2));
                auto h = jmin (28, col.getHeight() / (int) toggles.size());
                auto top = col.withSizeKeepingCentre (col.getWidth(), h * (int) toggles.size());
                for (auto* t : toggles) t->setBounds (top.removeFromTop (h).reduced (0, 2));
                inner.removeFromLeft (8);
            }
            if (! others.empty())
            {
                // Segment rows need room for their words: they get about twice a knob's width.
                float units = 0;
                for (auto* c : others) units += dynamic_cast<Segments*> (c) != nullptr ? 2.1f : 1.0f;
                auto unitW = (float) inner.getWidth() / jmax (1.0f, units);
                for (auto* c : others)
                {
                    auto cell = inner.removeFromLeft (roundToInt (unitW * (dynamic_cast<Segments*> (c) != nullptr ? 2.1f : 1.0f)));
                    if (auto* k = dynamic_cast<Knob*> (c))
                        k->setBounds (cell.withSizeKeepingCentre (jmin (cell.getWidth(), k->preferredWidth() + 16), cell.getHeight()));
                    else
                    {
                        auto w = jmin (cell.getWidth() - 6, 300);
                        c->setBounds (cell.withSizeKeepingCentre (w, jmin (cell.getHeight(), 48)));
                        if (auto* seg = dynamic_cast<Segments*> (c); seg != nullptr && seg->rowsNeeded() == 2)
                            c->setBounds (cell.withSizeKeepingCentre (w, jmin (cell.getHeight(), 72)));
                    }
                }
            }
        }
    }

    void GenericEditor::paintContent (Graphics& g, Rectangle<int>)
    {
        for (size_t i = 0; i < sectionAreas.size(); ++i)
        {
            drawCard (g, sectionAreas[i].toFloat(), 10.0f);
            drawSectionTitle (g, sectionAreas[i].reduced (12, 8).removeFromTop (14), sections[i].title, proc.accent());
        }
    }
}
