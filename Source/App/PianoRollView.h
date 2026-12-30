#pragma once

#include "Views.h"

namespace mixchive
{
    // FL Studio-style Piano Roll view for editing te::MidiClip notes.
    // Includes FL's mouse tools (Draw, Paint, Delete, Mute, Slice, Select, Zoom, Scrub),
    // chord Stamp selector, and FL's Tools transforms (Quantize, Legato, Articulate,
    // Strum, Flam, Arpeggiate, Chop, Flip, Humanize, Snap to Key).
    class PianoRollView : public juce::Component,
                          private juce::ChangeListener,
                          private juce::ScrollBar::Listener,
                          private juce::Timer
    {
    public:
        enum class Tool { draw, paint, erase, mute, slice, select, zoom, scrub };
        enum class ArpMode { up, down, upDown };

        explicit PianoRollView (AppContext&, te::MidiClip* initialClip = nullptr);
        ~PianoRollView() override;

        void setClip (te::MidiClip*);
        te::MidiClip* getClip() const;

        void setTool (Tool);
        Tool getTool() const noexcept { return activeTool; }

        void paint (juce::Graphics&) override;
        void resized() override;
        bool pianoKey (const juce::KeyPress&);

        // FL Piano Roll tools & transforms (operate on selected notes, or all notes if none selected)
        void quantizeNotes();
        void quickLegato();
        void articulateNotes (double lengthFactor, bool scalePositions = false);
        void strumNotes (double offsetPerNoteBeats = 0.0625, bool downStrum = false, float velRamp = 0.08f);
        void flamNotes (double graceBeats = 0.125, float velScale = 0.65f);
        void arpeggiateNotes (ArpMode mode = ArpMode::up, double stepBeats = 0.25);
        void chopNotes (double stepBeats = 0.25);
        void flipNotes (bool horizontal, bool vertical);
        void humanizeNotes (int maxVelDelta = 10, double maxBeatDelta = 0.03);
        void snapNotesToScale();
        void sliceNotesAt (double cutBeat, int minPitchRow = minPitch, int maxPitchRow = maxPitch);
        void transposeSelected (int semitones);
        void fitViewToNotes();

    private:
        class Ruler;
        class Keyboard;
        class Grid;
        class VelocityLane;
        class ToolIconButton;

        void changeListenerCallback (juce::ChangeBroadcaster*) override;
        void scrollBarMoved (juce::ScrollBar*, double newRangeStart) override;
        void timerCallback() override;

        void refreshClipList();
        void ensureValidClip();
        void updateScrollBars();
        void updateToolButtons();
        void createNewClip();
        void showToolsMenu();
        void openTrackSynth();
        void showSynthMenu();
        void refreshSynthButton();

        double snapBeats() const;
        double snappedBeat (double beat, bool bypassSnap) const;
        bool isNoteInScale (int midiNote) const;
        bool isScaleRoot (int midiNote) const;
        int nearestScalePitch (int midiNote) const;
        juce::Array<int> stampIntervals() const;
        juce::Array<te::MidiNote*> targetNotes (te::MidiClip&) const;

        void auditionNoteOn (int midiNote, float velocity = 0.8f);
        void auditionNoteOff (int midiNote);
        void auditionAllOff();

        // Coordinate conversion (beats are relative to clip start)
        float beatToX (double beat) const;
        double xToBeat (float x) const;
        float pitchToY (int pitch) const;
        int yToPitch (float y) const;
        double clipLengthBeats() const;
        double clipStartBeatInEdit() const;
        void ensureClipCoversBeat (double endBeat);

        // Selection & clipboard (store note ValueTrees so undo/redo stays safe)
        bool isNoteSelected (const te::MidiNote*) const;
        void selectOnly (te::MidiNote*);
        void toggleSelect (te::MidiNote*);
        void clearSelection();
        void selectAll();
        void deleteSelected();
        void copySelected();
        void pasteNotes();
        void duplicateSelected();

        AppContext& ctx;
        te::EditItemID clipId;
        juce::Array<te::EditItemID> listedClipIds;

        // View transform
        static constexpr int minPitch = 12;     // C0
        static constexpr int maxPitch = 108;    // C8
        static constexpr int numPitches = maxPitch - minPitch + 1;
        static constexpr int topBarHeight = 36;
        static constexpr int toolBarHeight = 38;
        static constexpr int barHeight = topBarHeight + toolBarHeight;
        static constexpr int rulerHeight = 24;
        static constexpr int keyboardWidth = 68;
        static constexpr int velocityHeight = 86;
        static constexpr int scrollThickness = 12;

        Tool activeTool = Tool::draw;
        double pixelsPerBeat = 96.0;
        double rowHeight = 18.0;
        double scrollBeat = 0.0;
        double scrollY = 0.0;          // pixels from top (maxPitch)
        double lastNoteLength = 0.5;   // beats; remembers last drawn/resized note
        int hoveredPitch = -1;
        int auditioningPitch = -1;

        juce::Array<juce::ValueTree> selectedNoteStates;
        struct ClipboardNote { int pitch = 60, velocity = 100; double relBeat = 0.0, length = 0.5; };
        std::vector<ClipboardNote> noteClipboard;

        // Row 1 controls: clip, synth, snap, stamp, scale/ghosts, zoom
        juce::ComboBox clipCombo, snapCombo, stampCombo;
        juce::TextButton newClipButton { "+ Clip" },
                         synthButton { "KRD - Synth" },
                         synthMenuButton { juce::String (juce::CharPointer_UTF8 ("\xe2\x96\xbe")) },
                         zoomHOut { "H-" }, zoomHIn { "H+" }, zoomVOut { "V-" }, zoomVIn { "V+" }, fitButton { "Fit" };
        juce::ToggleButton scaleButton { "Scale" }, ghostButton { "Ghosts" };
        juce::Label keyBadge;

        // Row 2 controls: icon-only FL tools grouped in KORD-style rounded wells
        std::unique_ptr<ToolIconButton> drawToolBtn, paintToolBtn, eraseToolBtn, muteToolBtn,
                                        sliceToolBtn, selectToolBtn, zoomToolBtn, scrubToolBtn;
        std::unique_ptr<ToolIconButton> toolsMenuButton, quantizeButton, legatoButton, chopButton, strumButton, arpButton;
        juce::Rectangle<int> mouseToolsWell, transformToolsWell;
        juce::Label toolHint;

        std::unique_ptr<Ruler> ruler;
        std::unique_ptr<Keyboard> keyboard;
        std::unique_ptr<Grid> grid;
        std::unique_ptr<VelocityLane> velocityLane;
        juce::ScrollBar hScroll { false }, vScroll { true };
    };
}
