// The Import stems window: pick the files, check the roles and what the checkup found, pick options,
// "Import to session".
//
// Its own look: a header with live counts, a drop zone, one card per file (role colour, mini
// waveform, checkup result, role menu, chain chip), option cards with switches, and a glowing
// Import button. Everything is drawn from the theme's colours, so it follows the active theme.

#include "FitWindow.h"
#include "StemImport.h"
#include "Views.h"
#include "Theme.h"

namespace mixchive
{
    using namespace juce;
    using namespace stems;

    namespace importui
    {
        //== Colours and icons =====================================================
        Colour roleColour (Role r)
        {
            switch (r)
            {
                case Role::beat:        return Colour (0xff8f7bff);
                case Role::leadVocal:   return Colour (0xffff5c8a);
                case Role::doubleVocal: return Colour (0xffff8fb1);
                case Role::adlib:       return Colour (0xffffb23e);
                case Role::harmony:     return Colour (0xffd78bff);
                case Role::fxVocal:     return Colour (0xff3fd9c9);
                case Role::kick:        return Colour (0xffff6a3d);
                case Role::bass:        return Colour (0xffe8463a);
                case Role::drums:       return Colour (0xfff2c94c);
                case Role::music:       return Colour (0xff4fc3f7);
                case Role::fx:          return Colour (0xff7be38b);
                case Role::roughMix:    return Colour (0xffb0b6c3);
                case Role::ignore:      return Colour (0xff55585f);
                default:                return Colour (0xff9aa0ab);
            }
        }

        // Line icons in a 24 x 24 box, stroked
        Path icon (const String& name)
        {
            Path p;
            if (name == "stems")
            {
                for (int i = 0; i < 3; ++i)
                    p.addRoundedRectangle (3.0f, 5.0f + (float) i * 6.0f, 18.0f, 4.0f, 2.0f);
            }
            else if (name == "folder")
            {
                p.startNewSubPath (3, 7); p.lineTo (3, 19); p.lineTo (21, 19); p.lineTo (21, 9); p.lineTo (11, 9); p.lineTo (9, 6); p.lineTo (3, 6); p.closeSubPath();
            }
            else if (name == "files")
            {
                p.startNewSubPath (6, 3); p.lineTo (14, 3); p.lineTo (19, 8); p.lineTo (19, 21); p.lineTo (6, 21); p.closeSubPath();
                p.startNewSubPath (14, 3); p.lineTo (14, 8); p.lineTo (19, 8);
                p.startNewSubPath (12.5f, 11); p.lineTo (12.5f, 18); p.startNewSubPath (9, 14.5f); p.lineTo (16, 14.5f);
            }
            else if (name == "drop")
            {
                p.startNewSubPath (12, 3); p.lineTo (12, 14); p.startNewSubPath (7.5f, 9.5f); p.lineTo (12, 14); p.lineTo (16.5f, 9.5f);
                p.startNewSubPath (3, 14); p.lineTo (3, 20); p.lineTo (21, 20); p.lineTo (21, 14);
            }
            else if (name == "arrow")
            {
                p.startNewSubPath (4, 12); p.lineTo (19, 12); p.startNewSubPath (13, 6); p.lineTo (19, 12); p.lineTo (13, 18);
            }
            else if (name == "check")
            {
                p.startNewSubPath (5, 12.5f); p.lineTo (10, 17); p.lineTo (19, 7);
            }
            else if (name == "session")
            {
                p.addRoundedRectangle (3.0f, 4.0f, 18.0f, 16.0f, 3.0f);
                p.startNewSubPath (12, 8); p.lineTo (12, 16); p.startNewSubPath (8, 12); p.lineTo (16, 12);
            }
            else if (name == "tempo")
            {
                p.startNewSubPath (8, 3); p.lineTo (16, 3); p.lineTo (20, 21); p.lineTo (4, 21); p.closeSubPath();
                p.startNewSubPath (12, 17); p.lineTo (17, 6);
            }
            else if (name == "lineup")
            {
                p.startNewSubPath (6, 2); p.lineTo (6, 22);
                p.addRoundedRectangle (6.0f, 5.0f, 13.0f, 3.0f, 1.5f);
                p.addRoundedRectangle (6.0f, 10.5f, 9.0f, 3.0f, 1.5f);
                p.addRoundedRectangle (6.0f, 16.0f, 15.0f, 3.0f, 1.5f);
            }
            else if (name == "chain")
            {
                p.addRoundedRectangle (2.0f, 8.5f, 11.0f, 7.0f, 3.5f);
                p.addRoundedRectangle (11.0f, 8.5f, 11.0f, 7.0f, 3.5f);
            }
            else if (name == "sends")
            {
                p.addEllipse (3, 10, 4, 4);
                p.addCentredArc (5, 12, 7, 7, 0, 0.6f, MathConstants<float>::pi - 0.6f, true);
                p.addCentredArc (5, 12, 12, 12, 0, 0.7f, MathConstants<float>::pi - 0.7f, true);
                p.addCentredArc (5, 12, 17, 17, 0, 0.8f, MathConstants<float>::pi - 0.8f, true);
            }
            else if (name == "match")
            {
                for (int i = 0; i < 3; ++i)
                {
                    auto x = 6.0f + (float) i * 6.0f, k = i == 0 ? 15.0f : i == 1 ? 8.0f : 12.0f;
                    p.startNewSubPath (x, 3); p.lineTo (x, 21);
                    p.addEllipse (x - 2.2f, k - 2.2f, 4.4f, 4.4f);
                }
            }
            else if (name == "ref")
            {
                p.addCentredArc (12, 13, 8, 8, 0, -MathConstants<float>::halfPi, MathConstants<float>::halfPi, true);
                p.addRoundedRectangle (3.0f, 13.0f, 4.0f, 7.0f, 1.5f);
                p.addRoundedRectangle (17.0f, 13.0f, 4.0f, 7.0f, 1.5f);
            }
            else if (name == "rec")
            {
                p.addEllipse (3.5f, 3.5f, 17.0f, 17.0f);
                p.addEllipse (8.5f, 8.5f, 7.0f, 7.0f);
            }
            else if (name == "close")
            {
                p.startNewSubPath (7, 7); p.lineTo (17, 17); p.startNewSubPath (17, 7); p.lineTo (7, 17);
            }
            return p;
        }

        void drawIcon (Graphics& g, const String& name, Rectangle<float> box, Colour c, float thickness = 1.7f)
        {
            auto p = icon (name);
            p.applyTransform (AffineTransform::scale (box.getWidth() / 24.0f, box.getHeight() / 24.0f).translated (box.getX(), box.getY()));
            g.setColour (c);
            g.strokePath (p, PathStrokeType (thickness * box.getWidth() / 24.0f, PathStrokeType::curved, PathStrokeType::rounded));
        }

