#include "Theme.h"

namespace mixchive::theme
{
    using namespace juce;

    const std::vector<std::pair<String, String>>& colourKeys()
    {
        static const std::vector<std::pair<String, String>> keys {
            { "bg",       "Background" },
            { "panel",    "Panels and lanes" },
            { "raised",   "Buttons and slots" },
            { "line",     "Lines and grid" },
            { "text",     "Text" },
            { "dim",      "Secondary text" },
            { "accent",   "Accent" },
            { "good",     "Meters and pass" },
            { "warn",     "Latency and warnings" },
            { "bad",      "Clipping and errors" },
            { "playhead", "Playhead" },
        };
        return keys;
    }

    static Theme make (const String& name, std::initializer_list<uint32> argb)
    {
        Theme t;
        t.name = name;
        t.builtIn = true;
        auto it = argb.begin();
        for (auto& [key, label] : colourKeys())
            t.colours.push_back ({ key, Colour (*it++) });
        return t;
    }

    std::vector<Theme> builtInThemes()
    {
        //                 bg          panel       raised      line        text        dim         accent      good        warn        bad         playhead
        return {
            // Default: neutral near-black (no colour cast), strong contrast, same accent as Midnight.
            make ("Studio Dark", { 0xff070707, 0xff0e0e0f, 0xff17171a, 0xff2a2a2e, 0xfff5f5f6, 0xff9a9aa2, 0xff59b8ff, 0xff32dc7c, 0xffffb526, 0xffff4a4a, 0xffffffff }),
            make ("Midnight", { 0xff0b0d10, 0xff13171c, 0xff1b2027, 0xff2a313b, 0xffeef2f6, 0xff8d97a5, 0xff59b8ff, 0xff3ddc84, 0xffffc040, 0xffff5a5a, 0xffffffff }),
            make ("Graphite", { 0xff1c1c1e, 0xff262628, 0xff323235, 0xff434347, 0xffe8e8ea, 0xff9c9ca3, 0xff4aa3ff, 0xff4cd964, 0xffffcc33, 0xffff453a, 0xffffffff }),
            make ("Ember",    { 0xff1a1d20, 0xff24282c, 0xff2f3439, 0xff3e454c, 0xffeceff1, 0xff929ba3, 0xffff9a3c, 0xff9be15d, 0xffffd166, 0xffff5d5d, 0xffffe2b0 }),
            make ("Deep Blue",{ 0xff0d1220, 0xff141b2d, 0xff1d263d, 0xff2b3753, 0xffe6ecff, 0xff8a95b5, 0xff7c9cff, 0xff4fe0b0, 0xfff7c948, 0xffff6b81, 0xffffffff }),
            make ("Daylight", { 0xffe7e9ed, 0xfff4f5f7, 0xffffffff, 0xffc7ccd4, 0xff15181d, 0xff5b6370, 0xff0a6cff, 0xff12a150, 0xffc98a00, 0xffd92d2d, 0xff15181d }),
        };
    }

    Colour Theme::get (const String& key) const
    {
        for (auto& [k, c] : colours)
            if (k == key)
                return c;
        return Colours::magenta;
    }

    void Theme::set (const String& key, Colour c)
    {
        for (auto& [k, existing] : colours)
            if (k == key) { existing = c; return; }
        colours.push_back ({ key, c });
    }

    std::unique_ptr<XmlElement> Theme::toXml() const
    {
        auto xml = std::make_unique<XmlElement> ("MIXCHIVE_THEME");
        xml->setAttribute ("name", name);
        for (auto& [k, c] : colours)
        {
            auto* e = xml->createNewChildElement ("COLOUR");
            e->setAttribute ("key", k);
            e->setAttribute ("value", "#" + c.toDisplayString (true));
        }
        return xml;
    }

