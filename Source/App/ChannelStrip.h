#pragma once

#include "Views.h"

namespace mixchive
{
    enum class PluginPickerFilter { effectsOnly, instrumentsOnly, all };

    // Opens a searchable plugin list next to `anchor`; calls back with the choice.
    void showPluginPicker (AppContext&, juce::Component& anchor, std::function<void (const juce::PluginDescription&)>,
                           PluginPickerFilter filter = PluginPickerFilter::effectsOnly);

    // Stereo peak meter fed by a Tracktion LevelMeterPlugin (kept alive by the meter).
    class LevelMeter : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
    {
    public:
        explicit LevelMeter (juce::ReferenceCountedObjectPtr<te::LevelMeterPlugin>);
        // An audio input's meter. The input can be replaced when the audio device is reopened or rescanned,
        // so the meter asks `resolve` for the current one and only touches inputs that still exist.
        LevelMeter (te::Engine&, std::function<te::LevelMeasurer*()> resolve);
        ~LevelMeter() override;
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override { clipped = false; repaint(); }

    private:
        void timerCallback() override;
        juce::ReferenceCountedObjectPtr<te::LevelMeterPlugin> meterPlugin;
        te::LevelMeasurer* measurer = nullptr;
        te::LevelMeasurer::Client client;
        te::Engine* engine = nullptr;
        std::function<te::LevelMeasurer*()> resolve;
        bool isLiveInput (te::LevelMeasurer*) const;
        float levelDb[2] { -100.0f, -100.0f }, peakHoldDb[2] { -100.0f, -100.0f };
        int holdFrames[2] {};
        bool clipped = false;
    };

    // One insert slot (Pro Tools "Inserts A-J"). Click: open plugin. Click the dot:
    // bypass. Right-click: open / bypass / replace / remove. Empty slot: add a plugin.
    // trackOrNull == nullptr is the master.
    class InsertSlot : public juce::Component, public juce::SettableTooltipClient,
                       public juce::DragAndDropTarget, private juce::Timer
    {
    public:
        InsertSlot (AppContext&, te::Track* trackOrNull, te::Plugin::Ptr pluginOrNull, int index, char letter);
        void paint (juce::Graphics&) override;
        void mouseEnter (const juce::MouseEvent&) override { repaint(); }
        void mouseExit (const juce::MouseEvent&) override  { repaint(); }
        void mouseMove (const juce::MouseEvent&) override  { repaint(); }   // the x lights up under the mouse
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;

        // Drag a plugin onto another slot (any channel, playlist or mixer): it lands before
        // that plugin, or at the end on an empty slot. Hold Option to duplicate instead of move.
        bool isInterestedInDragSource (const SourceDetails&) override;
        void itemDragEnter (const SourceDetails&) override;
        void itemDragExit (const SourceDetails&) override;
        void itemDropped (const SourceDetails&) override;

        // Cmd+C / Cmd+V / Cmd+D on the slot under the mouse. Returns false if the mouse isn't over one.
        static bool handleKeyForHoveredSlot (const juce::KeyPress&);

    private:
        bool loaded() const;
        int dropSlot() const   { return plugin != nullptr ? index : -1; }
        void pick (int insertIndex);
        void showMenu();
        void showEmptyMenu();
        void paste();
        void duplicateHere();
        void timerCallback() override;
        bool shownClipping = false;
        bool dropHover = false;
        juce::Rectangle<float> removeArea, ledArea;   // where paint() drew the x and the clip LED
        void removeAll();

        AppContext& ctx;
        juce::ReferenceCountedObjectPtr<te::Track> track;
        te::Plugin::Ptr plugin;
        int index;
        char letter;
    };

    // A column of insert slots that shows as many as fit (letters A, B, C...).
    class InsertColumn : public juce::Component
    {
    public:
        InsertColumn (AppContext&, te::Track* trackOrNull, int maxSlots = 10);
        void resized() override;
        static constexpr int slotHeight = 17;

    private:
        juce::OwnedArray<InsertSlot> slots;
    };

