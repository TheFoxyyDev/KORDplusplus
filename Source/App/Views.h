#pragma once

#include "SessionController.h"
#include "ScanCoordinator.h"
#include "AcceptanceRunner.h"
#include "Theme.h"

namespace mixchive
{
    // Everything the screens need, owned by MainComponent.
    struct AppContext
    {
        te::Engine& engine;
        PluginCatalog& catalog;
        SessionController& session;
        ScanCoordinator& scanner;
        AcceptanceRunner& acceptance;
        std::function<void (const juce::String&)> showMessage;   // status line at the bottom
        std::function<void (int tabIndex)> showTab;
        std::function<void (const juce::String& themeName)> useTheme;   // switch + remember
        std::function<void()> themeEdited;                               // live preview of edits
        std::function<juce::String()> currentThemeName;
        std::function<void()> openSpecialTools;                          // the Special tools screen
        std::function<void (te::MidiClip*)> openPianoRoll;               // switch to the Piano Roll on this clip
    };

    // Asks, then deletes the project's Trash folder (deleted takes) for good.
    void confirmEmptyTrash (AppContext&);

    // The Bounce window (BounceWindow.cpp)
    std::unique_ptr<juce::Component> makeBouncePanel (SessionController&, juce::PropertiesFile&, std::function<void (const juce::String&)> showMessage);

    // The Import stems window (StemImportWindow.cpp): files, roles, checkup, options, import.
    void showStemImport (AppContext&, std::unique_ptr<juce::DocumentWindow>& holder);
    void writeStemImportPreview (AppContext&, const juce::File& png, const juce::File& stemsFolder);   // diagnostics

    //==========================================================================
    // EDIT window (Pro Tools Edit + FL playlist): track headers with inserts on the
    // left, the playlist on the right, and an optional mixer docked at the bottom.
    class EditView : public juce::Component,
                     private juce::ChangeListener,
                     private juce::ScrollBar::Listener,
                     private juce::Timer
    {
    public:
        explicit EditView (AppContext&);
        ~EditView() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void toggleMixerDock();
        void toggleLyrics();
        bool tapLyrics();                  // T: pin the next lyric line (only while lyrics are open)
        void setTool (bool cut);
        bool playlistKey (const juce::KeyPress&);   // clip shortcuts when the keyboard focus is elsewhere (say, on a toolbar button)
        void automateLastTweaked (bool withPreset);   // Cmd+Shift+A: lane (+ preset) for the last knob you moved

        // Toolbar sections can sit in this bar, between S M L and Perception. The main window places
        // them; this view makes room (a taller bar), draws their frames and offers to move them back.
        void setDockLayout (int barHeight, const juce::Array<juce::Rectangle<int>>& frames, const juce::StringArray& ids, bool highlight);
        juce::Rectangle<int> spareBarArea() const   { return spareBar; }
        int barHeight() const                       { return barH; }
        std::function<void (const juce::String& id)> onDockMenu;

        class Timeline;

    private:
        class Ruler;
        class SectionStrip;
        class Rows;
        class TrackHeader;

        void changeListenerCallback (juce::ChangeBroadcaster*) override;
        void scrollBarMoved (juce::ScrollBar*, double newRangeStart) override;
        void timerCallback() override;
        void rebuild();
        void updateScrollBar();
        void showAddMenu();

        AppContext& ctx;
        std::unique_ptr<Timeline> timeline;
        std::unique_ptr<Ruler> ruler;
        std::unique_ptr<SectionStrip> sections;
        std::unique_ptr<Rows> rows;
        juce::Viewport viewport;
        juce::ScrollBar hScroll { false };
        juce::TextButton addButton { "+ Track" }, zoomIn { "+" }, zoomOut { "-" }, mixerButton { "Mixer" },
                         fitButton { "Fit" }, historyButton { "History" }, heightS { "S" }, heightM { "M" }, heightL { "L" },
                         pointerButton { "Pointer" }, cutButton { "Cut" };
        juce::ToggleButton snapButton { "Snap to grid" };
        void setTrackHeight (int);
        void zoomToFit();
        void showHistory();
        int recordingRepaintCounter = 0;
        int liveLanes = 0;   // take lanes shown while loop recording
        bool wasRecording = false;
        std::unique_ptr<juce::Component> mixDock;
        std::unique_ptr<class LyricsPanel> lyrics;
        juce::TextButton lyricsButton { "Lyrics" }, automateButton { "Automate" }, perceptionButton { "Perception" }, specialButton { "Special" }, reelButton { "Capture" };
        void showAutomateMenu();
        static bool lyricsOpen;            // stays open when you switch pages
        int barH = 35;
        juce::Rectangle<int> spareBar;
        juce::Array<juce::Rectangle<int>> dockFrames;
        juce::StringArray dockIds;
        bool dockHighlight = false;
    };

    //==========================================================================
    // MIX window: every track and bus as a console strip, master on the right.
    class MixView : public juce::Component
    {
    public:
        explicit MixView (AppContext&);
        ~MixView() override;
        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        AppContext& ctx;
        std::unique_ptr<juce::Component> panel;
        juce::TextButton addButton { "+ Track" }, addBusButton { "+ Bus" };
    };

    //==========================================================================
    // MASTER window: the master insert chain, loudness metering, clip guard, reference A/B,
    // export checks and the master strip.
    class MasterView : public juce::Component, private juce::ChangeListener
    {
    public:
        explicit MasterView (AppContext&);
        ~MasterView() override;
        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        class ChainRow;
        void changeListenerCallback (juce::ChangeBroadcaster*) override;
        void rebuild();

