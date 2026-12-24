#pragma once

#include "Views.h"
#include "SpecialToolsDsp.h"

namespace mixchive
{
    // Special tools: vocal effects made from a clip, seen as a waveform, then placed or dragged into the playlist.
    // The sound is in SpecialToolsDsp; this is the screen with all tools, and the window each one opens.
    void showSpecialTool (AppContext&, SpecialTool);
    void closeSpecialTools();
    juce::Image renderSpecialToolPreview (AppContext&, SpecialTool, const juce::AudioBuffer<float>& vocal, double sr);   // diagnostics image

    // The Special tools screen, over the window like Session templates: a card per tool. Click one to open it;
    // Esc, Close or a click outside goes back.
    class SpecialToolsMenu final : public juce::Component
    {
    public:
        SpecialToolsMenu (juce::String selectedClipName, std::function<void (SpecialTool)> open, std::function<void()> close);
        ~SpecialToolsMenu() override;
        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseUp (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        class Card;
        juce::OwnedArray<Card> cards;
        juce::String clipName;
        std::function<void()> onClose;
        juce::TextButton closeButton { "Close" };
        juce::Rectangle<int> panel;
    };
}