        float pillWidth (const String& text, float fontSize = 10.5f)
        {
            return GlyphArrangement::getStringWidth (theme::ui (fontSize, true), text) + 18.0f;
        }

        void pill (Graphics& g, Rectangle<float> r, Colour c, const String& text, float fontSize = 10.5f, bool filled = false)
        {
            g.setColour (c.withAlpha (filled ? 0.9f : 0.13f));
            g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
            g.setColour (c.withAlpha (filled ? 1.0f : 0.42f));
            g.drawRoundedRectangle (r.reduced (0.5f), r.getHeight() * 0.5f, 1.0f);
            g.setColour (filled ? Colours::black.withAlpha (0.85f) : c.brighter (0.25f));
            g.setFont (theme::ui (fontSize, true));
            g.drawText (text, r, Justification::centred, false);
        }

        //== Buttons ==============================================================
        class FancyButton : public Button
        {
        public:
            enum class Kind { primary, secondary, chip, ghost };

            FancyButton (const String& text, Kind k, const String& iconName_ = {}) : Button (text), kind (k), iconName (iconName_)
            {
                setMouseCursor (MouseCursor::PointingHandCursor);
            }

            Kind kind;
            String iconName;
            Colour tint;              // chips: the colour when on
            float shimmer = -1.0f;    // primary: 0..1 while busy

            void paintButton (Graphics& g, bool over, bool down) override
            {
                auto r = getLocalBounds().toFloat().reduced (kind == Kind::primary ? 8.0f : 1.0f);
                auto radius = kind == Kind::chip ? r.getHeight() * 0.5f : 10.0f;
                auto on = getToggleState();
                auto enabled = isEnabled();
                Colour fg = theme::text;

                if (kind == Kind::primary)
                {
                    if (enabled)
                    {
                        Path body;
                        body.addRoundedRectangle (r, radius);
                        DropShadow (theme::accent.withAlpha (over ? 0.6f : 0.4f), over ? 22 : 16, { 0, 4 }).drawForPath (g, body);
                        auto top = theme::accent.brighter (over ? 0.35f : 0.18f), bottom = theme::accent.darker (down ? 0.6f : 0.35f);
                        g.setGradientFill (ColourGradient (top, r.getX(), r.getY(), bottom, r.getRight(), r.getBottom(), false));
                        g.fillPath (body);
                        g.setGradientFill (ColourGradient (Colours::white.withAlpha (0.25f), 0, r.getY(), Colours::white.withAlpha (0.0f), 0, r.getCentreY(), false));
                        g.fillRoundedRectangle (r.withHeight (r.getHeight() * 0.55f).reduced (1.0f), radius - 1.0f);
                        if (shimmer >= 0.0f)
                        {
                            Graphics::ScopedSaveState s (g);
                            g.reduceClipRegion (body);
                            auto x = r.getX() - 60.0f + (r.getWidth() + 120.0f) * shimmer;
                            ColourGradient sh (Colours::white.withAlpha (0.0f), x - 60, 0, Colours::white.withAlpha (0.0f), x + 60, 0, false);
                            sh.addColour (0.5, Colours::white.withAlpha (0.35f));
                            g.setGradientFill (sh);
                            g.fillRect (r);
                        }
                        g.setColour (Colours::white.withAlpha (0.18f));
                        g.drawRoundedRectangle (r.reduced (0.5f), radius, 1.0f);
                        fg = Colours::white;
                    }
                    else
                    {
                        g.setColour (theme::raised);
                        g.fillRoundedRectangle (r, radius);
                        g.setColour (theme::line);
                        g.drawRoundedRectangle (r.reduced (0.5f), radius, 1.0f);
                        fg = theme::dim.withAlpha (0.6f);
                    }
                }
                else if (kind == Kind::secondary)
                {
                    auto base = theme::raised.brighter (down ? 0.18f : over ? 0.1f : 0.04f);
                    g.setGradientFill (ColourGradient (base.brighter (0.06f), 0, r.getY(), base.darker (0.12f), 0, r.getBottom(), false));
                    g.fillRoundedRectangle (r, radius);
                    g.setColour (over ? theme::accent.withAlpha (0.75f) : theme::line.brighter (0.3f));
                    g.drawRoundedRectangle (r.reduced (0.5f), radius, 1.0f);
                    g.setColour (Colours::white.withAlpha (0.07f));
                    g.drawHorizontalLine ((int) r.getY() + 1, r.getX() + radius, r.getRight() - radius);
                    fg = enabled ? theme::text : theme::dim;
                }
                else if (kind == Kind::chip)
                {
                    auto c = tint.isTransparent() ? theme::accent : tint;
                    if (on && enabled)
                    {
                        g.setColour (c.withAlpha (over ? 0.32f : 0.2f));
                        g.fillRoundedRectangle (r, radius);
                        g.setColour (c.withAlpha (0.9f));
                        g.drawRoundedRectangle (r.reduced (0.5f), radius, 1.2f);
                        fg = c.brighter (0.35f);
                    }
                    else
                    {
                        g.setColour (theme::raised.withAlpha (over ? 1.0f : 0.7f));
                        g.fillRoundedRectangle (r, radius);
                        g.setColour (theme::line.brighter (0.2f));
                        g.drawRoundedRectangle (r.reduced (0.5f), radius, 1.0f);
                        fg = theme::dim;
                    }
                    if (! enabled) fg = fg.withAlpha (0.4f);
                }
                else
                {
                    if (over)
                    {
                        g.setColour (theme::raised.brighter (0.05f));
                        g.fillRoundedRectangle (r, radius);
                    }
                    fg = over ? theme::text : theme::dim;
                }

                auto font = theme::ui (kind == Kind::primary ? 15.0f : kind == Kind::chip ? 11.0f : 13.0f, kind != Kind::ghost || getButtonText().isEmpty());
                auto text = getButtonText();
                auto textW = text.isEmpty() ? 0.0f : GlyphArrangement::getStringWidth (font, text);
                auto iconSize = kind == Kind::primary ? 18.0f : kind == Kind::chip ? 13.0f : 16.0f;
                auto hasIcon = iconName.isNotEmpty();
                auto gap = hasIcon && textW > 0 ? 8.0f : 0.0f;
                auto total = textW + (hasIcon ? iconSize + gap : 0.0f);
                auto x = r.getCentreX() - total * 0.5f;
                auto iconFirst = kind != Kind::primary;   // the primary button's arrow comes after the text
                g.setFont (font);
                if (hasIcon && iconFirst)
                {
                    drawIcon (g, iconName, { x, r.getCentreY() - iconSize * 0.5f, iconSize, iconSize }, fg, kind == Kind::chip ? 2.2f : 1.8f);
                    x += iconSize + gap;
                }
                g.setColour (fg);
                g.drawText (text, Rectangle<float> (x, r.getY(), textW + 2.0f, r.getHeight()), Justification::centredLeft, false);
                if (hasIcon && ! iconFirst)
                    drawIcon (g, iconName, { x + textW + gap, r.getCentreY() - iconSize * 0.5f, iconSize, iconSize }, fg, 2.2f);
            }
        };

