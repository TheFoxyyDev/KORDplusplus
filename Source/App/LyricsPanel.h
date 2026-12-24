#pragma once

#include "Views.h"

namespace mixchive
{
    // Lyrics next to the playlist. Write: paste or type the song. Sing: the line being sung is big,
    // the next one is right under it, and the list follows playback. Pin lines to the song by
    // tapping T on each line as it starts (or right-click a line), so you always see what comes next.
    class LyricsPanel : public juce::Component, private juce::ChangeListener, private juce::Timer
    {
    public:
        explicit LyricsPanel (AppContext&);
        ~LyricsPanel() override;

        void tap();                       // pin the next line at the playhead
        void setSingMode (bool);
        void previewCaret (int index);    // diagnostics: put the cursor there and refresh at once
        bool isSingMode() const           { return singMode; }

        void paint (juce::Graphics&) override;
        void resized() override;

        std::function<void()> onClose;
        static constexpr int width = 320;

    private:
        class LineList;
        class RhymeBlock;
        class Overlay;
        void changeListenerCallback (juce::ChangeBroadcaster*) override;
        void timerCallback() override;
        void commitText();
        void updateRhymeTarget();
        void insertWord (const juce::String&);

        AppContext& ctx;
        bool singMode = false;
        juce::TextEditor editor;
        std::unique_ptr<LineList> list;
        std::unique_ptr<RhymeBlock> rhymes;
        std::unique_ptr<Overlay> overlay;
        juce::ToggleButton rhymesToggle { "Rhymes" };
        bool rhymesOn = true;
        int lastCaret = -1, lastTextHash = 0, lastScrollY = 0;
        juce::Viewport viewport;
        juce::TextButton writeButton { "Write" }, singButton { "Sing" }, tapButton { "Tap  (T)" }, clearButton { "Clear pins" }, closeButton { "x" };
        juce::Label hint;
        bool textDirty = false;
        int lastLine = -2;
    };
}
