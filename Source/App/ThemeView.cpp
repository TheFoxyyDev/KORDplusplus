#include "Views.h"

namespace mixchive
{
    using namespace juce;

    //==========================================================================
    File ThemeView::themesFolder()
    {
        auto d = paths::appSupport().getChildFile ("Themes");
        d.createDirectory();
        return d;
    }

    std::vector<theme::Theme> ThemeView::allThemes()
    {
        auto list = theme::builtInThemes();

        auto files = themesFolder().findChildFiles (File::findFiles, false, "*.xml");
        files.sort();
        for (auto& f : files)
            if (auto xml = XmlDocument::parse (f))
                if (auto t = theme::Theme::fromXml (*xml))
                    list.push_back (*t);

        return list;
    }

    bool ThemeView::saveCustom (const theme::Theme& t)
    {
        auto safeName = File::createLegalFileName (t.name);
        return t.toXml()->writeTo (themesFolder().getChildFile (safeName + ".xml"));
    }

    void ThemeView::deleteCustom (const String& name)
    {
        themesFolder().getChildFile (File::createLegalFileName (name) + ".xml").deleteFile();
    }

    //==========================================================================
    class ThemeView::Swatch : public Component, public SettableTooltipClient
    {
    public:
        Swatch (ThemeView& o, String k, String l) : owner (o), key (std::move (k)), label (std::move (l)) {}

        void setColour (Colour c, bool canEdit) { colour = c; editable = canEdit; repaint(); }

        void paint (Graphics& g) override
        {
            auto r = getLocalBounds();
            auto box = r.removeFromLeft (44).reduced (0, 3).toFloat();
            g.setColour (colour);
            g.fillRoundedRectangle (box, 4.0f);
            g.setColour (theme::line.brighter (0.2f));
            g.drawRoundedRectangle (box.reduced (0.5f), 4.0f, 1.0f);

            r.removeFromLeft (12);
            g.setColour (theme::text);
            g.setFont (theme::ui (14.0f));
            g.drawText (label, r.removeFromLeft (r.getWidth() - 90), Justification::centredLeft);
            g.setColour (theme::dim);
            g.setFont (theme::mono (12.0f));
            g.drawText ("#" + colour.toDisplayString (false), r, Justification::centredRight);
        }

        void mouseUp (const MouseEvent& e) override
        {
            if (! getLocalBounds().contains (e.getPosition()))
                return;

            if (! editable)
            {
                owner.ctx.showMessage ("Built-in themes can't be changed. Press Duplicate to make your own copy.");
                return;
            }

            auto selector = std::make_unique<ColourSelector> (ColourSelector::showColourAtTop | ColourSelector::showSliders
                                                              | ColourSelector::showColourspace);
            selector->setCurrentColour (colour, dontSendNotification);
            selector->setSize (300, 320);

            struct Listener : public ChangeListener
            {
                Listener (Swatch& s) : swatch (&s) {}
                void changeListenerCallback (ChangeBroadcaster* b) override
                {
                    if (auto* cs = dynamic_cast<ColourSelector*> (b))
                        if (swatch != nullptr)
                            swatch->owner.colourChanged (swatch->key, cs->getCurrentColour());
                }
                SafePointer<Swatch> swatch;
            };

            // The listener lives as long as the selector does.
            auto* raw = selector.get();
            auto listener = std::make_shared<Listener> (*this);
            raw->addChangeListener (listener.get());
            listeners.push_back (listener);

            CallOutBox::launchAsynchronously (std::move (selector), getScreenBounds().removeFromLeft (44), nullptr);
        }

        ThemeView& owner;
        String key, label;
        Colour colour;
        bool editable = false;
        std::vector<std::shared_ptr<ChangeListener>> listeners;
    };

    //==========================================================================
    namespace
    {
        // A miniature of the arrangement so you can see a theme before using it.
        struct Preview : public Component
        {
            const theme::Theme* t = nullptr;