        // A switch that slides
        class Switch : public Button, private Timer
        {
        public:
            Switch() : Button ({}) { setClickingTogglesState (true); setMouseCursor (MouseCursor::PointingHandCursor); }

            void paintButton (Graphics& g, bool over, bool) override
            {
                auto r = getLocalBounds().toFloat().withSizeKeepingCentre (38.0f, 22.0f);
                auto on = theme::accent, off = theme::line.brighter (0.2f);
                g.setColour (off.interpolatedWith (on, pos));
                g.fillRoundedRectangle (r, 11.0f);
                if (pos > 0.01f)
                {
                    g.setColour (on.withAlpha (0.3f * pos));
                    g.drawRoundedRectangle (r.expanded (2.0f), 13.0f, 1.5f);
                }
                auto knob = Rectangle<float> (18.0f, 18.0f).withCentre ({ r.getX() + 11.0f + pos * 16.0f, r.getCentreY() });
                Path k; k.addEllipse (knob);
                DropShadow (Colours::black.withAlpha (0.5f), 4, { 0, 1 }).drawForPath (g, k);
                g.setColour (over ? Colours::white : Colour (0xffededf0));
                g.fillPath (k);
            }

            void clicked() override { startTimerHz (60); }
            void setOn (bool b) { setToggleState (b, dontSendNotification); pos = b ? 1.0f : 0.0f; repaint(); }

        private:
            float pos = 0.0f;
            void timerCallback() override
            {
                auto target = getToggleState() ? 1.0f : 0.0f;
                pos += (target - pos) * 0.35f;
                if (std::abs (target - pos) < 0.01f) { pos = target; stopTimer(); }
                repaint();
            }
        };

        // One option: icon, title, a line of explanation, a switch. Click anywhere on it to flip it.
        class OptionCard : public Component
        {
        public:
            OptionCard (const String& iconName_, const String& t, const String& d) : iconName (iconName_), title (t), detail (d)
            {
                addAndMakeVisible (sw);
                sw.onClick = [this] { repaint(); if (onChange) onChange(); };
                setMouseCursor (MouseCursor::PointingHandCursor);
            }

            Switch sw;
            std::function<void()> onChange;
            bool get() const { return sw.getToggleState(); }
            void set (bool b) { sw.setOn (b); repaint(); }

            void paint (Graphics& g) override
            {
                auto r = getLocalBounds().toFloat().reduced (0.5f);
                auto on = get();
                g.setGradientFill (ColourGradient (theme::raised.brighter (hover ? 0.08f : 0.03f), 0, r.getY(), theme::panel, 0, r.getBottom(), false));
                g.fillRoundedRectangle (r, 10.0f);
                g.setColour (on ? theme::accent.withAlpha (0.5f) : theme::line.brighter (hover ? 0.35f : 0.12f));
                g.drawRoundedRectangle (r, 10.0f, 1.0f);

                auto ic = Rectangle<float> (34.0f, 34.0f).withCentre ({ r.getX() + 27.0f, r.getCentreY() });
                g.setColour ((on ? theme::accent : theme::dim).withAlpha (on ? 0.16f : 0.08f));
                g.fillRoundedRectangle (ic, 9.0f);
                drawIcon (g, iconName, ic.reduced (8.0f), on ? theme::accent.brighter (0.25f) : theme::dim);

                auto textW = r.getWidth() - 54.0f - 58.0f;
                auto lines = GlyphArrangement::getStringWidth (theme::ui (11.0f), detail) > textW ? 2 : 1;
                auto blockH = 19.0f + 15.0f * (float) lines;
                auto tx = r.withTrimmedLeft (54.0f).withTrimmedRight (58.0f).withSizeKeepingCentre (textW, blockH + 2.0f);
                g.setColour (on ? theme::text : theme::text.withAlpha (0.7f));
                g.setFont (theme::ui (13.0f, true));
                g.drawText (title, tx.removeFromTop (18.0f), Justification::centredLeft, true);
                g.setColour (theme::dim);
                g.setFont (theme::ui (11.0f));
                g.drawFittedText (detail, tx.toNearestInt(), Justification::topLeft, 2, 0.9f);
            }

            void resized() override { sw.setBounds (getLocalBounds().removeFromRight (56).withSizeKeepingCentre (46, 30)); }
            void mouseUp (const MouseEvent& e) override
            {
                if (! e.mouseWasClicked()) return;
                sw.setToggleState (! get(), dontSendNotification);
                sw.clicked();
                if (sw.onClick) sw.onClick();
            }
            void mouseEnter (const MouseEvent&) override { hover = true; repaint(); }
            void mouseExit (const MouseEvent&) override  { hover = false; repaint(); }

        private:
            String iconName, title, detail;
            bool hover = false;
        };

        // Role menus look like coloured pills
        struct Look : public LookAndFeel_V4
        {
            Look()
            {
                setColour (PopupMenu::backgroundColourId, theme::raised);
                setColour (PopupMenu::textColourId, theme::text);
                setColour (PopupMenu::highlightedBackgroundColourId, theme::accent.withAlpha (0.25f));
                setColour (PopupMenu::highlightedTextColourId, theme::text);
                setColour (ScrollBar::thumbColourId, theme::line.brighter (0.4f));
                setColour (TooltipWindow::backgroundColourId, theme::raised);
                setColour (TooltipWindow::textColourId, theme::text);
                setColour (TooltipWindow::outlineColourId, theme::line);
            }

            void drawComboBox (Graphics& g, int w, int h, bool, int, int, int, int, ComboBox& box) override
            {
                auto r = Rectangle<float> ((float) w, (float) h).reduced (1.0f);
                auto c = Colour::fromString (box.getProperties()["roleColour"].toString());
                auto over = box.isMouseOver (true);
                g.setColour (c.withAlpha (over ? 0.2f : 0.12f));
                g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
                g.setColour (c.withAlpha (over ? 0.85f : 0.5f));
                g.drawRoundedRectangle (r.reduced (0.5f), r.getHeight() * 0.5f, 1.0f);
                g.setColour (c);
                g.fillEllipse (Rectangle<float> (8.0f, 8.0f).withCentre ({ r.getX() + 14.0f, r.getCentreY() }));
                Path chevron;
                auto cx = r.getRight() - 15.0f, cy = r.getCentreY();
                chevron.startNewSubPath (cx - 4.0f, cy - 2.0f); chevron.lineTo (cx, cy + 2.0f); chevron.lineTo (cx + 4.0f, cy - 2.0f);
                g.setColour (theme::dim);
                g.strokePath (chevron, PathStrokeType (1.6f, PathStrokeType::curved, PathStrokeType::rounded));
            }

