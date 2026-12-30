#pragma once
#include <climits>
#include <map>

#include "Views.h"
#include "SaveQuestion.h"
#include "KordLogo.h"

namespace mixchive
{
    juce::PropertiesFile::Options settingsOptions();   // Mixchive's Settings.xml
    // Transport button drawn as an icon, like a console's transport section.
    class IconButton : public juce::Button
    {
    public:
        enum class Icon { toStart, play, stop, record, loop, metronome };
        IconButton (Icon i, const juce::String& tip) : juce::Button (tip), icon (i) { setTooltip (tip); }
        void paintButton (juce::Graphics&, bool over, bool down) override;
        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu() && onRightClick) onRightClick();
            else juce::Button::mouseDown (e);
        }
        std::function<void()> onRightClick;
        juce::Colour onColour;

    private:
        Icon icon;
    };

    // Toolbar button: icon over a short label. Right-click for the toolbar menu (show, hide, move);
    // drag sideways to reorder.
    class ToolbarTab : public juce::Button
    {
    public:
        enum class Icon { edit, mix, pianoRoll, master, plugins, diagnostics, audio, themes, save, bounce, help };
        ToolbarTab (Icon i, const juce::String& label, const juce::String& tip, bool big)
            : juce::Button (label), icon (i), large (big) { setTooltip (tip); }
        void paintButton (juce::Graphics&, bool over, bool down) override;
        void setAlert (bool);   // red dot (e.g. the master clipped)
        void setLarge (bool b)  { if (large != b) { large = b; repaint(); } }
        bool isLarge() const    { return large; }

        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        std::function<void()> onRightClick;
        std::function<void (const juce::MouseEvent&, bool finished)> onReorderDrag;
        juce::String id;

    private:
        Icon icon;
        bool large;
        bool alert = false;
        bool reordering = false;
    };

    // The session's name in the toolbar, with whether it's saved. Click for the session menu.
    class SessionButton : public juce::Button
    {
    public:
        SessionButton() : juce::Button ("Session") {}
        void paintButton (juce::Graphics&, bool over, bool down) override;
        void setState (const juce::String& name, const juce::String& detail, bool unsaved);

    private:
        juce::String name, detail;
        bool unsaved = false;
    };

    class MainComponent : public juce::Component,
                          public juce::DragAndDropContainer,   // plugin drag between insert slots
                          private juce::ChangeListener,
                          private juce::Timer
    {
    public:
        // Toolbar sections side by side: pushes them apart so none overlap (the pinned one stays put).
        struct PlacedSection { juce::String id; int x, w; };
        static void resolveOverlaps (std::vector<PlacedSection>&, int minX, int maxX, int gap, const juce::String& pinned);

        // Diagnostics (--window-preview): draws the window with these sections in the playlist bar to a
        // PNG, using a copy of your settings (nothing of yours is changed) and no audio device.
        static juce::StringArray tourProblems (te::Engine&, PluginCatalog&);   // walks the tour in many window sizes (for the tests)
        static void writeWindowPreview (te::Engine&, PluginCatalog&, const juce::File& png, const juce::StringArray& docked, int width);

        MainComponent (te::Engine&, PluginCatalog&);
        ~MainComponent() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        bool keyPressed (const juce::KeyPress&) override;

        void confirmQuit (std::function<void()> quitNow);   // asks to save first if needed

        // A session opened from outside (double-click in Finder, "open -a KORD"). Before KORD has
        // finished starting it waits, and opens instead of the start screen.
        void openDocument (const juce::File&);

        enum Page { editPage, mixPage, pianoRollPage, masterPage, pluginsPage, diagnosticsPage, audioPage, themesPage };

    private:
        void changeListenerCallback (juce::ChangeBroadcaster*) override;
        void timerCallback() override;
        void startup();
        void startBackgroundScan();
        void openLastSessionOrRecover();
        void openWithRecovery (const juce::File&, bool askFirst = true);   // asks to recover a newer autosave first

        // Crash recovery (like "restore last backup"): while KORD runs, a small file says which session is
        // open. Still there at the next launch means KORD didn't close normally: offer to restore that work.
        void offerCrashRestore (const juce::String& sessionPath, bool wasUntitled, std::function<void()> otherwise);
        void updateRunningMarker();
        void restoreLastBackup();   // Session > Restore last backup: the newest autosave or backup of this session
        bool ownsRunningMarker = false;
        bool startupDone = false;
        juce::File pendingDocument;
        juce::String runningMarkerText;
        void showStartScreen();
        void closeStartScreen();
        void addRecent (const juce::File&);
        std::unique_ptr<class StartScreen> startScreen;
        // Session > Templates...: recording, mixing and mastering templates (kind -1 = the one in use)
        void showTemplateManager (int kind = -1);
        void closeTemplateManager();
        void promptSaveAsTemplate (int kind);
        void saveOpenSongFirst();
        std::unique_ptr<class TemplateManager> templateManager;
        std::unique_ptr<class SpecialToolsMenu> specialMenu;
        void openFile();
        void saveFile (bool forceChooser, std::function<void()> whenSaved = {});
        std::unique_ptr<SaveQuestion> saveQuestion;
        void showSpecialMenu();
        void showSwitchedOff();
        void showSessionMenu();
        void showMessage (const juce::String&);
        void updateTitle();
        void useTheme (const juce::String& name);
        void refreshLook();
        void showPage (int page);
        std::unique_ptr<juce::Component> createPage (int page);

        te::Engine& engine;
        PluginCatalog& catalog;
        SessionController session;
        ScanCoordinator scanner;
        AcceptanceRunner acceptance;
        AppContext ctx;

        juce::PropertiesFile settings;
        juce::String themeName { "Midnight" };
        bool lookRefreshPending = false;

        juce::Label deviceLabel, messageLabel, positionLabel, timeLabel, bpmLabel, keyLabel;
        juce::AudioIODevice* lastDevice = nullptr;
        int lastXRuns = 0, dropoutsSinceReset = 0;
        juce::uint32 lastDropoutTime = 0, lastDropoutWarning = 0;
        bool warnedLowRate = false;
        int lastMasterClips = 0;
        juce::uint32 lastClipWarning = 0;
        void showKeyMenu();
        IconButton toStartButton { IconButton::Icon::toStart, "Return to zero (Return)" },
                   playButton    { IconButton::Icon::play,    "Play / Stop (Space)" },
                   stopButton    { IconButton::Icon::stop,    "Stop" },
                   recordButton  { IconButton::Icon::record,  "Record (arrives in Phase 2)" },
                   loopButton    { IconButton::Icon::loop,    "Loop playback (L). Shift-drag the ruler to set the loop." };

        IconButton metronomeButton { IconButton::Icon::metronome, "Metronome on/off. Right-click: hear it while playing too, or only while recording." };
        void showMetronomeMenu();
        void renameSession();

        ToolbarTab editTab      { ToolbarTab::Icon::edit,      "EDIT",   "Playlist with track inserts (Cmd+1)", true },
                   mixTab       { ToolbarTab::Icon::mix,       "MIX",    "Mixer: every track and bus (Cmd+2, or Cmd+= to toggle)", true },
                   pianoRollTab { ToolbarTab::Icon::pianoRoll, "PIANO",  "Piano Roll MIDI editor (Cmd+3)", true },
                   masterTab    { ToolbarTab::Icon::master,    "MASTER", "Master chain (Cmd+4)", true },
                   pluginsTab     { ToolbarTab::Icon::plugins,     "Plugins",     "Plugin browser, scanning and blacklist", false },
                   diagnosticsTab { ToolbarTab::Icon::diagnostics, "Tests",       "Plugin acceptance tests and save & recall check", false },
                   audioTab       { ToolbarTab::Icon::audio,       "Audio",       "Audio Preferences: devices, buffer, CPU and crackle fixes (Cmd+,)", false },
                   themesTab      { ToolbarTab::Icon::themes,      "Themes",      "Change or design the look", false },
                   saveTab        { ToolbarTab::Icon::save,        "Save",        "Save the session (Cmd+S). The first save gives it its own project folder.", false },
                   bounceTab      { ToolbarTab::Icon::bounce,      "Bounce",      "Bounce the mix and/or stems (Cmd+B)", false },
                   helpTab        { ToolbarTab::Icon::help,        "Keys",        "Keyboard shortcuts (?)", false };

        // Customizable toolbar: which tabs show in the left (VIEWS) and right (TOOLS) groups, in order.
        juce::StringArray viewTabs, toolTabs;
        ToolbarTab* tabById (const juce::String&);
        juce::Array<ToolbarTab*> allTabs();
        void loadToolbar();
        void saveToolbar();
        void showToolbarMenu (bool rightGroup);
        void reorderDrag (ToolbarTab&, const juce::MouseEvent&, bool finished);
        bool suppressTabClick = false;
        struct Well { juce::Rectangle<int> area; juce::String caption, id; bool painted = true; };
        juce::Array<Well> wells;

        // Toolbar placement: section order ("|" splits left side from right side), hidden
        // sections, and whether the bar sits at the top or bottom of the window.
        juce::StringArray sectionOrder, hiddenSections;
        bool toolbarAtBottom = false;
        juce::Rectangle<int> toolbarBounds() const;
        juce::String draggingSection;
        int sectionDropIndex = -1;

        // Free placement: each section's spot (0..1 across the free width), set by dragging it.
        std::map<juce::String, double> sectionPos;
        juce::Array<Well> placedSections;
        juce::Rectangle<int> toolbarRow, counterArea;
        int counterDividerX = 0, dragX = INT_MIN, dragGrab = 0, snapGuideX = -1;
        bool sectionMoved = false;
        int snapSectionX (const juce::String& id, int x, int w);
        void saveSectionPositions();

        // Sections placed in the playlist bar (between S M L and Perception) instead of the toolbar.
        juce::StringArray dockedSections;
        juce::StringArray autoDocked;      // there only because the window is too narrow (never saved)
        juce::Rectangle<int> dockDrop;     // the free part of the playlist bar, in this component
        bool overDock = false;             // a dragged section is over it
        juce::String lastLeftOut;          // sections that didn't fit (said once)
        juce::Array<juce::Component*> componentsOf (const juce::String& sectionId);
        void setDocked (const juce::String& id, bool docked);
        void showDockMenu (const juce::String& id);

        // Tap tempo
        juce::TextButton tapButton { "TAP" };
        std::unique_ptr<juce::Component> masterScope;
        std::unique_ptr<juce::Component> vocalMeter;
        std::unique_ptr<class EarBreak> earBreak;
        std::unique_ptr<juce::DocumentWindow> listenWindow, boothWindow;
        std::unique_ptr<juce::DocumentWindow> checklistWindow;   // Song checklist (Cmd+Shift+K)
        juce::Array<double> tapTimes;
        void tapTempo();
        void moveSection (const juce::String& id, int newIndex);
        static juce::String sectionCaption (const juce::String& id);

        SessionButton sessionButton;
        juce::TextButton importStemsButton { "Import stems" };

        // The KORD wordmark: click it for the start screen (new session, templates, recent)
        struct LogoButton : public juce::Button
        {
            LogoButton() : juce::Button ("KORD")
            {
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
                setTooltip ("New session, templates and recent sessions");
            }
            void paintButton (juce::Graphics& g, bool over, bool down) override
            {
                auto r = getLocalBounds().toFloat();
                if (over || down)
                {
                    g.setColour (theme::raised.brighter (down ? 0.14f : 0.06f));
                    g.fillRoundedRectangle (r, 8.0f);
                    g.setColour (theme::line.brighter (0.2f));
                    g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, 1.0f);
                }
                // The chrome KORD logo; it brightens a little on hover.
                auto logo = kordWordmark();
                auto area = r.reduced (8.0f, 0.0f).withSizeKeepingCentre (r.getWidth() - 16.0f, juce::jmin (18.0f, r.getHeight() - 8.0f));
                if (logo.isValid())
                {
                    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
                    g.drawImage (logo, area, juce::RectanglePlacement::xLeft | juce::RectanglePlacement::yMid | juce::RectanglePlacement::onlyReduceInSize);
                    if (over)
                    {
                        g.setColour (juce::Colours::white.withAlpha (down ? 0.25f : 0.15f));
                        g.drawImage (logo, area, juce::RectanglePlacement::xLeft | juce::RectanglePlacement::yMid | juce::RectanglePlacement::onlyReduceInSize, true);
                    }
                }
                else
                {
                    g.setColour (theme::text);
                    g.setFont (theme::ui (15.0f, true));
                    g.drawText ("KORD", area, juce::Justification::centredLeft);
                }
            }
        } logoButton;
        std::unique_ptr<juce::DocumentWindow> stemImportWindow;
        void openRecent (const juce::File&);
        juce::TextButton recordOptionsButton, trackingButton { "TRACKING" };
        bool counterShowsTime = true;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void bounce();
        void showShortcuts (int tab = 0);   // the KORD Guide: 0 shortcuts, 1 features
        void startTour();
        std::unique_ptr<juce::DocumentWindow> guideWindow;
        std::unique_ptr<juce::Component> tourOverlay;
        double bpmDragStart = 0;
        bool bpmDragging = false;
        void showRecordOptions();
        void saveRecordOptions();
        void loadRecordOptions();
        void toggleRecord();
        void captureNow();   // pre-record buffer -> clip (Cmd+Shift+R)
        static constexpr int toolbarHeight = 70;
        juce::Array<int> dividers;
        int currentPage = editPage;
        te::EditItemID activeMidiClipId;
        std::unique_ptr<juce::Component> page;
        std::unique_ptr<ThemeView> themeView;
        std::unique_ptr<juce::FileChooser> chooser;
        std::unique_ptr<class AudioPreferencesWindow> audioPreferences;
        void showAudioPreferences (int section = -1);
        juce::TooltipWindow tooltips { this, 600 };
    };
}
