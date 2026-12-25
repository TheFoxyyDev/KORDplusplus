#pragma once

#include "FitWindow.h"
#include "Views.h"
#include "Theme.h"

namespace mixchive
{
    // A small window listing what's left on the song. Items tick themselves as tracks get audio;
    // click to tick or untick by hand, right-click to let KORD decide again or to hide an item.
    class SongChecklistPanel : public juce::Component, private juce::Timer
    {
    public:
        explicit SongChecklistPanel (AppContext& c) : ctx (c)
        {
            add.setTextToShowWhenEmpty ("Add an item (e.g. \"redo hook ad-libs\") and press Enter", theme::dim);
            add.setFont (theme::ui (13.0f));
            add.onReturnKey = [this]
            {
                ctx.session.addCheckItem (add.getText());
                add.clear();
                refresh();
            };
            addAndMakeVisible (add);
            refresh();
            startTimerHz (1);
            setSize (360, 420);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (theme::bg);
            int done = 0;
            for (auto& i : items) done += i.done ? 1 : 0;

            g.setColour (theme::text);
            g.setFont (theme::ui (15.0f, true));
            g.drawText ("Song checklist", 16, 10, getWidth() - 32, 20, juce::Justification::centredLeft);
            g.setColour (theme::dim);
            g.setFont (theme::ui (12.0f));
            g.drawText (juce::String (done) + " of " + juce::String ((int) items.size()) + " done", 16, 10, getWidth() - 32, 20, juce::Justification::centredRight);

            auto bar = juce::Rectangle<float> (16.0f, 36.0f, (float) getWidth() - 32.0f, 5.0f);
            g.setColour (theme::panel.brighter (0.08f));
            g.fillRoundedRectangle (bar, 2.5f);
            g.setColour (theme::good);
            if (! items.empty())
                g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * (float) done / (float) items.size()), 2.5f);

            for (size_t i = 0; i < items.size(); ++i)
            {
                auto r = rowBounds ((int) i);
                auto& it = items[i];
                if ((int) i == hover)
                {
                    g.setColour (theme::panel.brighter (0.05f));
                    g.fillRoundedRectangle (r.toFloat(), 4.0f);
                }
                auto box = juce::Rectangle<float> ((float) r.getX() + 8.0f, (float) r.getCentreY() - 8.0f, 16.0f, 16.0f);
                g.setColour (it.done ? theme::good : theme::line.brighter (0.3f));
                if (it.done) g.fillRoundedRectangle (box, 3.0f);
                else         g.drawRoundedRectangle (box, 3.0f, 1.5f);
                if (it.done)
                {
                    juce::Path tick;
                    tick.startNewSubPath (box.getX() + 4.0f, box.getCentreY());
                    tick.lineTo (box.getX() + 7.0f, box.getBottom() - 4.0f);
                    tick.lineTo (box.getRight() - 3.5f, box.getY() + 4.0f);
                    g.setColour (theme::bg);
                    g.strokePath (tick, juce::PathStrokeType (2.0f));
                }
                g.setColour (it.done ? theme::dim : theme::text);
                g.setFont (theme::ui (13.0f, ! it.done));
                g.drawText (it.text, r.withTrimmedLeft (34).withTrimmedRight (60), juce::Justification::centredLeft, true);
                g.setColour (theme::dim.withAlpha (0.8f));
                g.setFont (theme::ui (10.0f));
                g.drawText (it.automatic ? (it.overridden ? "by hand" : "auto") : "yours", r.withTrimmedRight (8), juce::Justification::centredRight);
            }
        }

        void resized() override
        {
            add.setBounds (getLocalBounds().removeFromBottom (44).reduced (12, 8));
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            auto h = rowAt (e.y);
            if (h != hover) { hover = h; repaint(); }
        }

        void mouseExit (const juce::MouseEvent&) override { hover = -1; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            auto i = rowAt (e.y);
            if (i < 0) return;
            auto it = items[(size_t) i];
            if (e.mods.isPopupMenu())
            {
                juce::PopupMenu m;
                m.addItem (1, it.done ? "Not done yet" : "Done");
                if (it.automatic) m.addItem (2, "Let KORD tick it (from what's in the session)", it.overridden);
                m.addItem (3, it.automatic ? "Hide this item" : "Remove this item");
                if (it.automatic) m.addItem (4, "Show hidden items again");
                m.showMenuAsync (juce::PopupMenu::Options(), [this, it] (int r)
                {
                    if (r == 1) ctx.session.setCheckState (it.key, it.done ? 0 : 1);
                    if (r == 2) ctx.session.setCheckState (it.key, -1);
                    if (r == 3) ctx.session.removeCheckItem (it.key);
                    if (r == 4)
                        for (auto key : { "beat", "vocals", "adlibs", "doubles", "mix", "master" })
                            ctx.session.setCheckState (key, -1);
                    refresh();
                });
                return;
            }
            ctx.session.setCheckState (it.key, it.done ? 0 : 1);
            refresh();
        }

    private:
        AppContext& ctx;
        std::vector<SessionController::CheckItem> items;
        juce::TextEditor add;
        int hover = -1;

        juce::Rectangle<int> rowBounds (int i) const { return { 8, 50 + i * 30, getWidth() - 16, 28 }; }
        int rowAt (int y) const
        {
            for (int i = 0; i < (int) items.size(); ++i)
                if (y >= rowBounds (i).getY() && y < rowBounds (i).getBottom()) return i;
            return -1;
        }

        void refresh()
        {
            auto now = ctx.session.checklist();
            bool same = now.size() == items.size();
            for (size_t i = 0; same && i < now.size(); ++i)
                same = now[i].key == items[i].key && now[i].done == items[i].done && now[i].text == items[i].text && now[i].overridden == items[i].overridden;
            if (! same) { items = std::move (now); repaint(); }
        }

        void timerCallback() override { refresh(); }
    };

    inline void showSongChecklist (AppContext& ctx, std::unique_ptr<juce::DocumentWindow>& holder)
    {
        struct Window : public FittedWindow
        {
            explicit Window (AppContext& c) : FittedWindow ("Song checklist", theme::bg, DocumentWindow::closeButton)
            {
                setUsingNativeTitleBar (true);
                setContentOwned (new SongChecklistPanel (c), true);
                setResizable (true, false);
                fitToScreen ({ 380, 460 }, { 380, 460 });
            }
            void closeButtonPressed() override { setVisible (false); }
        };
        if (holder == nullptr) holder = std::make_unique<Window> (ctx);
        holder->setVisible (true);
        holder->toFront (true);
    }
}