            void positionComboBoxText (ComboBox& box, Label& l) override
            {
                l.setBounds (22, 0, box.getWidth() - 44, box.getHeight());
                l.setFont (theme::ui (12.0f, true));
                l.setColour (Label::textColourId, theme::text);
            }

            Font getComboBoxFont (ComboBox&) override { return theme::ui (12.0f, true); }
            Font getPopupMenuFont() override          { return theme::ui (13.5f); }

            void drawPopupMenuBackground (Graphics& g, int w, int h) override
            {
                g.fillAll (theme::raised);
                g.setColour (theme::line.brighter (0.2f));
                g.drawRect (0, 0, w, h);
            }
        };
    }

    using namespace importui;

    //==============================================================================
    class StemImportPanel : public Component, public FileDragAndDropTarget, private ListBoxModel, private Timer
    {
    public:
        explicit StemImportPanel (AppContext& c) : ctx (c)
        {
            setLookAndFeel (&look);
            for (auto* b : { &addFiles, &addFolder, &clearAll, &importButton })
                addAndMakeVisible (b);
            addFiles.onClick = [this] { choose (false); };
            addFolder.onClick = [this] { choose (true); };
            clearAll.onClick = [this] { files.clear(); overview.clear(); refresh(); };
            importButton.onClick = [this] { startImport(); };
            clearAll.setTooltip ("Empty the list");

            list.setModel (this);
            list.setRowHeight (rowH);
            list.setColour (ListBox::backgroundColourId, Colours::transparentBlack);
            list.setColour (ListBox::outlineColourId, Colours::transparentBlack);
            list.getViewport()->setScrollBarThickness (8);
            addAndMakeVisible (list);

            bool sessionHasAudio = false;
            for (auto* t : ctx.session.getTracks()) sessionHasAudio |= ! t->getClips().isEmpty();

            auto add = [this] (const char* ic, const char* t, const char* d, bool on)
            {
                auto card = std::make_unique<OptionCard> (ic, t, d);
                card->set (on);
                card->onChange = [this] { list.updateContent(); list.repaint(); updateStatus(); };
                addAndMakeVisible (*card);
                options.push_back (std::move (card));
            };
            add ("session", "New session",            "A fresh vocal template for this song. The open one is saved first.", sessionHasAudio);
            add ("tempo",   "Tempo & key",            "From the file names, or KORD listens to the beat.", true);
            add ("lineup",  "Line up on bar 1",       "Every stem shifts by the same amount, so they stay in sync.", true);
            add ("chain",   "Vocal chain",            "NS1 > Pro-Q > Auto-Tune > CLA-2A > Pro-Q > R-Vox > Sibilance", true);
            add ("sends",   "Reverb & delay sends",   "VintageVerb and H-Delay on the vocals, ready at -60 dB.", true);
            add ("match",   "Match the rough mix",    "Faders set so the stems sound like the artist's rough.", true);
            add ("ref",     "Rough mix as reference", "On a muted track, to compare with your mix.", true);
            add ("rec",     "REC track",              "Only if you'll record on this song. + Track adds one later.", false);

            setSize (1120, 800);
            refresh();
        }

        ~StemImportPanel() override
        {
            *alive = false;
            stopTimer();
            list.setModel (nullptr);
            setLookAndFeel (nullptr);
        }

        // For the preview image: files that were already checked
        void setAnalysed (std::vector<FileInfo> fs)
        {
            files = std::move (fs);
            for (auto& f : files) makeOverview (f);
            checkTogether (files);
            refresh();
        }

