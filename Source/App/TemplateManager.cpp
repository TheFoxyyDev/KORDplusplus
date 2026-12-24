#include "TemplateManager.h"
#include "SessionController.h"
#include "Theme.h"

namespace mixchive
{
    using namespace juce;

    namespace
    {
        const char* kindBlurb (int kind)
        {
            if (kind == 1) return "Stems in, chains ready: buses, vocal chains, returns and master processing.";
            if (kind == 2) return "The finished mix in, a master out: a master chain, meters and a reference track.";
            return "Ready to record: tracks, buses, inputs and the monitoring chains for the booth.";
        }

        // A small drawn icon per kind: a mic, faders, or a waveform into a limiter.
        void drawKindIcon (Graphics& g, int kind, Rectangle<float> r, Colour c)
        {
            g.setColour (c);
            auto cx = r.getCentreX(), cy = r.getCentreY();
            if (kind == 0)
            {
                g.fillRoundedRectangle (Rectangle<float> (cx - 5.0f, r.getY(), 10.0f, r.getHeight() * 0.55f), 5.0f);
                Path arc;
                arc.addCentredArc (cx, r.getY() + r.getHeight() * 0.35f, 9.0f, 9.0f, 0.0f, MathConstants<float>::halfPi, MathConstants<float>::pi * 1.5f, true);
                g.strokePath (arc, PathStrokeType (1.7f));
                g.drawLine (cx, r.getY() + r.getHeight() * 0.72f, cx, r.getBottom(), 1.7f);
                g.drawLine (cx - 6.0f, r.getBottom(), cx + 6.0f, r.getBottom(), 1.7f);
            }
            else if (kind == 1)
            {
                const float xs[] = { -9.0f, 0.0f, 9.0f }, knobs[] = { 0.65f, 0.3f, 0.5f };
                for (int i = 0; i < 3; ++i)
                {
                    auto x = cx + xs[i];
                    g.drawLine (x, r.getY(), x, r.getBottom(), 1.4f);
                    g.fillRoundedRectangle (x - 3.5f, r.getY() + r.getHeight() * knobs[i] - 2.5f, 7.0f, 5.0f, 1.5f);
                }
            }
            else
            {
                Path wave;
                for (int i = 0; i <= 24; ++i)
                {
                    auto x = r.getX() + r.getWidth() * (float) i / 24.0f;
                    auto amp = (i % 2 == 0 ? 1.0f : -1.0f) * r.getHeight() * 0.42f * (0.45f + 0.55f * std::abs (std::sin ((float) i * 0.7f)));
                    if (i == 0) wave.startNewSubPath (x, cy); else wave.lineTo (x, cy + amp);
                }
                g.strokePath (wave, PathStrokeType (1.3f));
                g.drawLine (r.getX(), r.getY() + 1.0f, r.getRight(), r.getY() + 1.0f, 1.0f);
                g.drawLine (r.getX(), r.getBottom() - 1.0f, r.getRight(), r.getBottom() - 1.0f, 1.0f);
            }
        }

        // One panel-cut style box: shadow, gradient, top lip, rim.
        void drawCard (Graphics& g, Rectangle<float> r, Colour fill, Colour rim, float radius = 8.0f)
        {
            g.setColour (Colours::black.withAlpha (0.45f));
            g.fillRoundedRectangle (r.translated (0.0f, 2.0f), radius);
            g.setGradientFill (ColourGradient (fill.brighter (0.06f), 0.0f, r.getY(), fill.darker (0.12f), 0.0f, r.getBottom(), false));
            g.fillRoundedRectangle (r, radius);
            g.setColour (Colours::white.withAlpha (0.06f));
            g.drawLine (r.getX() + radius, r.getY() + 1.0f, r.getRight() - radius, r.getY() + 1.0f, 1.0f);
            g.setColour (rim);
            g.drawRoundedRectangle (r.reduced (0.5f), radius, 1.0f);
        }

        void drawBadge (Graphics& g, Rectangle<float> r, const String& text, Colour c)
        {
            g.setColour (c.withAlpha (0.18f));
            g.fillRoundedRectangle (r, 3.0f);
            g.setColour (c.withAlpha (0.55f));
            g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
            g.setColour (c);
            g.setFont (theme::ui (8.5f, true));
            g.drawText (text, r, Justification::centred);
        }

        // A five-point star, filled (favourite) or outlined.
        void drawStar (Graphics& g, Rectangle<float> r, bool filled, Colour c)
        {
            Path star;
            star.addStar (r.getCentre(), 5, r.getWidth() * 0.22f, r.getWidth() * 0.5f, 0.0f);
            g.setColour (c);
            if (filled) g.fillPath (star);
            else        g.strokePath (star, PathStrokeType (1.2f, PathStrokeType::curved));
        }

