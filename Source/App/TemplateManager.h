#pragma once

#include "Common.h"

namespace mixchive
{
    // Session > Templates...: recording, mixing and mastering templates in one window. Start a song from
    // one, edit it (it opens like a session; Save writes the template back), save the open session as a
    // template, and rename, duplicate, move, delete or set the default.
    class TemplateManager : public juce::Component
    {
    public:
        struct Callbacks
        {
            std::function<void (int kind, const juce::File&)> use;     // File() = that kind's built-in
            std::function<void (int kind, const juce::File&)> edit;    // File() = customize the built-in
            std::function<void (int kind)> saveCurrent;                // the open session as a template of this kind
            std::function<void (const juce::String&)> message;
            std::function<void()> close;
        };

        TemplateManager (Callbacks, int startKind = 0);
        ~TemplateManager() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent& e) override
        {
            setMouseCursor (starArea.contains (e.getPosition()) ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        }
        bool keyPressed (const juce::KeyPress&) override;

        // For the window preview: pick a kind and an entry without clicking.
        void select (int kind, int index);

    private:
        class KindTab;
        class Row;
        struct Entry { juce::File file; bool builtIn = false; };

        Callbacks callbacks;
        int kind = 0, selected = 0;
        std::vector<Entry> entries;
        juce::OwnedArray<KindTab> tabs;
        juce::OwnedArray<Row> rows;
        juce::Component rowHolder;
        juce::Viewport rowView;
        juce::Rectangle<int> panel, detail;

        // What the selected template holds (parsed from its file once per selection)
        struct Summary { juce::StringArray tracks, buses, returns, master; juce::Array<juce::Colour> trackColours; int plugins = 0; };
        Summary summary;

        juce::TextButton useButton { "New session from this" }, editButton { "Edit template" },
                         renameButton { "Rename..." }, duplicateButton { "Duplicate" }, moveButton { "Move to..." },
                         defaultButton { "Set as default" }, deleteButton { "Delete" }, revealButton { "Show in Finder" },
                         saveCurrentButton, closeButton { "Close" };

        void refresh (bool keepSelection = true);
        void selectEntry (int index);
        void updateButtons();
        bool isDefault (const Entry&) const;
        juce::String titleOf (const Entry&) const;
        juce::String detailOf (const Entry&) const;
        void rename();
        void duplicate();
        void moveTo();
        void remove();
        void toggleFavourite (int index);
        juce::Rectangle<int> starArea;   // the favourite star beside the selected template's name
    };
}