    std::optional<Theme> Theme::fromXml (const XmlElement& xml)
    {
        if (! xml.hasTagName ("MIXCHIVE_THEME"))
            return std::nullopt;

        // Start from Midnight so a theme missing a key still works.
        auto t = builtInThemes().front();
        t.name = xml.getStringAttribute ("name", "Custom");
        t.builtIn = false;

        for (auto* e : xml.getChildWithTagNameIterator ("COLOUR"))
            t.set (e->getStringAttribute ("key"), Colour::fromString (e->getStringAttribute ("value").removeCharacters ("#")));

        return t;
    }

    void apply (const Theme& t)
    {
        bg = t.get ("bg");           panel = t.get ("panel");    raised = t.get ("raised");
        line = t.get ("line");       text = t.get ("text");      dim = t.get ("dim");
        accent = t.get ("accent");   good = t.get ("good");      warn = t.get ("warn");
        bad = t.get ("bad");         playhead = t.get ("playhead");
    }

    Theme current (const String& name)
    {
        Theme t;
        t.name = name;
        t.colours = { { "bg", bg }, { "panel", panel }, { "raised", raised }, { "line", line }, { "text", text },
                      { "dim", dim }, { "accent", accent }, { "good", good }, { "warn", warn }, { "bad", bad },
                      { "playhead", playhead } };
        return t;
    }

    const Array<Colour>& trackPalette()
    {
        // Console-style track colours: saturated but not candy, readable on near-black.
        // Order matches theme::colours (red, orange, amber, green, teal, blue, indigo, purple, pink, slate).
        static const Array<Colour> palette {
            Colour (0xffe2453e), Colour (0xffee7a2b), Colour (0xffe6b23a), Colour (0xff3bb86a), Colour (0xff2aa8a0),
            Colour (0xff3a7fdc), Colour (0xff6366e8), Colour (0xff9a64e6), Colour (0xffdd4f93), Colour (0xff7d8796)
        };
        return palette;
    }

    Colour forStatus (const String& s)
    {
        if (s == "pass" || s == "ok")                         return good;
        if (s == "warn" || s == "empty" || s == "running")    return warn;
        if (s == "fail" || s == "crash" || s == "timeout"
            || s == "error" || s == "blacklisted")            return bad;
        return dim;
    }

    Font mono (float size)
    {
        return Font (FontOptions (Font::getDefaultMonospacedFontName(), size, Font::plain));
    }

    Font counter (float size)
    {
        static const bool hasDin = Font::findAllTypefaceNames().contains ("DIN Alternate");
        return hasDin ? Font (FontOptions ("DIN Alternate", size, Font::bold)) : mono (size);
    }

    Font ui (float size, bool bold)
    {
        return Font (FontOptions (size, bold ? Font::bold : Font::plain));
    }

    //==========================================================================
    LookAndFeel::LookAndFeel()  { refresh(); }