            void paint (Graphics& g) override
            {
                if (t == nullptr) return;
                auto c = [this] (const char* k) { return t->get (k); };

                auto r = getLocalBounds().toFloat();
                g.setColour (c ("bg"));
                g.fillRoundedRectangle (r, 6.0f);
                g.setColour (c ("line"));
                g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.0f);

                auto inner = r.reduced (10.0f);
                auto top = inner.removeFromTop (26.0f);
                g.setColour (c ("panel"));
                g.fillRoundedRectangle (top, 3.0f);
                g.setColour (c ("text"));
                g.setFont (theme::ui (13.0f, true));
                g.drawText ("MIXCHIVE", top.reduced (8.0f, 0.0f), Justification::centredLeft);
                auto play = top.removeFromRight (60.0f).reduced (4.0f);
                g.setColour (c ("accent"));
                g.fillRoundedRectangle (play, 3.0f);
                g.setColour (c ("accent").getPerceivedBrightness() > 0.6f ? Colour (0xff101214) : Colours::white);
                g.setFont (theme::ui (11.0f));
                g.drawText ("Play", play, Justification::centred);

                inner.removeFromTop (8.0f);
                auto& palette = theme::trackPalette();
                const char* names[] = { "Beat", "Lead Vocal", "Adlibs" };
                for (int i = 0; i < 3; ++i)
                {
                    auto row = inner.removeFromTop (40.0f);
                    auto header = row.removeFromLeft (110.0f);
                    g.setColour (c ("raised"));
                    g.fillRect (header);
                    g.setColour (palette[i * 3]);
                    g.fillRect (header.removeFromLeft (4.0f));
                    g.setColour (c ("text"));
                    g.setFont (theme::ui (12.0f, true));
                    g.drawText (names[i], header.reduced (8.0f, 0.0f), Justification::centredLeft);

                    g.setColour (c ("panel"));
                    g.fillRect (row);
                    g.setColour (c ("line"));
                    for (int x = 0; x < 6; ++x)
                        g.drawVerticalLine ((int) (row.getX() + x * row.getWidth() / 6), row.getY(), row.getBottom());

                    auto clip = row.reduced (0.0f, 4.0f).withTrimmedLeft (20.0f + i * 30.0f).withWidth (row.getWidth() * 0.55f);
                    g.setColour (palette[i * 3].withAlpha (0.25f));
                    g.fillRoundedRectangle (clip, 3.0f);
                    g.setColour (palette[i * 3].withAlpha (0.85f));
                    g.fillRect (clip.removeFromTop (8.0f));
                    inner.removeFromTop (2.0f);
                }

                auto px = inner.getX() + 110.0f + (inner.getWidth() - 110.0f) * 0.42f;
                g.setColour (c ("playhead"));
                g.fillRect (px, r.getY() + 44.0f, 1.5f, 126.0f);

