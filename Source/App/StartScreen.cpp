#include "StartScreen.h"
#include "SessionController.h"
#include "Theme.h"

namespace mixchive
{
    using namespace juce;

    namespace
    {
        // "8 tracks, 4 buses, 3 returns" from a session/template file, without loading it.
        String describeSessionFile (const File& f)
        {
            auto xml = XmlDocument::parse (f);
            if (xml == nullptr)
                return {};
            int tracks = 0, buses = 0, plugins = 0;
            std::function<void (const XmlElement&)> walk = [&] (const XmlElement& e)
            {
                if (e.hasTagName ("TRACK"))       ++tracks;
                if (e.hasTagName ("FOLDERTRACK")) ++buses;
                if (e.hasTagName ("PLUGIN") && e.getStringAttribute ("type") == "vst") ++plugins;
                for (auto* c : e.getChildIterator())
                    walk (*c);
            };
            walk (*xml);
            StringArray parts;
            parts.add (String (tracks) + (tracks == 1 ? " track" : " tracks"));
            if (buses > 0)   parts.add (String (buses) + (buses == 1 ? " bus" : " buses"));
            if (plugins > 0) parts.add (String (plugins) + (plugins == 1 ? " plugin" : " plugins"));
            return parts.joinIntoString (", ");
        }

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
    class StartScreen::Card : public Component
    {
    public:
        enum class Kind { blank, vocal, user };
        Card (Kind k, String t, String d, bool isDefault, std::function<void()> click, bool fav = false)
            : kind (k), title (std::move (t)), detail (std::move (d)), byDefault (isDefault), favourite (fav), onClick (std::move (click))
        {
            setMouseCursor (MouseCursor::PointingHandCursor);
        }

        void paint (Graphics& g) override
        {
            auto r = getLocalBounds().toFloat().reduced (1.0f);
            auto over = isMouseOver();
            g.setColour (over ? theme::accent.withAlpha (0.12f) : theme::raised);
            g.fillRoundedRectangle (r, 8.0f);
            g.setColour (over ? theme::accent : theme::line);
            g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, over ? 1.5f : 1.0f);

            // Icon: an empty page, a mic, or stacked lanes
            auto icon = r.removeFromLeft (64.0f).withSizeKeepingCentre (30.0f, 30.0f);
            g.setColour (over ? theme::accent : theme::dim);
            if (kind == Kind::blank)
            {
                g.drawRoundedRectangle (icon.reduced (4.0f, 0.0f), 3.0f, 1.6f);
                g.drawLine (icon.getCentreX(), icon.getCentreY() - 6.0f, icon.getCentreX(), icon.getCentreY() + 6.0f, 1.6f);
                g.drawLine (icon.getCentreX() - 6.0f, icon.getCentreY(), icon.getCentreX() + 6.0f, icon.getCentreY(), 1.6f);
            }
            else if (kind == Kind::vocal)
            {
                g.fillRoundedRectangle (icon.withSizeKeepingCentre (10.0f, 17.0f).translated (0.0f, -5.0f), 5.0f);
                Path arc;
                arc.addCentredArc (icon.getCentreX(), icon.getCentreY() - 2.0f, 9.0f, 9.0f, 0.0f,
                                   MathConstants<float>::halfPi, MathConstants<float>::pi * 1.5f, true);
                g.strokePath (arc, PathStrokeType (1.6f));
                g.drawLine (icon.getCentreX(), icon.getCentreY() + 7.0f, icon.getCentreX(), icon.getBottom(), 1.6f);
            }
            else
            {
                for (int i = 0; i < 4; ++i)
                    g.fillRoundedRectangle (icon.getX(), icon.getY() + 2.0f + i * 7.0f, icon.getWidth() - (i % 2) * 8.0f, 4.0f, 1.5f);
            }

            r.removeFromRight (12.0f);
            auto top = r.removeFromTop (r.getHeight() * 0.55f);
            g.setColour (theme::text);
            g.setFont (theme::ui (14.0f, true));
            g.drawText (title, top.withTrimmedBottom (2.0f), Justification::bottomLeft, true);
            auto badgeX = top.getX() + (float) GlyphArrangement::getStringWidthInt (theme::ui (14.0f, true), title) + 8.0f;
            if (favourite)
            {
                Path star;
                star.addStar ({ badgeX + 7.0f, top.getBottom() - 10.0f }, 5, 3.0f, 7.0f, 0.0f);
                g.setColour (Colour (0xffe6b23a));
                g.fillPath (star);
                badgeX += 20.0f;
            }
            if (byDefault)
            {
                auto badge = Rectangle<float> (badgeX, top.getBottom() - 17.0f, 52.0f, 14.0f);
                g.setColour (theme::accent.withAlpha (0.2f));
                g.fillRoundedRectangle (badge, 3.0f);
                g.setColour (theme::accent);
                g.setFont (theme::ui (8.5f, true));
                g.drawText ("DEFAULT", badge, Justification::centred);
            }
            g.setColour (theme::dim);
            g.setFont (theme::ui (11.5f));
            g.drawText (detail, r.withTrimmedTop (2.0f), Justification::topLeft, true);
        }