        float badgeWidth (const String& text)   { return (float) GlyphArrangement::getStringWidthInt (theme::ui (8.5f, true), text) + 12.0f; }

        String describeAge (Time t)
        {
            auto now = Time::getCurrentTime();
            auto days = (int) ((now - t).inDays());
            if (t.formatted ("%Y%m%d") == now.formatted ("%Y%m%d")) return "today " + t.formatted ("%H:%M");
            if (days <= 1)  return "yesterday " + t.formatted ("%H:%M");
            if (days < 7)   return String (days) + " days ago";
            return t.formatted ("%d %b %Y");
        }
    }

    //==========================================================================
    class TemplateManager::KindTab : public Component
    {
    public:
        KindTab (int k, std::function<void()> click) : kind (k), onClick (std::move (click))
        {
            setMouseCursor (MouseCursor::PointingHandCursor);
        }

        bool active = false;
        int count = 0;

        void paint (Graphics& g) override
        {
            auto r = getLocalBounds().toFloat().reduced (1.0f, 2.0f);
            auto over = isMouseOver();
            drawCard (g, r, active ? theme::raised.brighter (0.05f) : theme::raised.darker (0.1f),
                      active ? theme::accent : (over ? theme::line.brighter (0.4f) : Colours::black.withAlpha (0.8f)));
            if (active)
            {
                g.setColour (theme::accent.withAlpha (0.12f));
                g.fillRoundedRectangle (r.reduced (1.0f), 8.0f);
                g.setColour (theme::accent);
                g.fillRoundedRectangle (r.removeFromBottom (3.0f).reduced (14.0f, 0.0f), 1.5f);
            }

            auto inner = getLocalBounds().toFloat().reduced (16.0f, 12.0f);
            drawKindIcon (g, kind, inner.removeFromLeft (30.0f).withSizeKeepingCentre (26.0f, 26.0f), active ? theme::accent : theme::dim);
            inner.removeFromLeft (12.0f);
            g.setColour (active ? theme::text : theme::text.withAlpha (over ? 0.9f : 0.75f));
            g.setFont (theme::ui (15.0f, true));
            g.drawText (SessionController::templateKindName (kind).toUpperCase(), inner.removeFromTop (inner.getHeight() * 0.52f),
                        Justification::bottomLeft);
            g.setColour (theme::dim);
            g.setFont (theme::ui (11.0f));
            g.drawText (String (count) + (count == 1 ? " template" : " templates"), inner, Justification::topLeft);
        }

        void mouseEnter (const MouseEvent&) override { repaint(); }
        void mouseExit (const MouseEvent&) override  { repaint(); }
        void mouseUp (const MouseEvent& e) override  { if (getLocalBounds().contains (e.getPosition())) onClick(); }

    private:
        int kind;
        std::function<void()> onClick;
    };

    //==========================================================================
    class TemplateManager::Row : public Component
    {
    public:
        Row (String t, String d, bool builtIn, bool isDefault, bool fav, std::function<void()> click, std::function<void()> dbl,
             std::function<void()> star)
            : title (std::move (t)), detail (std::move (d)), isBuiltIn (builtIn), byDefault (isDefault), favourite (fav),
              onClick (std::move (click)), onDouble (std::move (dbl)), onStar (std::move (star))
        {
            setMouseCursor (MouseCursor::PointingHandCursor);
        }

        bool selected = false;