        //== Drawing ===========================================================
        void paint (Graphics& g) override
        {
            auto b = getLocalBounds().toFloat();
            g.setGradientFill (ColourGradient (theme::bg.brighter (0.05f), 0, 0, theme::bg, 0, b.getBottom(), false));
            g.fillAll();

            // Header: a soft accent glow, the stems badge, title, live counts
            auto head = headerArea.toFloat();
            ColourGradient glow (theme::accent.withAlpha (0.16f), head.getX() + 30.0f, head.getY(),
                                 theme::accent.withAlpha (0.0f), head.getX() + 520.0f, head.getY() + 200.0f, true);
            g.setGradientFill (glow);
            g.fillRect (b);

            auto badge = Rectangle<float> (48.0f, 48.0f).withPosition (head.getX(), head.getCentreY() - 24.0f);
            {
                Path bp; bp.addRoundedRectangle (badge, 13.0f);
                DropShadow (theme::accent.withAlpha (0.45f), 18, { 0, 4 }).drawForPath (g, bp);
                g.setGradientFill (ColourGradient (theme::accent.brighter (0.25f), badge.getX(), badge.getY(),
                                                   theme::accent.darker (0.5f), badge.getRight(), badge.getBottom(), false));
                g.fillPath (bp);
                drawIcon (g, "stems", badge.reduced (12.0f), Colours::white, 2.4f);
            }

            auto tx = head.withTrimmedLeft (64.0f);
            g.setColour (theme::text);
            g.setFont (theme::ui (23.0f, true));
            g.drawText ("Import stems", tx.withHeight (28.0f).withY (head.getCentreY() - 25.0f), Justification::centredLeft, false);
            g.setColour (theme::dim);
            g.setFont (theme::ui (12.5f));
            g.drawText ("Beat, vocals and a rough mix in. A ready-to-mix session out.",
                        tx.withHeight (18.0f).withY (head.getCentreY() + 5.0f), Justification::centredLeft, false);

            // Live counts, right-aligned
            int n = 0, vox = 0, toCheck = 0, checking = 0;
            for (auto& f : files)
            {
                if (! f.import || f.role == Role::ignore) continue;
                ++n;
                vox += isVocal (f.role) ? 1 : 0;
                toCheck += f.issues.isEmpty() ? 0 : 1;
                checking += f.analysed ? 0 : 1;
            }
            if (n > 0)
            {
                std::vector<std::pair<String, Colour>> chips;
                chips.push_back ({ String (n) + (n == 1 ? " FILE" : " FILES"), theme::text.withAlpha (0.85f) });
                chips.push_back ({ String (vox) + (vox == 1 ? " VOCAL" : " VOCALS"), roleColour (Role::leadVocal) });
                if (checking > 0)       chips.push_back ({ "CHECKING " + String (checking), theme::accent });
                else if (toCheck > 0)   chips.push_back ({ String (toCheck) + " TO CHECK", theme::warn });
                else                    chips.push_back ({ "ALL CLEAR", theme::good });
                auto x = head.getRight();
                for (auto it = chips.rbegin(); it != chips.rend(); ++it)
                {
                    auto w = pillWidth (it->first, 11.0f) + 8.0f;
                    x -= w;
                    pill (g, { x, head.getCentreY() - 13.0f, w, 26.0f }, it->second, it->first, 11.0f);
                    x -= 8.0f;
                }
            }

            // Drop zone
            auto dz = dropArea.toFloat();
            auto hot = dragOver;
            g.setColour (hot ? theme::accent.withAlpha (0.12f) : theme::panel.withAlpha (0.9f));
            g.fillRoundedRectangle (dz, 14.0f);
            Path border, dashed;
            border.addRoundedRectangle (dz.reduced (1.0f), 14.0f);
            const float dashes[] = { 7.0f, 5.0f };
            PathStrokeType (1.4f).createDashedStroke (dashed, border, dashes, 2);
            g.setColour (hot ? theme::accent : theme::line.brighter (0.5f));
            g.fillPath (dashed);
            if (files.empty())
            {
                auto inner = dz.reduced (24.0f, 18.0f);
                auto blockTop = inner.getCentreY() - 92.0f;
                auto circle = Rectangle<float> (60.0f, 60.0f).withCentre ({ inner.getCentreX(), blockTop + 30.0f });
                g.setColour (theme::accent.withAlpha (hot ? 0.3f : 0.13f));
                g.fillEllipse (circle);
                g.setColour (theme::accent.withAlpha (0.35f));
                g.drawEllipse (circle.expanded (6.0f), 1.0f);
                drawIcon (g, "drop", circle.reduced (16.0f), theme::accent.brighter (0.3f), 2.2f);
                g.setColour (theme::text);
                g.setFont (theme::ui (17.0f, true));
                g.drawText (hot ? "Drop to add" : "Drop your stems here", inner.withY (circle.getBottom() + 14.0f).withHeight (24.0f), Justification::centred, false);
                g.setColour (theme::dim);
                g.setFont (theme::ui (12.0f));
                g.drawText ("A whole folder works too. WAV, AIFF, FLAC, MP3 or M4A.",
                            inner.withY (circle.getBottom() + 40.0f).withHeight (18.0f), Justification::centred, false);
            }
            else
            {
                auto inner = dz.reduced (18.0f, 0.0f);
                drawIcon (g, "drop", Rectangle<float> (20.0f, 20.0f).withCentre ({ inner.getX() + 10.0f, inner.getCentreY() }), hot ? theme::accent : theme::dim, 1.8f);
                g.setColour (hot ? theme::accent : theme::dim);
                g.setFont (theme::ui (12.5f));
                g.drawText (hot ? "Drop to add these too" : "Drop more stems here, or",
                            inner.withTrimmedLeft (32.0f), Justification::centredLeft, false);
            }

            // Section labels
            auto label = [&g] (Rectangle<int> r, const String& t, const String& right)
            {
                g.setColour (theme::dim);
                g.setFont (theme::ui (11.0f, true));
                g.drawText (t, r, Justification::bottomLeft, false);
                if (right.isNotEmpty())
                {
                    g.setFont (theme::ui (11.0f));
                    g.drawText (right, r, Justification::bottomRight, false);
                }
            };
            label (filesLabel, "STEMS", files.empty() ? String() : String ("Roles come from the file names: change any with its menu"));
            label (optionsLabel, "OPTIONS", {});

            // Footer
            auto foot = footerArea.toFloat();
            g.setColour (theme::panel.withAlpha (0.7f));
            g.fillRect (Rectangle<float> (0.0f, foot.getY(), b.getWidth(), b.getBottom() - foot.getY()));
            g.setColour (theme::line);
            g.drawHorizontalLine ((int) foot.getY(), 0.0f, b.getRight());

            auto st = foot.withTrimmedRight ((float) importButton.getWidth() + 16.0f).withSizeKeepingCentre (foot.getWidth() - (float) importButton.getWidth() - 16.0f, 40.0f);
            st.setX (foot.getX());
            auto dot = Rectangle<float> (9.0f, 9.0f).withCentre ({ st.getX() + 5.0f, st.getY() + 10.0f });
            if (importing || analysing > 0)
            {
                g.setColour (statusColour.withAlpha (0.35f * (0.5f + 0.5f * std::sin (phase * MathConstants<float>::twoPi * 2.0f))));
                g.fillEllipse (dot.expanded (5.0f));
            }
            g.setColour (statusColour);
            g.fillEllipse (dot);
            g.setColour (theme::text);
            g.setFont (theme::ui (13.5f, true));
            g.drawText (statusTitle, st.withTrimmedLeft (20.0f).withHeight (20.0f), Justification::centredLeft, true);
            g.setColour (theme::dim);
            g.setFont (theme::ui (11.5f));
            g.drawText (statusDetail, st.withTrimmedLeft (20.0f).withTrimmedTop (22.0f).withHeight (18.0f), Justification::centredLeft, true);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (24, 0);
            r.removeFromTop (20);
            headerArea = r.removeFromTop (56);
            r.removeFromTop (18);

            footerArea = getLocalBounds().removeFromBottom (80).reduced (24, 0);
            importButton.setBounds (footerArea.withSizeKeepingCentre (footerArea.getWidth(), 64).removeFromRight (250));
            r.setBottom (footerArea.getY() - 16);

            // Options: a column on the right; the stems get the full height on the left
            const int sideW = 330, gap = 8;
            auto side = r.removeFromRight (sideW);
            r.removeFromRight (18);
            optionsLabel = side.removeFromTop (26).withTrimmedBottom (8);
            auto cardH = jmin (76, (side.getHeight() - gap * ((int) options.size() - 1)) / (int) options.size());
            for (auto& card : options)
            {
                card->setBounds (side.removeFromTop (cardH));
                side.removeFromTop (gap);
            }

            // Drop zone: big while empty, a slim bar once there are files
            if (files.empty())
            {
                filesLabel = r.removeFromTop (26).withTrimmedBottom (8);
                dropArea = r;
                auto y = dropArea.getCentreY() + 40;
                const int w = 168, gapB = 12;
                auto x = dropArea.getCentreX() - w - gapB / 2;
                addFiles.setBounds (x, y, w, 40);
                addFolder.setBounds (x + w + gapB, y, w, 40);
                clearAll.setVisible (false);
                list.setVisible (false);
            }
            else
            {
                filesLabel = r.removeFromTop (26).withTrimmedBottom (8);
                dropArea = r.removeFromTop (50);
                auto bar = dropArea.reduced (8, 7);
                clearAll.setVisible (true);
                clearAll.setBounds (bar.removeFromRight (90));
                bar.removeFromRight (8);
                addFolder.setBounds (bar.removeFromRight (148));
                bar.removeFromRight (8);
                addFiles.setBounds (bar.removeFromRight (124));
                r.removeFromTop (10);
                list.setVisible (true);
                list.setBounds (r);
            }
        }