        AppContext& ctx;
        juce::OwnedArray<juce::Component> chainRows;
        std::unique_ptr<juce::Component> masterStrip;
        juce::TextButton addButton { "+ Add plugin to master" }, godParticleButton { "Add The God Particle" };
        juce::Label chainTitle, latencyLabel;
        std::unique_ptr<juce::Component> meters;
    };

    //==========================================================================
    class ThemeView : public juce::Component, private juce::ListBoxModel
    {
    public:
        explicit ThemeView (AppContext&);
        ~ThemeView() override;
        void paint (juce::Graphics&) override;
        void resized() override;

        static std::vector<theme::Theme> allThemes();          // built-in + yours
        static juce::File themesFolder();
        static bool saveCustom (const theme::Theme&);
        static void deleteCustom (const juce::String& name);

    private:
        class Swatch;
        int getNumRows() override;
        void paintListBoxItem (int, juce::Graphics&, int, int, bool) override;
        void selectedRowsChanged (int) override;
        void listBoxItemDoubleClicked (int, const juce::MouseEvent&) override;

        void reload (const juce::String& selectName);
        void showEditorFor (int index);
        void colourChanged (const juce::String& key, juce::Colour);
        void duplicateSelected();
        void deleteSelected();
        theme::Theme* selectedTheme();

        AppContext& ctx;
        std::vector<theme::Theme> themes;
        juce::ListBox list;
        juce::TextButton useButton { "Use this theme" }, duplicateButton { "Duplicate" },
                         newButton { "New theme" }, deleteButton { "Delete" };
        juce::Label nameEditor, hint;
        juce::OwnedArray<Swatch> swatches;
        std::unique_ptr<juce::Component> preview;
    };

    //==========================================================================
    class PluginBrowserView : public juce::Component,
                              private juce::TableListBoxModel,
                              private juce::ChangeListener
    {
    public:
        explicit PluginBrowserView (AppContext&);
        ~PluginBrowserView() override;

        void resized() override;
        void paint (juce::Graphics&) override;
        void startScan (bool everything);
        void scanProgress (const juce::String& message, int done, int total);
        void scanFinished (int numProblems);

    private:
        struct Row
        {
            enum Kind { header, plugin, problem } kind;
            juce::String title;
            juce::PluginDescription desc;
            PluginCatalog::FileEntry entry;
            int count = 0;
        };

        void changeListenerCallback (juce::ChangeBroadcaster*) override;
        void rebuild();
        void updateButtons();

        int getNumRows() override;
        void paintRowBackground (juce::Graphics&, int, int, int, bool) override;
        void paintCell (juce::Graphics&, int row, int col, int w, int h, bool) override;
        void selectedRowsChanged (int) override;
        void cellDoubleClicked (int row, int col, const juce::MouseEvent&) override;
        juce::String getCellTooltip (int row, int col) override;

        void addSelectedTo (SessionController::Target);
        void rescanSelected();
        void toggleBlockSelected();

        AppContext& ctx;
        juce::TextEditor search;
        juce::ToggleButton effectsOnly { "Effects only" }, problemsOnly { "Problems only" };
        juce::TextButton scanButton { "Scan new & changed" }, rescanAllButton { "Rescan everything" },
                         rescanButton { "Rescan this plugin" }, blockButton { "Block" },
                         addTrackButton { "Add to track" }, addMasterButton { "Add to master" };
        juce::Label wavesLabel, progressLabel;
        double progress = 0.0;
        juce::ProgressBar progressBar { progress };
        juce::TableListBox table;
        std::vector<Row> rows;
    };

    //==========================================================================
    class AcceptanceView : public juce::Component,
                           private juce::TableListBoxModel,
                           private juce::ChangeListener
    {
    public:
        explicit AcceptanceView (AppContext&);
        ~AcceptanceView() override;

        void resized() override;
        void paint (juce::Graphics&) override;

        struct MustHave { juce::String label, vendor, name; bool master; };
        static const std::vector<MustHave>& mustHaves();

    private:
        struct Row
        {
            juce::String label;
            std::optional<juce::PluginDescription> desc;
            bool mustHave = false, master = false;
        };

        void changeListenerCallback (juce::ChangeBroadcaster*) override;
        void rebuild();
        void run (juce::Array<juce::PluginDescription>);
        void trySelectedInSession();
        juce::Array<juce::PluginDescription> wavesPlugins() const;

        int getNumRows() override;
        void paintRowBackground (juce::Graphics&, int, int, int, bool) override;
        void paintCell (juce::Graphics&, int row, int col, int w, int h, bool) override;
        juce::String getCellTooltip (int row, int col) override;
        void cellDoubleClicked (int, int, const juce::MouseEvent&) override { trySelectedInSession(); }

        AppContext& ctx;
        juce::Label intro, summary, progressLabel;
        juce::TextButton mustButton { "Test must-have plugins" }, wavesButton { "Test all Waves" },
                         allButton { "Test every effect" }, cancelButton { "Stop" },
                         tryButton { "Open in session" }, recallButton { "Check session save & recall" };
        double progress = 0.0;
        juce::ProgressBar progressBar { progress };
        juce::TableListBox table;
        std::vector<Row> rows;
        juce::Array<juce::PluginDescription> lastRun;
    };

}