        void paint (Graphics& g) override
        {
            auto r = getLocalBounds().toFloat().reduced (2.0f, 3.0f);
            auto over = isMouseOver();
            if (selected)
            {
                drawCard (g, r, theme::raised.brighter (0.04f), theme::accent, 6.0f);
                g.setColour (theme::accent.withAlpha (0.1f));
                g.fillRoundedRectangle (r.reduced (1.0f), 6.0f);
                g.setColour (theme::accent);
                g.fillRoundedRectangle (r.withWidth (3.0f).reduced (0.0f, 8.0f), 1.5f);
            }
            else if (over)
            {
                g.setColour (Colours::white.withAlpha (0.04f));
                g.fillRoundedRectangle (r, 6.0f);
            }

            auto inner = r.reduced (14.0f, 8.0f);
            // The star on the right: gold when it's a favourite, faint until you hover otherwise
            auto starArea = starBounds().toFloat();
            if (favourite || over)
                drawStar (g, starArea.withSizeKeepingCentre (16.0f, 16.0f), favourite,
                          favourite ? Colour (0xffe6b23a) : theme::dim.withAlpha (overStar ? 1.0f : 0.5f));
            inner.removeFromRight (28.0f);
            auto top = inner.removeFromTop (inner.getHeight() * 0.52f);
            g.setColour (theme::text);
            g.setFont (theme::ui (13.5f, true));
            auto nameW = jmin (top.getWidth() - 120.0f, (float) GlyphArrangement::getStringWidthInt (theme::ui (13.5f, true), title) + 2.0f);
            g.drawText (title, top.withWidth (nameW), Justification::bottomLeft, true);
            auto bx = top.getX() + nameW + 8.0f;
            for (auto& [text, colour, show] : { std::tuple<String, Colour, bool> { "BUILT-IN", theme::dim, isBuiltIn },
                                                std::tuple<String, Colour, bool> { "DEFAULT", theme::accent, byDefault } })
                if (show)
                {
                    auto w = badgeWidth (text);
                    drawBadge (g, { bx, top.getBottom() - 15.0f, w, 14.0f }, text, colour);
                    bx += w + 5.0f;
                }
            g.setColour (theme::dim);
            g.setFont (theme::ui (11.0f));
            g.drawText (detail, inner.withTrimmedTop (2.0f), Justification::topLeft, true);
        }

        void mouseEnter (const MouseEvent&) override { repaint(); }
        void mouseExit (const MouseEvent&) override  { overStar = false; repaint(); }
        void mouseMove (const MouseEvent& e) override
        {
            auto now = starBounds().contains (e.getPosition());
            if (now != overStar) { overStar = now; repaint(); }
        }
        void mouseUp (const MouseEvent& e) override
        {
            if (! getLocalBounds().contains (e.getPosition())) return;
            if (starBounds().contains (e.getPosition())) onStar();
            else                                         onClick();
        }
        void mouseDoubleClick (const MouseEvent& e) override { if (! starBounds().contains (e.getPosition())) onDouble(); }

    private:
        String title, detail;
        bool isBuiltIn, byDefault, favourite, overStar = false;
        std::function<void()> onClick, onDouble, onStar;
        Rectangle<int> starBounds() const   { return getLocalBounds().removeFromRight (40).reduced (4, 10); }
    };

    //==========================================================================
    TemplateManager::TemplateManager (Callbacks cb, int startKind) : callbacks (std::move (cb)), kind (jlimit (0, 2, startKind))
    {
        setWantsKeyboardFocus (true);

        for (int k = 0; k < 3; ++k)
            addAndMakeVisible (tabs.add (new KindTab (k, [this, k] { kind = k; selected = 0; refresh (false); })));

        rowView.setViewedComponent (&rowHolder, false);
        rowView.setScrollBarsShown (true, false);
        rowView.setScrollBarThickness (8);
        addAndMakeVisible (rowView);

        useButton.setColour (TextButton::buttonColourId, theme::accent);
        useButton.setColour (TextButton::textColourOffId, theme::accent.getPerceivedBrightness() > 0.6f ? Colour (0xff101214) : Colours::white);
        useButton.onClick = [this]
        {
            if (! isPositiveAndBelow (selected, (int) entries.size())) return;
            auto e = entries[(size_t) selected];
            callbacks.use (kind, e.builtIn ? File() : e.file);
        };
        editButton.onClick = [this]
        {
            if (! isPositiveAndBelow (selected, (int) entries.size())) return;
            auto e = entries[(size_t) selected];
            callbacks.edit (kind, e.builtIn ? File() : e.file);
        };
        renameButton.onClick    = [this] { rename(); };
        duplicateButton.onClick = [this] { duplicate(); };
        moveButton.onClick      = [this] { moveTo(); };
        deleteButton.onClick    = [this] { remove(); };
        revealButton.onClick    = [this]
        {
            if (isPositiveAndBelow (selected, (int) entries.size()) && ! entries[(size_t) selected].builtIn)
                entries[(size_t) selected].file.revealToUser();
            else
                SessionController::templatesFolder (kind).revealToUser();
        };
        defaultButton.onClick = [this]
        {
            if (! isPositiveAndBelow (selected, (int) entries.size())) return;
            auto e = entries[(size_t) selected];
            if (e.builtIn) SessionController::setDefaultBuiltIn (kind);
            else           SessionController::setDefaultTemplate (e.file);
            callbacks.message ("New sessions now start from \"" + titleOf (e) + "\".");
            refresh();
        };
        saveCurrentButton.onClick = [this] { callbacks.saveCurrent (kind); };
        closeButton.onClick = [this] { callbacks.close(); };

        useButton.setTooltip ("Start a new song from this template (double-click a template does the same)");
        editButton.setTooltip ("Open the template to change it. Save (Cmd+S) writes it back; starting or opening another session stops editing.");
        moveButton.setTooltip ("Move this template to Recording, Mixing or Mastering");
        defaultButton.setTooltip ("Use this template for every new session (and at the start screen's top)");
        deleteButton.setTooltip ("Move this template to the Trash");

        for (auto* b : { &useButton, &editButton, &renameButton, &duplicateButton, &moveButton, &defaultButton,
                         &deleteButton, &revealButton, &saveCurrentButton, &closeButton })
            addAndMakeVisible (b);

        refresh (false);
    }

