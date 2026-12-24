#pragma once

#include "KordPlugin.h"
#include <juce_gui_extra/juce_gui_extra.h>

// The shared look of KORD's stock plugins: one header, one set of knobs and meters, the KORD
// palette (it follows the theme you pick in KORD), and each plugin's own accent colour.
namespace kord::ui
{
    using Attachment = juce::AudioProcessorValueTreeState;

    juce::Font font (float size, bool bold = false);
    juce::Font mono (float size);
    juce::Colour bg();
    juce::Colour panel();
    juce::Colour raised();
    juce::Colour line();
    juce::Colour text();
    juce::Colour dim();

    // Drawn panel with a subtle top highlight: the "card" every section sits in.
    void drawCard (juce::Graphics&, juce::Rectangle<float>, float radius = 8.0f);
    void drawSectionTitle (juce::Graphics&, juce::Rectangle<int>, const juce::String&, juce::Colour accent);

    //==========================================================================
    // A rotary knob with its name above and value below. Drag to change (up/down or sideways),
    // Shift-drag for fine, double-click for the default, Option-click to type a value.
    // The scroll wheel never moves it.
    class Knob : public juce::Component
    {
    public:
        enum class Size { small, medium, large };
        Knob (KordProcessor&, const char* paramId, juce::String label = {}, Size = Size::medium);
        void setAccent (juce::Colour c)       { accent = c; repaint(); }
        void setBipolar (bool b)              { bipolar = b; repaint(); }   // arc grows from the middle (gain, pan)
        juce::Slider& slider()                { return knob; }
        void setTooltip (const juce::String& t) { knob.setTooltip (t); }
        void resized() override;
        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
        int preferredWidth() const;

    private:
        struct Dial : public juce::Slider
        {
            Knob& owner;
            explicit Dial (Knob& k) : owner (k) {}
            void paint (juce::Graphics&) override;
            void mouseDown (const juce::MouseEvent&) override;
            void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override {}
        };
        KordProcessor& proc;
        juce::RangedAudioParameter* parameter = nullptr;
        Dial knob { *this };
        std::unique_ptr<Attachment::SliderAttachment> attachment;
        juce::String label;
        Size size;
        juce::Colour accent;
        bool bipolar = false;
        juce::String valueText() const;
    };

    // A pill-shaped on/off switch bound to a bool parameter.
    class Switch : public juce::ToggleButton
    {
    public:
        Switch (KordProcessor&, const char* paramId, juce::String label = {});
        void paintButton (juce::Graphics&, bool over, bool down) override;
        void setAccent (juce::Colour c) { accent = c; repaint(); }
    private:
        std::unique_ptr<Attachment::ButtonAttachment> attachment;
        juce::Colour accent;
    };

    // A row of segment buttons bound to a choice parameter ("12 | 24 | 48").
    class Segments : public juce::Component, private juce::AudioProcessorValueTreeState::Listener
    {
    public:
        Segments (KordProcessor&, const char* paramId, juce::String label = {});
        ~Segments() override;
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void setAccent (juce::Colour c) { accent = c; repaint(); }
        void setItemLabels (juce::StringArray labels)  { if (labels.size() == items.size()) items = labels; repaint(); }
        int rowsNeeded() const;      // 2 when the words don't fit on one row
        juce::Rectangle<float> cellFor (int index, juce::Rectangle<float> area) const;
    private:
        void parameterChanged (const juce::String&, float) override;
        KordProcessor& proc;
        juce::String id, label;
        juce::StringArray items;
        juce::Colour accent;
        juce::Rectangle<int> segmentArea() const;
    };

    //==========================================================================
    // A stereo level meter with peak hold and a dB scale; or a gain-reduction meter that grows down.
    class Meter : public juce::Component
    {
    public:
        enum class Kind { level, gainReduction };
        Meter (LevelPair* levels, juce::String label, Kind = Kind::level, std::atomic<float>* gr = nullptr);
        void tick();
        void paint (juce::Graphics&) override;
        void setAccent (juce::Colour c) { accent = c; }
    private:
        LevelPair* levels;
        std::atomic<float>* gr;
        juce::String label;
        Kind kind;
        juce::Colour accent;
        float shownL = -100, shownR = -100, holdL = -100, holdR = -100, shownGr = 0;
        int holdTimer = 0;
    };