    // One send slot: return name + level bar. Drag left/right for level, double-click for 0 dB,
    // right-click to change or remove. Empty slot: pick a return (or make a new one).
    class SendSlot : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        SendSlot (AppContext&, te::Track*, te::AuxSendPlugin* sendOrNull, char letter, te::AuxSendPlugin* above = nullptr);
        te::AuxSendPlugin* getSend() const   { return dynamic_cast<te::AuxSendPlugin*> (send.get()); }
        void setDropHere (bool b)            { if (b != dropHere) { dropHere = b; repaint(); } }
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseEnter (const juce::MouseEvent&) override { repaint(); }
        void mouseExit (const juce::MouseEvent&) override  { repaint(); }

    private:
        void chooseReturn();
        AppContext& ctx;
        juce::ReferenceCountedObjectPtr<te::Track> track;
        te::Plugin::Ptr send;
        char letter;
        float dragStartDb = 0.0f;
        bool dragged = false, reordering = false, dropHere = false;
        te::Plugin::Ptr above;      // the send listed right above this one
        bool fedByAbove = false;    // ... and its effect plays into this one's
    };

    class SendColumn : public juce::Component
    {
    public:
        SendColumn (AppContext&, te::Track*, int minSlots);
        void resized() override;
        int numSlots() const { return slots.size(); }
        SendSlot* slotAt (juce::Point<int>) const;   // a loaded one, or null
        void showDrop (SendSlot* target)             { for (auto* s : slots) s->setDropHere (s == target); }

    private:
        juce::OwnedArray<SendSlot> slots;
    };

    // Chain preset items for a channel's right-click menu (ids 900+), and their handler.
    void addChainPresetItems (juce::PopupMenu&, AppContext&);
    void handleChainPresetItem (int result, AppContext&, te::Track*);

    // Pro Tools / FL style mixer channel: inserts, output, pan, fader + meter, mute/solo, name plate.
    class ChannelStrip : public juce::Component
    {
    public:
        ChannelStrip (AppContext&, te::Track* trackOrNull, int numSlots = 5);
        ~ChannelStrip() override;
        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;

        static constexpr int width = 112;
        te::Track* getTrack() const { return track.get(); }

    private:
        void updateFromModel();
        juce::String panText() const;

        AppContext& ctx;
        juce::ReferenceCountedObjectPtr<te::Track> track;     // null for master
        te::VolumeAndPanPlugin::Ptr volume;
        bool isBus = false;
        juce::String outputName;

        std::unique_ptr<InsertColumn> inserts;
        std::unique_ptr<SendColumn> sends;
        juce::Label dbLabel;
        juce::Slider pan { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::NoTextBox };
        juce::Slider fader { juce::Slider::LinearVertical, juce::Slider::NoTextBox };
        juce::TextButton mute { "M" }, solo { "S" };
        std::unique_ptr<juce::Button> bypass;                 // every plugin on this channel off / back on (Mix tab)
        std::unique_ptr<LevelMeter> meter;
        int latency = 0;
        int outputTop = 0;
        bool movingStrip = false;
        void showOutputMenu();
    };

    // A row of strips (all tracks and buses, in playlist order) with the master pinned right.
    class MixPanel : public juce::Component, private juce::ChangeListener
    {
    public:
        MixPanel (AppContext&, int numSlots);
        ~MixPanel() override;
        void paint (juce::Graphics&) override;
        void resized() override;

        // Drag a strip by its name plate to move it left/right (drop = true on release).
        void dragStrip (te::Track&, juce::Point<int> inPanel, bool drop);

    private:
        void changeListenerCallback (juce::ChangeBroadcaster*) override;
        void rebuild();

        AppContext& ctx;
        int numSlots;
        std::unique_ptr<juce::Component> dropMarker;
        juce::Viewport viewport;
        juce::Component holder;
        juce::OwnedArray<juce::Component> strips;
        std::unique_ptr<juce::Component> masterStrip;
    };
}