    TemplateManager::~TemplateManager() = default;

    bool TemplateManager::isDefault (const Entry& e) const
    {
        auto def = SessionController::defaultTemplate();
        if (e.builtIn) return def == File() && SessionController::defaultBuiltIn() == kind;
        return e.file == def;
    }

    String TemplateManager::titleOf (const Entry& e) const
    {
        return e.builtIn ? SessionController::builtInName (kind) : e.file.getFileNameWithoutExtension();
    }

    String TemplateManager::detailOf (const Entry& e) const
    {
        if (e.builtIn)
            return kind == 0 ? "7 tracks, 4 buses, 2 returns" : kind == 1 ? "7 tracks, 4 buses, KRD vocal chains" : "2 tracks, KRD master chain";

        auto xml = XmlDocument::parse (e.file);
        int tracks = 0, buses = 0;
        std::function<void (const XmlElement&)> walk = [&] (const XmlElement& x)
        {
            for (auto* c : x.getChildIterator())
            {
                if (c->hasTagName ("TRACK"))       ++tracks;
                if (c->hasTagName ("FOLDERTRACK")) { ++buses; walk (*c); }
            }
        };
        if (xml != nullptr) walk (*xml);
        return String (tracks) + (tracks == 1 ? " track" : " tracks") + (buses > 0 ? ", " + String (buses) + (buses == 1 ? " bus" : " buses") : String())
               + "   ·   edited " + describeAge (e.file.getLastModificationTime());
    }

    void TemplateManager::refresh (bool keepSelection)
    {
        File keep;
        if (keepSelection && isPositiveAndBelow (selected, (int) entries.size()))
            keep = entries[(size_t) selected].file;

        entries.clear();
        entries.push_back ({ File(), true });
        for (auto& f : SessionController::listTemplates (kind))
            entries.push_back ({ f, false });
        // Favourites first (in their usual order), then the rest
        std::stable_partition (entries.begin(), entries.end(),
                               [this] (const Entry& e) { return SessionController::isFavouriteTemplate (e.builtIn ? File() : e.file, kind); });

        for (int k = 0; k < 3; ++k)
        {
            tabs[k]->active = k == kind;
            tabs[k]->count = SessionController::listTemplates (k).size() + 1;
            tabs[k]->repaint();
        }

        rows.clear();
        for (int i = 0; i < (int) entries.size(); ++i)
        {
            auto& e = entries[(size_t) i];
            if (keepSelection && keep != File() && e.file == keep) selected = i;
            rowHolder.addAndMakeVisible (rows.add (new Row (titleOf (e), detailOf (e), e.builtIn, isDefault (e),
                                                            SessionController::isFavouriteTemplate (e.builtIn ? File() : e.file, kind),
                                                            [this, i] { selectEntry (i); },
                                                            [this, i] { selectEntry (i); useButton.triggerClick(); },
                                                            [this, i] { toggleFavourite (i); })));
        }
        if (! isPositiveAndBelow (selected, (int) entries.size())) selected = 0;

        saveCurrentButton.setButtonText ("Save open session as a " + SessionController::templateKindName (kind).toLowerCase() + " template...");
        resized();
        selectEntry (selected);
    }

    void TemplateManager::select (int k, int index)
    {
        kind = jlimit (0, 2, k);
        selected = index;
        refresh (false);
    }