        //== Files ==============================================================
        bool isInterestedInFileDrag (const StringArray&) override { return ! importing; }
        void fileDragEnter (const StringArray&, int, int) override { dragOver = true; repaint(); }
        void fileDragExit (const StringArray&) override { dragOver = false; repaint(); }
        void filesDropped (const StringArray& paths, int, int) override
        {
            dragOver = false;
            Array<File> fs;
            for (auto& p : paths) fs.add (File (p));
            add (fs);
        }

    private:
        AppContext& ctx;
        Look look;
        std::vector<FileInfo> files;
        std::map<String, std::vector<float>> overview;   // mini waveforms, by file path
        FancyButton addFiles { "Add files", FancyButton::Kind::secondary, "files" },
                    addFolder { "Add a folder", FancyButton::Kind::secondary, "folder" },
                    clearAll { "Clear", FancyButton::Kind::ghost, "close" },
                    importButton { "Import to session", FancyButton::Kind::primary, "arrow" };
        std::vector<std::unique_ptr<OptionCard>> options;
        ListBox list;
        std::unique_ptr<FileChooser> chooser;
        std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
        Rectangle<int> headerArea, dropArea, filesLabel, optionsLabel, footerArea;
        String statusTitle, statusDetail;
        Colour statusColour;
        int analysing = 0;
        float phase = 0.0f;
        bool dragOver = false, importing = false;
        static constexpr int rowH = 76;

        enum { optNew, optTempo, optLineUp, optChain, optSends, optMatch, optRef, optRec };
        bool opt (int i) const { return options[(size_t) i]->get(); }

        static bool isAudio (const File& f) { return f.hasFileExtension ("wav;aif;aiff;flac;mp3;m4a;ogg;caf"); }

        void makeOverview (const FileInfo& f)
        {
            constexpr size_t points = 120;
            std::vector<float> v (points, 0.0f);
            if (! f.lowRate.empty())
            {
                auto per = std::max<size_t> (1, f.lowRate.size() / points);
                for (size_t i = 0; i < f.lowRate.size(); ++i)
                {
                    auto k = std::min (points - 1, i / per);
                    v[k] = jmax (v[k], std::abs (f.lowRate[i]));
                }
                auto top = *std::max_element (v.begin(), v.end());
                if (top > 0) for (auto& x : v) x = std::sqrt (x / top);   // quiet parts stay visible
            }
            overview[f.file.getFullPathName()] = std::move (v);
        }

        void timerCallback() override
        {
            phase = std::fmod (phase + 0.015f, 1.0f);
            importButton.shimmer = importing ? std::fmod (phase * 2.0f, 1.0f) : -1.0f;
            importButton.repaint();
            repaint (footerArea.withX (0).withWidth (getWidth()));
            if (analysing > 0) list.repaint();
            if (! importing && analysing == 0) { stopTimer(); importButton.shimmer = -1.0f; }
        }

        void choose (bool folder)
        {
            chooser = std::make_unique<FileChooser> (folder ? "Choose the folder with the stems" : "Choose the stems",
                                                     File::getSpecialLocation (File::userHomeDirectory).getChildFile ("Downloads"),
                                                     folder ? String() : String ("*.wav;*.aif;*.aiff;*.flac;*.mp3;*.m4a"));
            auto flags = FileBrowserComponent::openMode | (folder ? FileBrowserComponent::canSelectDirectories : FileBrowserComponent::canSelectFiles | FileBrowserComponent::canSelectMultipleItems);
            chooser->launchAsync (flags, [this] (const FileChooser& fc)
            {
                Array<File> fs;
                for (auto& f : fc.getResults()) fs.add (f);
                add (fs);
            });
        }

        void add (const Array<File>& picked)
        {
            if (importing) return;
            Array<File> fs;
            for (auto& f : picked)
            {
                if (f.isDirectory())
                    for (auto& c : f.findChildFiles (File::findFiles, true))
                        { if (isAudio (c)) fs.add (c); }
                else if (isAudio (f)) fs.add (f);
            }
            fs.sort();
            std::vector<FileInfo> fresh;
            for (auto& f : fs)
            {
                bool dup = false;
                for (auto& x : files) dup |= x.file == f;
                if (dup) continue;
                FileInfo info;
                info.file = f;
                info.role = roleFromName (f.getFileNameWithoutExtension());
                info.chain = isVocal (info.role);
                files.push_back (info);
                fresh.push_back (info);
            }
            refresh();
            if (fresh.empty()) return;

            // The checkup reads every file: in the background, one result at a time
            analysing += (int) fresh.size();
            startTimerHz (30);
            updateStatus();
            Thread::launch ([this, alive = alive, fresh = std::move (fresh)]() mutable
            {
                for (auto& f : fresh)
                {
                    if (! alive->load()) return;
                    analyse (f, [alive] { return ! alive->load(); });
                    MessageManager::callAsync ([this, alive, f]
                    {
                        if (! alive->load()) return;
                        bool still = false;
                        for (auto& x : files)
                            if (x.file == f.file)
                            {
                                auto role = x.role; auto imp = x.import; auto ch = x.chain;
                                x = f;
                                x.role = role; x.import = imp; x.chain = ch;
                                still = true;
                            }
                        if (still) makeOverview (f);
                        analysing = jmax (0, analysing - 1);
                        checkTogether (files);
                        refresh();
                    });
                }
            });
        }

        void refresh()
        {
            list.updateContent();
            list.repaint();
            updateStatus();
            resized();
            repaint();
        }

        void updateStatus()
        {
            if (importing) return;
            int n = 0, problems = 0, chains = 0;
            bool rough = false;
            for (auto& f : files)
            {
                if (! f.import || f.role == Role::ignore) continue;
                ++n;
                problems += f.issues.size();
                chains += f.chain && f.role != Role::roughMix ? 1 : 0;
                rough |= f.role == Role::roughMix;
            }
            if (files.empty())
            {
                statusTitle = "No stems yet";
                statusDetail = "Add files or a folder, or drag them onto the window.";
                statusColour = theme::dim;
            }
            else if (analysing > 0)
            {
                statusTitle = "Checking the stems...";
                statusDetail = String (analysing) + " left to read. You can change roles and options meanwhile.";
                statusColour = theme::accent;
            }
            else
            {
                statusTitle = String (n) + " file" + (n == 1 ? "" : "s") + " ready to import";
                StringArray d;
                d.add (problems == 0 ? String ("The checkup found nothing wrong") : String (problems) + " thing" + (problems == 1 ? "" : "s") + " to look at, in orange");
                if (opt (optChain) && chains > 0) d.add ("vocal chain on " + String (chains) + " track" + (chains == 1 ? "" : "s"));
                if (opt (optMatch)) d.add (rough ? String ("faders from the rough mix") : String ("no rough mix, so faders stay at 0 dB"));
                statusDetail = d.joinIntoString ("   -   ");
                statusColour = problems == 0 ? theme::good : theme::warn;
            }
            importButton.setEnabled (n > 0 && analysing == 0);
            repaint();
        }