        void mouseEnter (const MouseEvent&) override { repaint(); }
        void mouseExit (const MouseEvent&) override  { repaint(); }
        void mouseUp (const MouseEvent& e) override
        {
            if (getLocalBounds().contains (e.getPosition()) && onClick != nullptr)
                onClick();
        }

    private:
        Kind kind;
        String title, detail;
        bool byDefault, favourite;
        std::function<void()> onClick;
    };

    //==========================================================================
    class StartScreen::RecentRow : public Component, public SettableTooltipClient
    {
    public:
        RecentRow (File f, std::function<void()> click) : file (std::move (f)), onClick (std::move (click))
        {
            setMouseCursor (MouseCursor::PointingHandCursor);
            setTooltip (file.getFullPathName());
        }

        void paint (Graphics& g) override
        {
            auto r = getLocalBounds().toFloat().reduced (1.0f);
            if (isMouseOver())
            {
                g.setColour (theme::accent.withAlpha (0.12f));
                g.fillRoundedRectangle (r, 5.0f);
            }
            r.reduce (10.0f, 4.0f);
            g.setColour (theme::text);
            g.setFont (theme::ui (13.0f, true));
            g.drawText (file.getFileNameWithoutExtension(), r.removeFromTop (r.getHeight() * 0.55f), Justification::bottomLeft, true);
            g.setColour (theme::dim);
            g.setFont (theme::ui (10.5f));
            g.drawText (describeAge (file.getLastModificationTime()) + "   " + file.getParentDirectory().getFileName(),
                        r, Justification::topLeft, true);
        }

        void mouseEnter (const MouseEvent&) override { repaint(); }
        void mouseExit (const MouseEvent&) override  { repaint(); }
        void mouseUp (const MouseEvent& e) override
        {
            if (getLocalBounds().contains (e.getPosition()) && onClick != nullptr)
                onClick();
        }

    private:
        File file;
        std::function<void()> onClick;
    };

    //==========================================================================
    StartScreen::StartScreen (Callbacks cb, StringArray recentPaths) : callbacks (std::move (cb))
    {
        setWantsKeyboardFocus (true);
        auto def = SessionController::defaultTemplate();

        auto add = [this] (Card::Kind k, const String& title, const String& detail, bool isDefault, std::function<void()> click)
        {
            addAndMakeVisible (cards.add (new Card (k, title, detail, isDefault, std::move (click))));
        };

        // Favourites first (the built-in vocal session too, if you starred it), then the rest.
        auto vocalFav = SessionController::isFavouriteTemplate (File(), 0);
        auto addVocal = [&]
        {
            addAndMakeVisible (cards.add (new Card (Card::Kind::vocal, "Vocal session", "Instrumental, Main Vocals, Doubles and Adlibs on their own buses, "
                                                                                      "plus KRD reverb and delay returns",
                                                    ! def.existsAsFile(), [this] { callbacks.fromTemplate (File()); }, vocalFav)));
        };
        auto templates = SessionController::listTemplates();
        auto isFav = [] (const File& t) { return SessionController::isFavouriteTemplate (t, SessionController::templateKindOf (t)); };
        std::stable_partition (templates.begin(), templates.end(), isFav);
        if (vocalFav) addVocal();
        for (auto& t : templates)
            addAndMakeVisible (cards.add (new Card (Card::Kind::user, t.getFileNameWithoutExtension(),
                 "Your " + SessionController::templateKindName (SessionController::templateKindOf (t)).toLowerCase() + " template: " + describeSessionFile (t),
                 t == def, [this, t] { callbacks.fromTemplate (t); }, isFav (t))));
        if (! vocalFav)
        {
            // Not a favourite: it goes after your favourites, before the rest
            int favCount = 0;
            for (auto& t : templates) favCount += isFav (t) ? 1 : 0;
            addVocal();
            cards.move (cards.size() - 1, favCount);
        }

        add (Card::Kind::blank, "Blank", "Just the REC track and one empty track", false, [this] { callbacks.blank(); });

        for (auto& p : recentPaths)
        {
            File f (p);
            if (f.existsAsFile() && recents.size() < 8)
                addAndMakeVisible (recents.add (new RecentRow (f, [this, f] { callbacks.open (f); })));
        }

        openOtherButton.onClick = [this] { callbacks.openOther(); };
        templatesButton.onClick = [this] { if (callbacks.templates) callbacks.templates(); };
        templatesButton.setTooltip ("Recording, mixing and mastering templates: start from one, edit, save, rename or delete");
        tourButton.onClick = [this] { if (callbacks.tour) callbacks.tour(); };
        tourButton.setColour (TextButton::buttonColourId, Colours::transparentBlack);
        tourButton.setColour (TextButton::textColourOffId, theme::accent);
        tourButton.setTooltip ("A one-minute walk through KORD's window");
        if (callbacks.cancel)
        {
            closeButton.setButtonText ("Cancel");
            closeButton.onClick = [this] { callbacks.cancel(); };
            closeButton.setTooltip ("Close this and keep the session you have open (Esc)");
        }
        else
        {
            closeButton.onClick = [this] { callbacks.blank(); };
            closeButton.setTooltip ("Close this and keep the blank session (Esc)");
        }
        addAndMakeVisible (openOtherButton);
        addAndMakeVisible (templatesButton);
        addAndMakeVisible (tourButton);
        addAndMakeVisible (closeButton);
    }