                auto meters = inner.removeFromTop (24.0f).reduced (0.0f, 6.0f);
                g.setColour (c ("good"));  g.fillRect (meters.removeFromLeft (meters.getWidth() * 0.55f));
                g.setColour (c ("warn"));  g.fillRect (meters.removeFromLeft (30.0f));
                g.setColour (c ("bad"));   g.fillRect (meters.removeFromLeft (12.0f));
                g.setColour (c ("dim"));
                g.setFont (theme::ui (11.0f));
                g.drawText ("  secondary text", meters, Justification::centredLeft);
            }
        };
    }

    //==========================================================================
    ThemeView::ThemeView (AppContext& c) : ctx (c)
    {
        list.setModel (this);
        list.setRowHeight (30);

        useButton.onClick       = [this] { if (auto* t = selectedTheme()) ctx.useTheme (t->name); list.repaint(); };
        duplicateButton.onClick = [this] { duplicateSelected(); };
        newButton.onClick       = [this]
        {
            auto t = theme::current ("My Theme");
            int n = 1;
            auto names = [this] { StringArray s; for (auto& x : themes) s.add (x.name); return s; }();
            while (names.contains (t.name)) t.name = "My Theme " + String (++n);
            saveCustom (t);
            reload (t.name);
        };
        deleteButton.onClick = [this] { deleteSelected(); };

        nameEditor.setEditable (true);
        nameEditor.setFont (theme::ui (20.0f, true));
        nameEditor.onTextChange = [this]
        {
            auto* t = selectedTheme();
            auto newName = nameEditor.getText().trim();
            if (t == nullptr || t->builtIn || newName.isEmpty() || newName == t->name)
                return;

            auto wasActive = ctx.currentThemeName() == t->name;
            deleteCustom (t->name);
            t->name = newName;
            saveCustom (*t);
            if (wasActive) ctx.useTheme (newName);
            reload (newName);
        };

        hint.setFont (theme::ui (13.0f));
        hint.setColour (Label::textColourId, theme::dim);
        hint.setJustificationType (Justification::topLeft);

        for (auto& [key, label] : theme::colourKeys())
            addAndMakeVisible (swatches.add (new Swatch (*this, key, label)));

        preview = std::make_unique<Preview>();

        for (auto* comp : std::initializer_list<Component*> { &list, &useButton, &duplicateButton, &newButton, &deleteButton,
                                                             &nameEditor, &hint, preview.get() })
            addAndMakeVisible (comp);

        reload (ctx.currentThemeName());
    }

    ThemeView::~ThemeView() = default;

    void ThemeView::reload (const String& selectName)
    {
        themes = allThemes();
        list.updateContent();

        int index = 0;
        for (int i = 0; i < (int) themes.size(); ++i)
            if (themes[(size_t) i].name == selectName)
                index = i;

        list.selectRow (index);
        showEditorFor (index);
        list.repaint();
    }

    theme::Theme* ThemeView::selectedTheme()
    {
        auto row = list.getSelectedRow();
        return isPositiveAndBelow (row, (int) themes.size()) ? &themes[(size_t) row] : nullptr;
    }

    void ThemeView::showEditorFor (int index)
    {
        if (! isPositiveAndBelow (index, (int) themes.size()))
            return;

        auto& t = themes[(size_t) index];
        nameEditor.setText (t.name, dontSendNotification);
        nameEditor.setEditable (! t.builtIn, ! t.builtIn);
        deleteButton.setEnabled (! t.builtIn);
        useButton.setEnabled (ctx.currentThemeName() != t.name);
        hint.setText (t.builtIn ? "Built-in theme. Press Duplicate to make an editable copy."
                                : "Your theme. Click a colour to change it; changes are saved straight away"
                                  " and show live if this theme is in use. Double-click the name to rename it.",
                      dontSendNotification);

        int i = 0;
        for (auto& [key, label] : theme::colourKeys())
            swatches[i++]->setColour (t.get (key), ! t.builtIn);

        if (auto* p = dynamic_cast<Preview*> (preview.get()))
        {
            p->t = &t;
            p->repaint();
        }
    }

    void ThemeView::colourChanged (const String& key, Colour c)
    {
        auto* t = selectedTheme();
        if (t == nullptr || t->builtIn)
            return;

        t->set (key, c);
        saveCustom (*t);
        showEditorFor (list.getSelectedRow());

        if (ctx.currentThemeName() == t->name)
        {
            theme::apply (*t);
            if (ctx.themeEdited) ctx.themeEdited();
        }
    }

    void ThemeView::duplicateSelected()
    {
        auto* t = selectedTheme();
        if (t == nullptr) return;

        auto copy = *t;
        copy.builtIn = false;
        StringArray names;
        for (auto& x : themes) names.add (x.name);
        copy.name = t->name + " copy";
        int n = 1;
        while (names.contains (copy.name)) copy.name = t->name + " copy " + String (++n);

        saveCustom (copy);
        reload (copy.name);
        ctx.showMessage ("Made \"" + copy.name + "\". Click its colours to change them.");
    }

    void ThemeView::deleteSelected()
    {
        auto* t = selectedTheme();
        if (t == nullptr || t->builtIn) return;

        auto name = t->name;
        if (ctx.currentThemeName() == name)
            ctx.useTheme ("Midnight");
        deleteCustom (name);
        reload (ctx.currentThemeName());
        ctx.showMessage ("Deleted \"" + name + "\".");
    }

    //==========================================================================
    int ThemeView::getNumRows() { return (int) themes.size(); }

    void ThemeView::paintListBoxItem (int row, Graphics& g, int w, int h, bool selected)
    {
        if (! isPositiveAndBelow (row, (int) themes.size())) return;
        auto& t = themes[(size_t) row];

        if (selected)
            g.fillAll (theme::accent.withAlpha (0.22f));

        // Little palette chips
        auto chips = Rectangle<int> (10, (h - 14) / 2, 14, 14);
        for (auto key : { "bg", "panel", "accent" })
        {
            g.setColour (t.get (key));
            g.fillRoundedRectangle (chips.toFloat(), 3.0f);
            g.setColour (theme::line);
            g.drawRoundedRectangle (chips.toFloat().reduced (0.5f), 3.0f, 1.0f);
            chips.translate (16, 0);
        }

        g.setColour (theme::text);
        g.setFont (theme::ui (14.0f, ctx.currentThemeName() == t.name));
        g.drawText (t.name, 66, 0, w - 140, h, Justification::centredLeft, true);

        g.setColour (theme::dim);
        g.setFont (theme::ui (12.0f));
        g.drawText (ctx.currentThemeName() == t.name ? "In use" : (t.builtIn ? "Built-in" : "Yours"),
                    w - 80, 0, 72, h, Justification::centredRight);
    }

    void ThemeView::selectedRowsChanged (int row) { showEditorFor (row); }

    void ThemeView::listBoxItemDoubleClicked (int row, const MouseEvent&)
    {
        if (isPositiveAndBelow (row, (int) themes.size()))
        {
            ctx.useTheme (themes[(size_t) row].name);
            showEditorFor (row);
            list.repaint();
        }
    }

    void ThemeView::paint (Graphics& g)
    {
        g.fillAll (theme::bg);
        g.setColour (theme::dim);
        g.setFont (theme::ui (11.0f, true));
        g.drawText ("THEMES", 16, 12, 200, 16, Justification::centredLeft);
    }

    void ThemeView::resized()
    {
        auto r = getLocalBounds().reduced (16);
        r.removeFromTop (22);

        auto left = r.removeFromLeft (280);
        auto buttons = left.removeFromBottom (68);
        list.setBounds (left.withTrimmedBottom (8));
        auto row1 = buttons.removeFromTop (30);
        useButton.setBounds (row1);
        buttons.removeFromTop (8);
        auto row2 = buttons.removeFromTop (30);
        auto bw = (row2.getWidth() - 12) / 3;
        newButton.setBounds (row2.removeFromLeft (bw));
        row2.removeFromLeft (6);
        duplicateButton.setBounds (row2.removeFromLeft (bw));
        row2.removeFromLeft (6);
        deleteButton.setBounds (row2);

        r.removeFromLeft (24);
        nameEditor.setBounds (r.removeFromTop (34).withWidth (jmin (400, r.getWidth())));
        hint.setBounds (r.removeFromTop (40).withWidth (jmin (560, r.getWidth())));
        r.removeFromTop (8);

        auto editor = r.removeFromLeft (jmin (380, r.getWidth() / 2));
        for (auto* s : swatches)
        {
            s->setBounds (editor.removeFromTop (34));
            editor.removeFromTop (4);
        }

        r.removeFromLeft (24);
        preview->setBounds (r.removeFromTop (240).withWidth (jmin (520, r.getWidth())));
    }
}
