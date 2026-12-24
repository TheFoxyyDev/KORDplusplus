#pragma once

#include "Common.h"

namespace mixchive::theme
{
    // The active palette. Components read these at paint time, so switching
    // theme is a repaint (plus a rebuild for anything that cached a colour).
    inline juce::Colour bg       { 0xff070707 };   // window background (Studio Dark)
    inline juce::Colour panel    { 0xff0e0e0f };   // panels, track lanes
    inline juce::Colour raised   { 0xff17171a };   // buttons, headers, slots
    inline juce::Colour line     { 0xff2a2a2e };   // borders, grid
    inline juce::Colour text     { 0xfff5f5f6 };
    inline juce::Colour dim      { 0xff9a9aa2 };   // secondary text
    inline juce::Colour accent   { 0xff59b8ff };   // selection, active controls
    inline juce::Colour good     { 0xff32dc7c };   // pass, meters
    inline juce::Colour warn     { 0xffffb526 };   // latency, warnings
    inline juce::Colour bad      { 0xffff4a4a };   // fail, clipping, record
    inline juce::Colour playhead { 0xffffffff };

    // Knobs and faders move only when you drag them: the scroll wheel / trackpad scrolls the view
    // instead of nudging a pan or gain you happened to be over, and a click doesn't jump the value.
    inline void dragOnly (juce::Slider& s)
    {
        s.setScrollWheelEnabled (false);
        s.setSliderSnapsToMousePosition (false);
    }

    // A full theme, as stored in ~/Library/Application Support/Mixchive/Themes/<name>.xml
    struct Theme
    {
        juce::String name;
        bool builtIn = false;
        std::vector<std::pair<juce::String, juce::Colour>> colours;   // key -> colour, in display order

        juce::Colour get (const juce::String& key) const;
        void set (const juce::String& key, juce::Colour);
        std::unique_ptr<juce::XmlElement> toXml() const;
        static std::optional<Theme> fromXml (const juce::XmlElement&);
    };

    // Human names for each colour key, shown in the Themes tab.
    const std::vector<std::pair<juce::String, juce::String>>& colourKeys();

    std::vector<Theme> builtInThemes();
    void apply (const Theme&);          // sets the globals above
    Theme current (const juce::String& name);

    // Track colours offered for new tracks. Chosen to read on dark and light themes.
    const juce::Array<juce::Colour>& trackPalette();
    // Indexes into trackPalette(), by name.
    namespace colours { enum { red, orange, amber, green, teal, blue, indigo, purple, pink, slate }; }

    juce::Colour forStatus (const juce::String& status);
    juce::Font mono (float size);
    juce::Font ui (float size, bool bold = false);
    juce::Font counter (float size);   // the transport counter, tempo and key (DIN Alternate, like hardware)

    class LookAndFeel final : public juce::LookAndFeel_V4
    {
    public:
        LookAndFeel();
        void refresh();   // re-reads the palette

        void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
        juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
        void drawTabButton (juce::TabBarButton&, juce::Graphics&, bool over, bool down) override;
        int getTabButtonBestWidth (juce::TabBarButton&, int tabDepth) override;
        void drawTabAreaBehindFrontButton (juce::TabbedButtonBar&, juce::Graphics&, int, int) override {}
        void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float pos, float minPos, float maxPos,
                               juce::Slider::SliderStyle, juce::Slider&) override;
        void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end,
                               juce::Slider&) override;
        juce::Font getLabelFont (juce::Label&) override;
        juce::Font getPopupMenuFont() override { return ui (14.0f); }
    };
}