    StartScreen::~StartScreen() = default;

    void StartScreen::paint (Graphics& g)
    {
        g.fillAll (theme::bg.withAlpha (0.82f));

        auto p = panel.toFloat();
        g.setColour (Colours::black.withAlpha (0.35f));
        g.fillRoundedRectangle (p.translated (0.0f, 6.0f).expanded (4.0f), 14.0f);
        g.setColour (theme::panel);
        g.fillRoundedRectangle (p, 12.0f);
        g.setColour (theme::line);
        g.drawRoundedRectangle (p.reduced (0.5f), 12.0f, 1.0f);

        auto inner = panel.reduced (28, 22);
        g.setColour (theme::text);
        g.setFont (theme::ui (22.0f, true));
        g.drawText ("Start a song", inner.removeFromTop (30), Justification::centredLeft);
        g.setColour (theme::dim);
        g.setFont (theme::ui (12.5f));
        g.drawText ("Pick a template for a new session, or carry on with a recent one.", inner.removeFromTop (20), Justification::centredLeft);

        auto split = panel.getX() + (int) (panel.getWidth() * 0.6f);
        g.setColour (theme::line);
        g.drawVerticalLine (split, (float) panel.getY() + 96.0f, (float) panel.getBottom() - 70.0f);

        g.setColour (theme::dim);
        g.setFont (theme::ui (10.0f, true));
        g.drawText ("NEW FROM TEMPLATE", panel.getX() + 28, panel.getY() + 84, 300, 14, Justification::centredLeft);
        g.drawText ("RECENT", split + 22, panel.getY() + 84, 200, 14, Justification::centredLeft);
        if (recents.isEmpty())
        {
            g.setFont (theme::ui (12.0f));
            g.drawText ("Sessions you save or open show up here.", split + 22, panel.getY() + 108, panel.getRight() - split - 44, 40,
                        Justification::topLeft, true);
        }
    }

    void StartScreen::resized()
    {
        panel = getLocalBounds().withSizeKeepingCentre (jmin (900, getWidth() - 40), jmin (600, getHeight() - 40));

        auto content = panel.reduced (28, 0).withTrimmedTop (104).withTrimmedBottom (70);
        auto left = content.removeFromLeft ((int) (panel.getWidth() * 0.6f) - 28 - 14);
        content.removeFromLeft (22);

        auto cardH = jmin (74, (left.getHeight() - (cards.size() - 1) * 8) / jmax (1, cards.size()));
        for (auto* c : cards)
        {
            c->setBounds (left.removeFromTop (cardH));
            left.removeFromTop (8);
        }

        for (auto* r : recents)
            r->setBounds (content.removeFromTop (44));

        auto buttons = panel.reduced (28, 0).removeFromBottom (64).withSizeKeepingCentre (panel.getWidth() - 56, 32);
        closeButton.setBounds (buttons.removeFromRight (130));
        buttons.removeFromRight (10);
        openOtherButton.setBounds (buttons.removeFromRight (190));
        buttons.removeFromRight (10);
        templatesButton.setBounds (buttons.removeFromRight (150));
        templatesButton.setVisible (callbacks.templates != nullptr);
        tourButton.setBounds (buttons.removeFromLeft (220));
        tourButton.setVisible (callbacks.tour != nullptr);
    }

    void StartScreen::mouseUp (const MouseEvent& e)
    {
        // Clicking outside the panel is the same as "Start blank".
        if (! panel.contains (e.getPosition()))
            callbacks.cancel ? callbacks.cancel() : callbacks.blank();
    }

    bool StartScreen::keyPressed (const KeyPress& k)
    {
        if (k == KeyPress::escapeKey)
        {
            callbacks.cancel ? callbacks.cancel() : callbacks.blank();
            return true;
        }
        return false;
    }
}