    void TemplateManager::selectEntry (int index)
    {
        selected = jlimit (0, (int) entries.size() - 1, index);
        for (int i = 0; i < rows.size(); ++i)
        {
            rows[i]->selected = i == selected;
            rows[i]->repaint();
        }

        // What's in it
        summary = {};
        auto& e = entries[(size_t) selected];
        auto& pal = theme::trackPalette();
        if (e.builtIn)
        {
            if (kind == 2)
            {
                summary.tracks = { "Mix", "Reference (muted)" };
                summary.trackColours = { pal[theme::colours::green], pal[theme::colours::slate] };
                summary.master = { "KRD - Ekualizer", "KRD - Multiband", "KRD - Saturator", "KRD - Imager", "KRD - Limiter", "KRD - Loudness" };
            }
            else
            {
                summary.tracks = { "Instrumental", "REC", "Main Vocal 1", "Main Vocal 2", "Double 1", "Double 2", "Adlib 1", "Adlib 2" };
                summary.trackColours = { pal[theme::colours::green], pal[theme::colours::red], pal[theme::colours::orange], pal[theme::colours::orange],
                                         pal[theme::colours::amber], pal[theme::colours::amber], pal[theme::colours::purple], pal[theme::colours::purple] };
                summary.buses = { "INSTRUMENTAL", "LEAD VOCALS", "DOUBLES", "ADLIBS" };
                summary.returns = { "KRD REVERB", "KRD DELAY" };
                if (kind == 1) summary.master = { "KRD - Glue" };
            }
        }
        else if (auto xml = XmlDocument::parse (e.file))
        {
            auto pluginNames = [] (const XmlElement& holder)
            {
                StringArray names;
                for (auto* p : holder.getChildWithTagNameIterator ("PLUGIN"))
                    if (p->getStringAttribute ("type") == "vst")
                        names.add (p->getStringAttribute ("name"));
                return names;
            };
            for (auto* c : xml->getChildIterator())
            {
                auto isReturn = false;
                for (auto* p : c->getChildWithTagNameIterator ("PLUGIN"))
                    isReturn |= p->getStringAttribute ("type") == "auxreturn";
                summary.plugins += pluginNames (*c).size();

                if (c->hasTagName ("TRACK"))
                {
                    if (isReturn) { summary.returns.add (c->getStringAttribute ("name")); continue; }
                    summary.tracks.add (c->getStringAttribute ("name"));
                    summary.trackColours.add (Colour::fromString (c->getStringAttribute ("colour", "ff7d8796")));
                }
                else if (c->hasTagName ("FOLDERTRACK"))
                {
                    summary.buses.add (c->getStringAttribute ("name"));
                    // Tracks inside buses
                    for (auto* t : c->getChildWithTagNameIterator ("TRACK"))
                    {
                        summary.tracks.add (t->getStringAttribute ("name"));
                        summary.trackColours.add (Colour::fromString (t->getStringAttribute ("colour", "ff7d8796")));
                        summary.plugins += pluginNames (*t).size();
                    }
                }
                else if (c->hasTagName ("MASTERPLUGINS"))
                {
                    summary.master = pluginNames (*c);
                }
            }
        }

        updateButtons();
        repaint();
    }

    void TemplateManager::updateButtons()
    {
        auto has = isPositiveAndBelow (selected, (int) entries.size());
        auto builtIn = has && entries[(size_t) selected].builtIn;
        editButton.setButtonText (builtIn ? "Customize..." : "Edit template");
        editButton.setTooltip (builtIn ? "Open the built-in template as your own copy to change. Save (Cmd+S) stores it as a new template."
                                       : "Open the template to change it. Save (Cmd+S) writes it back; starting or opening another session stops editing.");
        for (auto* b : { &renameButton, &moveButton, &deleteButton })
            b->setEnabled (has && ! builtIn);
        duplicateButton.setEnabled (has && ! builtIn);
        defaultButton.setEnabled (has && ! isDefault (entries[(size_t) selected]));
        revealButton.setButtonText (builtIn ? "Show folder" : "Show in Finder");
    }

    void TemplateManager::rename()
    {
        if (! isPositiveAndBelow (selected, (int) entries.size()) || entries[(size_t) selected].builtIn) return;
        auto file = entries[(size_t) selected].file;
        auto* w = new AlertWindow ("Rename template", {}, MessageBoxIconType::NoIcon);
        w->addTextEditor ("name", file.getFileNameWithoutExtension(), "New name:");
        w->addButton ("Rename", 1, KeyPress (KeyPress::returnKey));
        w->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        w->enterModalState (true, ModalCallbackFunction::create ([safe = SafePointer<TemplateManager> (this), w, file] (int result)
        {
            if (result == 0 || safe == nullptr) return;
            auto name = File::createLegalFileName (w->getTextEditorContents ("name").trim());
            if (name.isEmpty()) return;
            auto target = file.getSiblingFile (name + file.getFileExtension());
            if (target.exists() && target != file) { safe->callbacks.message ("There's already a template called \"" + name + "\"."); return; }
            auto wasDefault = SessionController::defaultTemplate() == file;
            auto wasFav = SessionController::isFavouriteTemplate (file, safe->kind);
            if (file.moveFileTo (target))
            {
                if (wasDefault) SessionController::setDefaultTemplate (target);
                if (wasFav) { SessionController::setFavouriteTemplate (file, safe->kind, false); SessionController::setFavouriteTemplate (target, safe->kind, true); }
                safe->callbacks.message ("Renamed to \"" + name + "\".");
                for (size_t i = 0; i < safe->entries.size(); ++i)
                    if (safe->entries[i].file == file) safe->entries[i].file = target;
                safe->refresh();
            }
        }), true);
    }