    void LookAndFeel::refresh()
    {
        auto isLight = bg.getPerceivedBrightness() > 0.5f;
        auto onAccent = accent.getPerceivedBrightness() > 0.6f ? Colour (0xff101214) : Colours::white;

        setColourScheme (LookAndFeel_V4::ColourScheme (bg, panel, raised, line, text, raised, text, accent, text));

        setColour (ResizableWindow::backgroundColourId, bg);
        setColour (DocumentWindow::textColourId, text);
        setColour (TextButton::buttonColourId, raised);
        setColour (TextButton::buttonOnColourId, accent);
        setColour (TextButton::textColourOffId, text);
        setColour (TextButton::textColourOnId, onAccent);
        setColour (ToggleButton::tickColourId, accent);
        setColour (ToggleButton::tickDisabledColourId, dim);
        setColour (ToggleButton::textColourId, text);
        setColour (Label::textColourId, text);
        setColour (Label::textWhenEditingColourId, text);
        setColour (Label::backgroundWhenEditingColourId, panel);
        setColour (Label::outlineWhenEditingColourId, accent);
        setColour (TextEditor::backgroundColourId, panel);
        setColour (TextEditor::outlineColourId, line);
        setColour (TextEditor::focusedOutlineColourId, accent);
        setColour (TextEditor::textColourId, text);
        setColour (TextEditor::highlightColourId, accent.withAlpha (0.35f));
        setColour (CaretComponent::caretColourId, accent);
        setColour (ListBox::backgroundColourId, panel);
        setColour (ListBox::outlineColourId, line);
        setColour (TableHeaderComponent::backgroundColourId, raised);
        setColour (TableHeaderComponent::textColourId, dim);
        setColour (TableHeaderComponent::outlineColourId, line);
        setColour (TableHeaderComponent::highlightColourId, accent.withAlpha (0.2f));
        setColour (ComboBox::backgroundColourId, raised);
        setColour (ComboBox::outlineColourId, line);
        setColour (ComboBox::textColourId, text);
        setColour (ComboBox::arrowColourId, dim);
        setColour (PopupMenu::backgroundColourId, panel);
        setColour (PopupMenu::highlightedBackgroundColourId, accent.withAlpha (0.3f));
        setColour (PopupMenu::textColourId, text);
        setColour (PopupMenu::highlightedTextColourId, text);
        setColour (PopupMenu::headerTextColourId, dim);
        setColour (ScrollBar::thumbColourId, line.brighter (isLight ? -0.1f : 0.25f));
        setColour (TabbedComponent::backgroundColourId, bg);
        setColour (TabbedComponent::outlineColourId, line);
        setColour (ProgressBar::backgroundColourId, raised);
        setColour (ProgressBar::foregroundColourId, accent);
        setColour (AlertWindow::backgroundColourId, panel);
        setColour (AlertWindow::textColourId, text);
        setColour (AlertWindow::outlineColourId, line);
        setColour (Slider::thumbColourId, text);
        setColour (Slider::trackColourId, accent);
        setColour (Slider::backgroundColourId, raised);
        setColour (Slider::rotarySliderFillColourId, accent);
        setColour (Slider::rotarySliderOutlineColourId, raised);
        setColour (Slider::textBoxTextColourId, text);
        setColour (Slider::textBoxBackgroundColourId, panel);
        setColour (Slider::textBoxOutlineColourId, line);
        setColour (TooltipWindow::backgroundColourId, raised);
        setColour (TooltipWindow::textColourId, text);
        setColour (TooltipWindow::outlineColourId, line);
        setColour (DirectoryContentsDisplayComponent::highlightColourId, accent.withAlpha (0.3f));
        setColour (DirectoryContentsDisplayComponent::textColourId, text);
        setColour (FileBrowserComponent::currentPathBoxBackgroundColourId, raised);
        setColour (FileBrowserComponent::currentPathBoxTextColourId, text);
        setColour (FileBrowserComponent::filenameBoxBackgroundColourId, raised);
        setColour (FileBrowserComponent::filenameBoxTextColourId, text);
    }