        void startImport()
        {
            if (analysing > 0 || files.empty() || importing) return;
            Options o;
            o.newSession = opt (optNew);
            o.tempoAndKey = opt (optTempo);
            o.lineUp = opt (optLineUp);
            o.vocalChain = opt (optChain);
            o.sends = opt (optSends);
            o.matchRoughMix = opt (optMatch);
            o.roughAsReference = opt (optRef);
            o.recTrack = opt (optRec);
            importing = true;
            importButton.setButtonText ("Importing");
            importButton.setInterceptsMouseClicks (false, false);
            statusTitle = "Importing...";
            statusDetail = "Plugins load one at a time.";
            statusColour = theme::accent;
            startTimerHz (30);
            SafePointer<StemImportPanel> safe (this);
            auto& c = ctx;
            runImport (ctx.session, ctx.catalog, files, o,
                       [safe] (const String& line) { if (safe != nullptr) { safe->statusDetail = line; safe->repaint(); } },
                       [safe, &c] (const String& summary)
                       {
                           c.showMessage ("Stems imported. " + summary.replace ("\n", ". ") + ".");
                           if (safe == nullptr) return;
                           safe->importing = false;
                           safe->importButton.setButtonText ("Import to session");
                           safe->importButton.setInterceptsMouseClicks (true, true);
                           safe->files.clear();
                           safe->overview.clear();
                           safe->refresh();
                           safe->statusTitle = "Imported";
                           safe->statusDetail = summary.upToFirstOccurrenceOf ("\n", false, false) + ". The full summary is in the message.";
                           safe->statusColour = theme::good;
                           safe->repaint();
                           AlertWindow::showMessageBoxAsync (MessageBoxIconType::InfoIcon, "Stems imported", summary);
                       });
        }

        //== The list ===========================================================
        int getNumRows() override { return (int) files.size(); }
        void paintListBoxItem (int, Graphics&, int, int, bool) override {}

        struct Row : public Component
        {
            StemImportPanel& owner;
            int index = -1;
            bool hover = false;
            FancyButton use { {}, FancyButton::Kind::chip, "check" },
                        chain { "CHAIN", FancyButton::Kind::chip, "chain" },
                        remove { {}, FancyButton::Kind::ghost, "close" };
            ComboBox role;

            explicit Row (StemImportPanel& o) : owner (o)
            {
                use.setClickingTogglesState (true);
                chain.setClickingTogglesState (true);
                for (auto* b : { &use, &chain, &remove }) addAndMakeVisible (b);
                for (int r = 0; r < (int) Role::numRoles; ++r) role.addItem (roleName ((Role) r), r + 1);
                addAndMakeVisible (role);
                use.setTooltip ("Import this file");
                chain.setTooltip ("Put the vocal chain on this channel");
                remove.setTooltip ("Remove from the list");
                setInterceptsMouseClicks (true, true);
                use.onClick = [this] { if (auto* f = file()) { f->import = use.getToggleState(); owner.recheck(); } };
                chain.onClick = [this] { if (auto* f = file()) { f->chain = chain.getToggleState(); owner.updateStatus(); } };
                remove.onClick = [this]
                {
                    auto i = index;
                    MessageManager::callAsync ([o = &owner, i, alive = owner.alive]
                    {
                        if (! alive->load() || ! isPositiveAndBelow (i, (int) o->files.size())) return;
                        o->files.erase (o->files.begin() + i);
                        o->recheck();
                    });
                };
                role.onChange = [this]
                {
                    if (auto* f = file())
                    {
                        auto r = (Role) (role.getSelectedId() - 1);
                        if (r == f->role) return;
                        f->role = r;
                        f->chain = isVocal (r);
                        owner.recheck();
                    }
                };
            }

            FileInfo* file() { return isPositiveAndBelow (index, (int) owner.files.size()) ? &owner.files[(size_t) index] : nullptr; }

            void update (int i)
            {
                index = i;
                if (auto* f = file())
                {
                    use.tint = theme::good;
                    use.setToggleState (f->import && f->role != Role::ignore, dontSendNotification);
                    chain.tint = theme::accent;
                    chain.setToggleState (f->chain, dontSendNotification);
                    chain.setEnabled (owner.opt (optChain) && f->role != Role::roughMix && f->role != Role::ignore);
                    role.setSelectedId ((int) f->role + 1, dontSendNotification);
                    role.getProperties().set ("roleColour", roleColour (f->role).toString());
                    role.repaint();
                }
                resized();
                repaint();
            }

            Rectangle<float> card() const { return getLocalBounds().toFloat().reduced (2.0f, 4.0f); }

            void resized() override
            {
                auto r = card().toNearestInt().reduced (12, 0);
                r.removeFromLeft (4);
                use.setBounds (r.removeFromLeft (30).withSizeKeepingCentre (28, 28));
                remove.setBounds (r.removeFromRight (30).withSizeKeepingCentre (28, 28));
                r.removeFromRight (6);
                chain.setBounds (r.removeFromRight (84).withSizeKeepingCentre (84, 28));
                r.removeFromRight (10);
                role.setBounds (r.removeFromRight (176).withSizeKeepingCentre (176, 32));
            }