    void TemplateManager::duplicate()
    {
        if (! isPositiveAndBelow (selected, (int) entries.size()) || entries[(size_t) selected].builtIn) return;
        auto file = entries[(size_t) selected].file;
        auto copy = file.getParentDirectory().getNonexistentChildFile (file.getFileNameWithoutExtension() + " copy", file.getFileExtension(), true);
        if (file.copyFileTo (copy))
        {
            entries[(size_t) selected].file = copy;   // select the copy
            callbacks.message ("Made \"" + copy.getFileNameWithoutExtension() + "\".");
            refresh();
        }
    }

    void TemplateManager::moveTo()
    {
        if (! isPositiveAndBelow (selected, (int) entries.size()) || entries[(size_t) selected].builtIn) return;
        auto file = entries[(size_t) selected].file;
        PopupMenu m;
        for (int k = 0; k < 3; ++k)
            m.addItem (k + 1, SessionController::templateKindName (k), k != kind);
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&moveButton),
                         [safe = SafePointer<TemplateManager> (this), file] (int r)
        {
            if (r <= 0 || safe == nullptr) return;
            auto k = r - 1;
            auto target = SessionController::templatesFolder (k).getNonexistentChildFile (file.getFileNameWithoutExtension(), file.getFileExtension(), false);
            auto wasDefault = SessionController::defaultTemplate() == file;
            auto wasFav = SessionController::isFavouriteTemplate (file, safe->kind);
            if (file.moveFileTo (target))
            {
                if (wasDefault) SessionController::setDefaultTemplate (target);
                if (wasFav) { SessionController::setFavouriteTemplate (file, safe->kind, false); SessionController::setFavouriteTemplate (target, k, true); }
                safe->callbacks.message ("\"" + target.getFileNameWithoutExtension() + "\" is now a " + SessionController::templateKindName (k).toLowerCase() + " template.");
                safe->kind = k;
                safe->entries.clear();
                safe->entries.push_back ({ target, false });
                safe->selected = 0;
                safe->refresh();
            }
        });
    }

    void TemplateManager::remove()
    {
        if (! isPositiveAndBelow (selected, (int) entries.size()) || entries[(size_t) selected].builtIn) return;
        auto file = entries[(size_t) selected].file;
        AlertWindow::showOkCancelBox (MessageBoxIconType::QuestionIcon, "Delete template",
                                      "Move \"" + file.getFileNameWithoutExtension() + "\" to the Trash? Sessions you made from it aren't touched.",
                                      "Move to Trash", "Cancel", this,
                                      ModalCallbackFunction::create ([safe = SafePointer<TemplateManager> (this), file] (int ok)
        {
            if (ok == 0 || safe == nullptr) return;
            if (SessionController::defaultTemplate() == file) SessionController::setDefaultTemplate ({});
            SessionController::setFavouriteTemplate (file, safe->kind, false);
            if (file.moveToTrash())
            {
                safe->callbacks.message ("\"" + file.getFileNameWithoutExtension() + "\" moved to the Trash.");
                safe->selected = 0;
                safe->refresh (false);
            }
        }));
    }

    //==========================================================================
    void TemplateManager::paint (Graphics& g)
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

        auto inner = panel.reduced (28, 22);
        g.setColour (theme::text);
        g.setFont (theme::ui (22.0f, true));
        g.drawText ("Session templates", inner.removeFromTop (30), Justification::centredLeft);
        g.setColour (theme::dim);
        g.setFont (theme::ui (12.5f));
        g.drawText (kindBlurb (kind), inner.removeFromTop (20), Justification::centredLeft);

        // Detail panel
        if (detail.isEmpty() || ! isPositiveAndBelow (selected, (int) entries.size())) return;
        auto d = detail.toFloat();
        g.setColour (Colours::black.withAlpha (0.35f));
        g.fillRoundedRectangle (d, 10.0f);
        g.setColour (Colours::black.withAlpha (0.8f));
        g.drawRoundedRectangle (d.reduced (0.5f), 10.0f, 1.0f);
        g.setColour (Colours::white.withAlpha (0.05f));
        g.drawLine (d.getX() + 10.0f, d.getBottom() - 0.5f, d.getRight() - 10.0f, d.getBottom() - 0.5f, 1.0f);

        auto& e = entries[(size_t) selected];
        auto r = detail.reduced (22, 18);
        r.removeFromBottom (78 + 12);   // the buttons
        auto head = r.removeFromTop (30);
        g.setColour (theme::text);
        g.setFont (theme::ui (19.0f, true));
        auto titleW = jmin (head.getWidth() - 140, GlyphArrangement::getStringWidthInt (theme::ui (19.0f, true), titleOf (e)) + 4);
        g.drawText (titleOf (e), head.withWidth (titleW), Justification::centredLeft, true);
        // Click the star (or the word beside it) to make it a favourite
        auto fav = SessionController::isFavouriteTemplate (e.builtIn ? File() : e.file, kind);
        starArea = Rectangle<int> (head.getX() + titleW + 10, head.getY() + 3, 110, 24);
        drawStar (g, starArea.toFloat().removeFromLeft (24.0f).withSizeKeepingCentre (17.0f, 17.0f), fav, fav ? Colour (0xffe6b23a) : theme::dim);
        g.setColour (fav ? Colour (0xffe6b23a) : theme::dim);
        g.setFont (theme::ui (11.5f, true));
        g.drawText (fav ? "Favourite" : "Add to favourites", starArea.withTrimmedLeft (26), Justification::centredLeft, false);

        auto badges = r.removeFromTop (22).toFloat();
        auto bx = badges.getX();
        auto addBadge = [&] (const String& text, Colour c)
        {
            auto w = badgeWidth (text);
            drawBadge (g, { bx, badges.getY() + 4.0f, w, 15.0f }, text, c);
            bx += w + 6.0f;
        };
        addBadge (SessionController::templateKindName (kind).toUpperCase(), theme::text.withAlpha (0.8f));
        if (e.builtIn) addBadge ("BUILT-IN", theme::dim);
        if (isDefault (e)) addBadge ("DEFAULT FOR NEW SESSIONS", theme::accent);
        if (! e.builtIn)
        {
            g.setColour (theme::dim);
            g.setFont (theme::ui (11.0f));
            g.drawText ("Edited " + describeAge (e.file.getLastModificationTime()), badges.withTrimmedLeft (bx - badges.getX() + 4.0f).toNearestInt(),
                        Justification::centredLeft, true);
        }

        r.removeFromTop (8);
        if (e.builtIn)
        {
            g.setColour (theme::text.withAlpha (0.85f));
            g.setFont (theme::ui (12.5f));
            auto textArea = r.removeFromTop (54);
            g.drawFittedText (SessionController::builtInDescription (kind), textArea, Justification::topLeft, 4, 1.0f);
            r.removeFromTop (6);
        }

        // Sections: tracks (colour chips), buses, returns, master chain
        auto section = [&] (const String& title, const StringArray& items, const Array<Colour>* colours)
        {
            if (items.isEmpty() || r.getHeight() < 40) return;
            g.setColour (theme::dim);
            g.setFont (theme::ui (10.0f, true));
            g.drawText (title + "  " + String (items.size()), r.removeFromTop (18), Justification::centredLeft);
            auto rowArea = r.removeFromTop (24).toFloat();
            auto x = rowArea.getX();
            auto y = rowArea.getY();
            g.setFont (theme::ui (11.5f, true));
            for (int i = 0; i < items.size(); ++i)
            {
                auto w = (float) GlyphArrangement::getStringWidthInt (theme::ui (11.5f, true), items[i]) + (colours != nullptr ? 34.0f : 20.0f);
                if (x + w > rowArea.getRight())
                {
                    if (r.getHeight() < 30) { g.setColour (theme::dim); g.drawText ("+" + String (items.size() - i) + " more", Rectangle<float> (x, y, 80.0f, 21.0f), Justification::centredLeft); break; }
                    x = rowArea.getX();
                    y += 26.0f;
                    r.removeFromTop (26);
                }
                Rectangle<float> chip (x, y, w, 21.0f);
                g.setColour (theme::raised);
                g.fillRoundedRectangle (chip, 4.0f);
                g.setColour (Colours::black.withAlpha (0.7f));
                g.drawRoundedRectangle (chip.reduced (0.5f), 4.0f, 1.0f);
                auto textArea = chip.reduced (8.0f, 0.0f);
                if (colours != nullptr && i < colours->size())
                {
                    g.setColour ((*colours)[i]);
                    g.fillRoundedRectangle (textArea.removeFromLeft (8.0f).withSizeKeepingCentre (8.0f, 8.0f), 2.0f);
                    textArea.removeFromLeft (6.0f);
                }
                g.setColour (theme::text.withAlpha (0.9f));
                g.drawText (items[i], textArea, Justification::centredLeft, false);
                x += w + 6.0f;
            }
            r.removeFromTop (10);
        };
        section ("TRACKS", summary.tracks, &summary.trackColours);
        section ("BUSES", summary.buses, nullptr);
        section ("RETURNS", summary.returns, nullptr);
        section ("MASTER CHAIN", summary.master, nullptr);
        if (! e.builtIn && summary.plugins > 0 && r.getHeight() > 20)
        {
            g.setColour (theme::dim);
            g.setFont (theme::ui (11.0f));
            g.drawText (String (summary.plugins) + " plugins in all, with their settings. Audio, automation and the key are never part of a template.",
                        r.removeFromTop (18), Justification::centredLeft, true);
        }
    }

    void TemplateManager::resized()
    {
        panel = getLocalBounds().withSizeKeepingCentre (jmin (1040, getWidth() - 40), jmin (680, getHeight() - 40));
        auto r = panel.reduced (28, 0);
        r.removeFromTop (88);

        auto tabRow = r.removeFromTop (64);
        auto tabW = (tabRow.getWidth() - 2 * 12) / 3;
        for (auto* t : tabs)
        {
            t->setBounds (tabRow.removeFromLeft (tabW));
            tabRow.removeFromLeft (12);
        }
        r.removeFromTop (16);

        auto bottom = r.removeFromBottom (64).withSizeKeepingCentre (r.getWidth(), 34);
        closeButton.setBounds (bottom.removeFromRight (110));
        saveCurrentButton.setBounds (bottom.removeFromLeft (330));

        auto listArea = r.removeFromLeft (350);
        rowView.setBounds (listArea);
        rowHolder.setBounds (0, 0, listArea.getWidth() - (rows.size() * 58 > listArea.getHeight() ? 10 : 0), rows.size() * 58);
        for (int i = 0; i < rows.size(); ++i)
            rows[i]->setBounds (0, i * 58, rowHolder.getWidth(), 58);

        r.removeFromLeft (18);
        detail = r;

        auto actions = detail.reduced (22, 18).removeFromBottom (78);
        auto top = actions.removeFromTop (36);
        useButton.setBounds (top.removeFromLeft (220));
        top.removeFromLeft (8);
        editButton.setBounds (top.removeFromLeft (140));
        top.removeFromLeft (8);
        defaultButton.setBounds (top.removeFromLeft (140));
        actions.removeFromTop (8);
        auto second = actions.removeFromTop (30);
        auto w = (second.getWidth() - 4 * 6) / 5;
        for (auto* b : { &renameButton, &duplicateButton, &moveButton, &revealButton, &deleteButton })
        {
            b->setBounds (second.removeFromLeft (w));
            second.removeFromLeft (6);
        }
    }

    void TemplateManager::toggleFavourite (int index)
    {
        if (! isPositiveAndBelow (index, (int) entries.size())) return;
        auto e = entries[(size_t) index];
        auto f = e.builtIn ? File() : e.file;
        auto on = ! SessionController::isFavouriteTemplate (f, kind);
        SessionController::setFavouriteTemplate (f, kind, on);
        callbacks.message ("\"" + titleOf (e) + "\"" + (on ? " is a favourite: it's listed first, here and on the start screen." : " is no longer a favourite."));
        // Keep it selected wherever it moves to
        selected = index;
        if (e.builtIn)
        {
            refresh (false);
            for (int i = 0; i < (int) entries.size(); ++i) if (entries[(size_t) i].builtIn) { selectEntry (i); break; }
        }
        else refresh (true);
    }

    void TemplateManager::mouseUp (const MouseEvent& e)
    {
        if (starArea.contains (e.getPosition())) { toggleFavourite (selected); return; }
        if (! panel.contains (e.getPosition()))
            callbacks.close();
    }

    bool TemplateManager::keyPressed (const KeyPress& k)
    {
        if (k == KeyPress::escapeKey)          { callbacks.close(); return true; }
        if (k == KeyPress::returnKey)          { useButton.triggerClick(); return true; }
        if (k == KeyPress::upKey)              { selectEntry (selected - 1); return true; }
        if (k == KeyPress::downKey)            { selectEntry (selected + 1); return true; }
        if (k == KeyPress::leftKey && kind > 0)  { kind--; selected = 0; refresh (false); return true; }
        if (k == KeyPress::rightKey && kind < 2) { kind++; selected = 0; refresh (false); return true; }
        return false;
    }
}