    void LookAndFeel::drawButtonBackground (Graphics& g, Button& b, const Colour& base, bool over, bool down)
    {
        auto r = b.getLocalBounds().toFloat().reduced (1.0f, 1.0f);
        r.removeFromBottom (1.0f);   // room for the drop shadow
        const auto on = b.getToggleState();
        const auto isLight = bg.getPerceivedBrightness() > 0.5f;
        const auto radius = jmin (5.0f, r.getHeight() * 0.3f);
        auto c = on ? b.findColour (TextButton::buttonOnColourId) : base;
        if (! b.isEnabled()) c = c.withMultipliedAlpha (0.45f);
        else if (over && ! down) c = c.brighter (0.06f);

        // 1. Drop shadow: the key sits on the panel (gone when pressed in).
        if (! down)
        {
            g.setColour (Colours::black.withAlpha (isLight ? 0.18f : 0.55f));
            g.fillRoundedRectangle (r.translated (0.0f, 1.5f), radius);
        }

        // 2. Body: lit from above. Pressed keys flip the light (they sink in).
        auto top = down ? c.darker (0.25f) : c.brighter (on ? 0.12f : 0.16f);
        auto bottom = down ? c.darker (0.05f) : c.darker (on ? 0.22f : 0.32f);
        g.setGradientFill (ColourGradient (top, 0.0f, r.getY(), bottom, 0.0f, r.getBottom(), false));
        g.fillRoundedRectangle (r, radius);

        // 3. Lit keys glow a little from inside.
        if (on && b.isEnabled())
        {
            ColourGradient glow (c.brighter (0.5f).withAlpha (0.35f), r.getCentreX(), r.getY(),
                                 c.withAlpha (0.0f), r.getCentreX(), r.getBottom(), false);
            g.setGradientFill (glow);
            g.fillRoundedRectangle (r.reduced (1.0f), radius);
        }

        // 4. Bevel: a bright top lip and a dark bottom lip inside the edge.
        if (! isLight)
        {
            auto inner = r.reduced (1.0f);
            g.setColour (Colours::white.withAlpha (down ? 0.02f : (on ? 0.28f : 0.11f)));
            g.drawLine (inner.getX() + radius * 0.6f, inner.getY() + 0.5f, inner.getRight() - radius * 0.6f, inner.getY() + 0.5f, 1.0f);
            g.setColour (Colours::black.withAlpha (down ? 0.35f : 0.25f));
            g.drawLine (inner.getX() + radius * 0.6f, inner.getBottom() - 0.5f, inner.getRight() - radius * 0.6f, inner.getBottom() - 0.5f, 1.0f);
        }

        // 5. Rim: a hard dark outline, like a cut in a metal panel.
        g.setColour (b.hasKeyboardFocus (false) ? accent
                     : on ? c.darker (0.6f)
                     : Colours::black.withAlpha (isLight ? 0.25f : 0.85f));
        g.drawRoundedRectangle (r, radius, 1.0f);
    }

    Font LookAndFeel::getTextButtonFont (TextButton&, int h)   { return ui (jmin (14.0f, (float) h * 0.55f)); }
    Font LookAndFeel::getLabelFont (Label& l)                 { return l.getFont(); }

    int LookAndFeel::getTabButtonBestWidth (TabBarButton& b, int)
    {
        return GlyphArrangement::getStringWidthInt (ui (14.0f, true), b.getButtonText()) + 36;
    }

    void LookAndFeel::drawTabButton (TabBarButton& b, Graphics& g, bool over, bool)
    {
        auto r = b.getLocalBounds();
        auto front = b.isFrontTab();

        g.setColour (front ? text : (over ? text.withAlpha (0.8f) : dim));
        g.setFont (ui (14.0f, true));
        g.drawText (b.getButtonText(), r, Justification::centred);

        if (front)
        {
            g.setColour (accent);
            g.fillRect (r.removeFromBottom (2).reduced (10, 0));
        }
    }