            void paint (Graphics& g) override
            {
                auto* f = file();
                if (f == nullptr) return;
                auto c = card();
                auto active = f->import && f->role != Role::ignore;
                auto rc = roleColour (f->role);

                g.setGradientFill (ColourGradient (theme::raised.brighter (hover ? 0.07f : 0.025f), 0, c.getY(), theme::panel, 0, c.getBottom(), false));
                g.fillRoundedRectangle (c, 11.0f);
                g.setColour (hover ? rc.withAlpha (0.5f) : theme::line.brighter (0.08f));
                g.drawRoundedRectangle (c.reduced (0.5f), 11.0f, 1.0f);

                // Role colour stripe with a soft glow
                {
                    Graphics::ScopedSaveState s (g);
                    Path clip; clip.addRoundedRectangle (c, 11.0f);
                    g.reduceClipRegion (clip);
                    g.setColour (rc.withAlpha (active ? 1.0f : 0.3f));
                    g.fillRect (c.withWidth (4.0f));
                    g.setGradientFill (ColourGradient (rc.withAlpha (active ? 0.12f : 0.04f), c.getX(), 0, rc.withAlpha (0.0f), c.getX() + 160.0f, 0, false));
                    g.fillRect (c.withWidth (160.0f));
                }

                auto left = c.withTrimmedLeft (54.0f).withTrimmedRight (12.0f + 30.0f + 6.0f + 84.0f + 10.0f + 176.0f + 16.0f);

                // Mini waveform at the right of the text
                auto waveW = jmin (170.0f, left.getWidth() * 0.36f);
                auto wave = left.removeFromRight (waveW).reduced (0.0f, 15.0f);
                left.removeFromRight (16.0f);
                auto it = owner.overview.find (f->file.getFullPathName());
                if (it != owner.overview.end() && ! it->second.empty())
                {
                    auto& v = it->second;
                    Path p;
                    auto mid = wave.getCentreY(), half = wave.getHeight() * 0.5f;
                    auto step = wave.getWidth() / (float) (v.size() - 1);
                    p.startNewSubPath (wave.getX(), mid);
                    for (size_t i = 0; i < v.size(); ++i) p.lineTo (wave.getX() + (float) i * step, mid - jmax (0.04f, v[i]) * half);
                    for (size_t i = v.size(); i-- > 0;)   p.lineTo (wave.getX() + (float) i * step, mid + jmax (0.04f, v[i]) * half);
                    p.closeSubPath();
                    g.setGradientFill (ColourGradient (rc.withAlpha (active ? 0.95f : 0.3f), 0, wave.getY(), rc.withAlpha (active ? 0.3f : 0.1f), 0, wave.getBottom(), false));
                    g.fillPath (p);
                }
                else
                {
                    // Still reading: a moving bar where the waveform will be
                    g.setColour (theme::line.withAlpha (0.7f));
                    g.fillRoundedRectangle (wave.withSizeKeepingCentre (wave.getWidth(), 4.0f), 2.0f);
                    auto x = wave.getX() + (wave.getWidth() - 40.0f) * (0.5f + 0.5f * std::sin (owner.phase * MathConstants<float>::twoPi * 2.0f));
                    g.setColour (theme::accent.withAlpha (0.8f));
                    g.fillRoundedRectangle (Rectangle<float> (40.0f, 4.0f).withPosition (x, wave.getCentreY() - 2.0f), 2.0f);
                }

                // Name, then the result and the format chips
                g.setColour (active ? theme::text : theme::dim);
                g.setFont (theme::ui (14.5f, true));
                g.drawText (f->file.getFileNameWithoutExtension(), left.withTrimmedTop (12.0f).withHeight (20.0f), Justification::centredLeft, true);

                auto line = left.withTrimmedTop (39.0f).withHeight (22.0f);
                auto x = line.getX();
                auto chip = [&] (const String& t, Colour col, bool filled = false)
                {
                    auto w = pillWidth (t, 10.0f);
                    if (x + w > line.getRight()) return;
                    pill (g, { x, line.getY() + 2.0f, w, 18.0f }, col, t, 10.0f, filled);
                    x += w + 6.0f;
                };
                if (! f->analysed) chip ("CHECKING", theme::accent);
                else if (! f->readable) chip ("CAN'T BE READ", theme::bad, true);
                else
                {
                    if (f->issues.isEmpty()) chip ("OK", theme::good);
                    else chip (String (f->issues.size()) + (f->issues.size() == 1 ? " ISSUE" : " ISSUES"), theme::warn, true);
                    auto mins = (int) (f->seconds / 60.0), secs = (int) std::fmod (f->seconds, 60.0);
                    if (f->issues.isEmpty())
                    {
                        chip (String (mins) + ":" + String (secs).paddedLeft ('0', 2), theme::dim);
                        chip (String (f->sampleRate / 1000.0, f->sampleRate == 44100.0 ? 1 : 0) + " kHz", theme::dim);
                        chip (String (f->bits) + "-bit", theme::dim);
                        chip (f->channels == 1 ? "MONO" : f->channels == 2 ? "STEREO" : String (f->channels) + " CH", theme::dim);
                    }
                    else
                    {
                        g.setColour (theme::warn);
                        g.setFont (theme::ui (11.5f));
                        g.drawText (f->issues[0] + (f->issues.size() > 1 ? "   +" + String (f->issues.size() - 1) + " more" : String()),
                                    line.withLeft (x + 2.0f), Justification::centredLeft, true);
                    }
                }
            }

            void mouseEnter (const MouseEvent&) override { hover = true; repaint(); }
            void mouseExit (const MouseEvent&) override  { hover = isMouseOver (true); repaint(); }
        };

        Component* refreshComponentForRow (int row, bool, Component* existing) override
        {
            auto* r = dynamic_cast<Row*> (existing);
            if (r == nullptr) { delete existing; r = new Row (*this); }
            if (row >= (int) files.size()) { r->index = -1; r->setVisible (false); return r; }
            r->setVisible (true);
            r->update (row);
            return r;
        }

        String getTooltipForRow (int row) override
        {
            if (! isPositiveAndBelow (row, (int) files.size())) return {};
            auto& f = files[(size_t) row];
            return f.file.getFullPathName() + "\n" + f.summaryLine() + (f.issues.isEmpty() ? String() : "\n\n" + f.issues.joinIntoString ("\n"));
        }

        void recheck()
        {
            checkTogether (files);
            refresh();
        }
    };

    void showStemImport (AppContext& ctx, std::unique_ptr<DocumentWindow>& holder)
    {
        struct Window : public FittedWindow
        {
            explicit Window (AppContext& c) : FittedWindow ("Import stems", theme::bg, DocumentWindow::closeButton)
            {
                setUsingNativeTitleBar (true);
                setContentOwned (new StemImportPanel (c), true);
                setResizable (true, false);
                fitToScreen ({ 1120, 800 }, { 1120, 760 }, { 980, 700 }, { 1900, 1400 });
            }
            void closeButtonPressed() override { setVisible (false); }
        };
        if (holder == nullptr) holder = std::make_unique<Window> (ctx);
        holder->setVisible (true);
        holder->toFront (true);
    }

    // Diagnostics (--import-preview <png> <folder>): draws the window empty, and filled with the
    // stems in <folder>, to PNG files, without showing it on screen.
    void writeStemImportPreview (AppContext& ctx, const File& png, const File& folder)
    {
        auto snap = [] (StemImportPanel& p, const File& out)
        {
            p.setBounds (0, 0, 1120, 800);
            auto img = p.createComponentSnapshot (p.getLocalBounds(), true, 2.0f);
            out.deleteFile();
            FileOutputStream os (out);
            PNGImageFormat().writeImageToStream (img, os);
        };
        {
            StemImportPanel empty (ctx);
            snap (empty, png.getSiblingFile (png.getFileNameWithoutExtension() + "-empty.png"));
        }
        StemImportPanel full (ctx);
        std::vector<FileInfo> fs;
        for (auto& f : folder.findChildFiles (File::findFiles, false, "*.wav"))
        {
            FileInfo info;
            info.file = f;
            info.role = roleFromName (f.getFileNameWithoutExtension());
            info.chain = isVocal (info.role);
            analyse (info);
            fs.push_back (info);
        }
        std::sort (fs.begin(), fs.end(), [] (auto& a, auto& b) { return a.file.getFileName() < b.file.getFileName(); });
        if (! fs.empty()) fs.back().analysed = false;   // shows the "checking" look on one card
        full.setAnalysed (std::move (fs));
        snap (full, png);
    }
}