    //==========================================================================
    // Turns an analyzer tap into a smoothed spectrum in dB over log frequency. Call update() at
    // the frame rate; magnitudeAt (hz) reads it.
    class Spectrum
    {
    public:
        explicit Spectrum (int order = 12);
        void update (const AnalyzerTap&, double sampleRate, float smoothing = 0.75f);
        float magnitudeAt (float hz) const;   // dB, about -100..+6
        bool hasData() const { return ready; }
        // Builds a filled path across [x0, x1] for 20 Hz..20 kHz, dB range mapped into [top, bottom].
        juce::Path path (juce::Rectangle<float> area, float dbTop, float dbBottom, bool filled) const;
    private:
        juce::dsp::FFT fft;
        juce::dsp::WindowingFunction<float> window;
        std::vector<float> fifo, work, db;
        double rate = 48000.0;
        bool ready = false;
        uint64_t lastWritten = 0;
    };

    float freqToX (float hz, juce::Rectangle<float> area);   // log scale 20 Hz..20 kHz
    float xToFreq (float x, juce::Rectangle<float> area);
    void drawFrequencyGrid (juce::Graphics&, juce::Rectangle<float> area, float dbTop, float dbBottom, float dbStep);

    //==========================================================================
    // Header: the KRD mark, plugin name and tag line, presets (factory and your own), A/B compare.
    class Header : public juce::Component
    {
    public:
        explicit Header (KordProcessor&);
        void paint (juce::Graphics&) override;
        void resized() override;
    private:
        KordProcessor& proc;
        juce::TextButton presetButton, saveButton, aButton { "A" }, bButton { "B" }, copyButton { "A>B" };
        juce::String presetName = "Default";
        juce::MemoryBlock slotA, slotB;
        bool onB = false;
        void showPresetMenu();
        void savePreset();
        juce::File presetFolder() const;
        void switchTo (bool b);
    };

    //==========================================================================
    // The frame every KORD plugin uses: header on top, the plugin's own area in the middle, and a
    // footer with the input/output trims, mix and meters. Subclasses lay out the middle.
    class KordEditor : public juce::AudioProcessorEditor, private juce::Timer
    {
    public:
        // Subclasses call setSize() at the end of their own constructor (resized() lays out their parts).
        explicit KordEditor (KordProcessor&);
        ~KordEditor() override;
        void paint (juce::Graphics&) override;
        void resized() override;

    protected:
        virtual void layoutContent (juce::Rectangle<int>) = 0;
        virtual void tick() {}                     // 30 times a second
        virtual void paintContent (juce::Graphics&, juce::Rectangle<int>) {}
        juce::Rectangle<int> contentArea() const   { return content; }
        KordProcessor& proc;
        juce::Colour accent;

        // Footer pieces (shown if the plugin has those parameters).
        std::unique_ptr<Knob> inKnob, outKnob, mixKnob;
        Meter inMeter, outMeter;
        bool showMeters = true;
        juce::Rectangle<int> footerSpace;          // the free middle of the footer, for a plugin's own extras

    private:
        Header header;
        juce::Rectangle<int> content, footer;
        void timerCallback() override;
    };

    //==========================================================================
    // A scrolling picture of the last few seconds: input level (grey), output (accent) and gain
    // reduction (red, hanging from the top). Optionally a transfer curve on the right.
    class History : public juce::Component
    {
    public:
        explicit History (KordProcessor&);
        void tick();
        void paint (juce::Graphics&) override;
        std::function<float (float)> transfer;     // input dB -> output dB, for the curve box
        std::function<float()> thresholdDb;        // drawn as a line
        float floorDb = -48.0f;
    private:
        KordProcessor& proc;
        static constexpr int frames = 240;
        std::array<float, frames> in {}, out {}, gr {};
        int head = 0;
    };

    // A ready-made editor: an optional display on top, then rows of controls in cards.
    // Each item is a knob, switch or segment row bound to a parameter.
    struct Item
    {
        enum class Kind { knob, bigKnob, smallKnob, toggle, segments };
        Kind kind;
        const char* param;
        juce::String label;
        bool bipolar = false;
        juce::String tip;
    };
    struct Section
    {
        juce::String title;
        std::vector<Item> items;
        float weight = 1.0f;   // share of the row's width
    };

    class GenericEditor : public KordEditor
    {
    public:
        GenericEditor (KordProcessor&, std::unique_ptr<juce::Component> display, std::vector<Section>, int width, int height,
                       int controlsHeight = 150);
        ~GenericEditor() override;
        juce::Component* getDisplay() const   { return display.get(); }
        std::function<void()> onTick;          // e.g. to update a custom display
    protected:
        void layoutContent (juce::Rectangle<int>) override;
        void paintContent (juce::Graphics&, juce::Rectangle<int>) override;
        void tick() override;
    private:
        std::unique_ptr<juce::Component> display;
        std::vector<Section> sections;
        juce::OwnedArray<juce::Component> controls;
        std::vector<std::vector<juce::Component*>> perSection;
        std::vector<juce::Rectangle<int>> sectionAreas;
        int controlsHeight;
    };
}