    void LookAndFeel::drawLinearSlider (Graphics& g, int x, int y, int w, int h, float pos, float, float,
                                        Slider::SliderStyle style, Slider& s)
    {
        const auto trackColour = s.findColour (Slider::trackColourId);
        const auto enabled = s.isEnabled();

        if (style == Slider::LinearVertical)
        {
            const auto cx = std::round ((float) x + (float) w * 0.5f);

            // Scale ticks either side of the slot, the 0 dB one brighter
            for (int i = 0; i <= 20; ++i)
            {
                auto ty = std::round ((float) y + (float) h * (float) i / 20.0f) + 0.5f;
                auto major = i % 5 == 0;
                g.setColour (major ? dim.withAlpha (0.55f) : line.brighter (0.2f));
                auto len = major ? 6.0f : 3.0f;
                g.drawLine (cx - 11.0f - len, ty, cx - 11.0f, ty, 1.0f);
                g.drawLine (cx + 11.0f, ty, cx + 11.0f + len, ty, 1.0f);
            }

            // The slot: cut into the panel, dark inside, a lit lower lip
            Rectangle<float> slot (cx - 3.5f, (float) y - 2.0f, 7.0f, (float) h + 4.0f);
            g.setColour (Colours::black);
            g.fillRoundedRectangle (slot, 3.5f);
            g.setGradientFill (ColourGradient (Colours::black, slot.getX(), 0.0f, bg.brighter (0.06f), slot.getRight(), 0.0f, false));
            g.fillRoundedRectangle (slot.reduced (1.0f), 2.5f);
            g.setColour (Colours::white.withAlpha (0.07f));
            g.drawRoundedRectangle (slot.expanded (0.5f), 4.0f, 1.0f);

            // Level fill: the track colour, glowing in the slot below the cap
            if (enabled)
            {
                auto fill = Rectangle<float> (cx - 1.5f, pos, 3.0f, (float) (y + h) - pos);
                g.setColour (trackColour.withAlpha (0.25f));
                g.fillRoundedRectangle (fill.expanded (1.5f, 0.0f), 2.5f);
                g.setGradientFill (ColourGradient (trackColour.brighter (0.25f), 0.0f, pos, trackColour.darker (0.35f), 0.0f, (float) (y + h), false));
                g.fillRoundedRectangle (fill, 1.5f);
            }

            // The cap: a moulded console fader knob
            Rectangle<float> cap (cx - 14.0f, pos - 15.0f, 28.0f, 30.0f);
            for (int i = 3; i >= 1; --i)   // soft shadow on the panel
            {
                g.setColour (Colours::black.withAlpha (0.16f));
                g.fillRoundedRectangle (cap.translated (0.0f, (float) i * 1.3f).expanded ((float) i * 0.6f), 4.0f);
            }
            auto body = enabled ? Colour (0xff3a3d43) : Colour (0xff2a2c30);
            // Top and bottom faces angle away from the light; the middle ridge faces it.
            ColourGradient grad (body.brighter (0.55f), 0.0f, cap.getY(), body.darker (0.55f), 0.0f, cap.getBottom(), false);
            grad.addColour (0.18, body.brighter (0.25f));
            grad.addColour (0.46, body.darker (0.15f));
            grad.addColour (0.50, body.brighter (0.65f));
            grad.addColour (0.54, body.darker (0.25f));
            grad.addColour (0.82, body.darker (0.35f));
            g.setGradientFill (grad);
            g.fillRoundedRectangle (cap, 3.5f);

            // Grip ridges
            for (auto dy : { -10.0f, -7.0f, -4.0f, 4.0f, 7.0f, 10.0f })
            {
                auto line1 = cap.withSizeKeepingCentre (20.0f, 1.0f).translated (0.0f, dy);
                g.setColour (Colours::black.withAlpha (0.45f));
                g.fillRect (line1);
                g.setColour (Colours::white.withAlpha (0.09f));
                g.fillRect (line1.translated (0.0f, 1.0f));
            }

            // The indicator line in the track's colour
            auto mark = cap.withSizeKeepingCentre (22.0f, 2.0f);
            g.setColour (enabled ? trackColour.brighter (0.35f) : dim);
            g.fillRect (mark);
            g.setColour (Colours::white.withAlpha (enabled ? 0.55f : 0.2f));
            g.fillRect (mark.withHeight (0.8f));

            // Rim and a top highlight
            g.setColour (Colours::black.withAlpha (0.9f));
            g.drawRoundedRectangle (cap, 3.5f, 1.0f);
            g.setColour (Colours::white.withAlpha (0.18f));
            g.drawLine (cap.getX() + 3.0f, cap.getY() + 1.2f, cap.getRight() - 3.0f, cap.getY() + 1.2f, 1.0f);
            return;
        }

        // Horizontal: an inset groove and a round, domed thumb
        auto cy = std::round ((float) y + (float) h * 0.5f);
        Rectangle<float> groove ((float) x, cy - 3.0f, (float) w, 6.0f);
        g.setColour (Colours::black);
        g.fillRoundedRectangle (groove, 3.0f);
        g.setColour (Colours::white.withAlpha (0.06f));
        g.drawRoundedRectangle (groove.expanded (0.5f), 3.5f, 1.0f);
        if (enabled)
        {
            auto fill = Rectangle<float> ((float) x + 1.0f, cy - 1.5f, jmax (0.0f, pos - (float) x - 1.0f), 3.0f);
            g.setGradientFill (ColourGradient (trackColour.darker (0.3f), fill.getX(), 0.0f, trackColour.brighter (0.2f), fill.getRight(), 0.0f, false));
            g.fillRoundedRectangle (fill, 1.5f);
        }
        auto thumb = Rectangle<float> (pos - 7.0f, cy - 7.0f, 14.0f, 14.0f);
        g.setColour (Colours::black.withAlpha (0.5f));
        g.fillEllipse (thumb.translated (0.0f, 1.5f));
        g.setGradientFill (ColourGradient (Colour (0xffe9eaec), thumb.getCentreX(), thumb.getY(), Colour (0xff8d9096), thumb.getCentreX(), thumb.getBottom(), false));
        g.fillEllipse (thumb);
        g.setColour (Colours::black.withAlpha (0.7f));
        g.drawEllipse (thumb, 1.0f);
        g.setColour (Colours::white.withAlpha (0.7f));
        g.fillEllipse (thumb.reduced (4.5f).translated (0.0f, -1.5f).withHeight (2.5f));
    }

    void LookAndFeel::drawRotarySlider (Graphics& g, int x, int y, int w, int h, float pos, float start, float end, Slider& s)
    {
        auto r = Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (2.0f);
        auto size = jmin (r.getWidth(), r.getHeight());
        r = r.withSizeKeepingCentre (size, size);
        auto centre = r.getCentre();
        auto radius = size * 0.5f;
        const auto valueColour = s.findColour (Slider::rotarySliderFillColourId);

        // Value ring in a dark groove
        Path track;
        track.addCentredArc (centre.x, centre.y, radius - 2, radius - 2, 0.0f, start, end, true);
        g.setColour (Colours::black.withAlpha (0.8f));
        g.strokePath (track, PathStrokeType (4.0f, PathStrokeType::curved, PathStrokeType::rounded));

        auto mid = (bool) s.getProperties()["fromStart"] ? start : (start + end) * 0.5f;   // most knobs light up from the centre
        auto angle = start + pos * (end - start);
        Path value;
        value.addCentredArc (centre.x, centre.y, radius - 2, radius - 2, 0.0f, jmin (mid, angle), jmax (mid, angle), true);
        g.setColour (valueColour.withAlpha (0.3f));
        g.strokePath (value, PathStrokeType (5.0f, PathStrokeType::curved, PathStrokeType::rounded));
        g.setColour (valueColour);
        g.strokePath (value, PathStrokeType (2.5f, PathStrokeType::curved, PathStrokeType::rounded));

        // The knob: a skirt, then a machined cap lit from the top left
        auto skirt = r.reduced (radius * 0.22f);
        g.setColour (Colours::black.withAlpha (0.6f));
        g.fillEllipse (skirt.translated (0.0f, 1.8f));
        g.setGradientFill (ColourGradient (Colour (0xff4a4d53), skirt.getCentreX(), skirt.getY(), Colour (0xff141518), skirt.getCentreX(), skirt.getBottom(), false));
        g.fillEllipse (skirt);
        g.setColour (Colours::black);
        g.drawEllipse (skirt, 1.0f);

        auto cap = skirt.reduced (skirt.getWidth() * 0.12f);
        ColourGradient face (Colour (0xff5b5f66), cap.getX() + cap.getWidth() * 0.3f, cap.getY() + cap.getHeight() * 0.25f,
                             Colour (0xff1f2125), cap.getRight(), cap.getBottom(), true);
        g.setGradientFill (face);
        g.fillEllipse (cap);
        g.setColour (Colours::white.withAlpha (0.16f));
        g.drawEllipse (cap.reduced (0.5f), 1.0f);

        // Pointer: a bright line from near the centre to the edge
        g.setColour (Colours::black.withAlpha (0.6f));
        g.drawLine (Line<float> (centre.getPointOnCircumference (radius * 0.2f, angle), centre.getPointOnCircumference (cap.getWidth() * 0.48f, angle)).withShortenedStart (0.0f), 3.2f);
        g.setColour (text);
        g.drawLine (Line<float> (centre.getPointOnCircumference (radius * 0.2f, angle), centre.getPointOnCircumference (cap.getWidth() * 0.46f, angle)), 1.8f);
    }
}
