#include "AudioPreferences.h"
#include "AudioPrefs.h"

namespace mixchive
{
    using namespace juce;

    namespace
    {
        AudioDeviceManager& devicesOf (AppContext& c)   { return c.engine.getDeviceManager().deviceManager; }

        String msText (double v)   { return String (v, v < 10.0 ? 1 : 0) + " ms"; }

        int textHeight (const String& s, const Font& f, int width)
        {
            if (s.isEmpty() || width <= 0) return 0;
            AttributedString a;
            a.append (s, f);
            a.setWordWrap (AttributedString::byWord);
            TextLayout layout;
            layout.createLayout (a, (float) width);
            return (int) std::ceil (layout.getHeight());
        }

        void changeSetup (AppContext& c, const std::function<void (AudioDeviceManager::AudioDeviceSetup&)>& change)
        {
            auto& dm = devicesOf (c);
            auto setup = dm.getAudioDeviceSetup();
            change (setup);
            auto error = dm.setAudioDeviceSetup (setup, true);
            if (error.isNotEmpty())
                c.showMessage ("Audio: " + error);
        }

        // The size the device offers that's closest to `wanted` (at or above it if possible).
        int nearestBuffer (AudioIODevice& d, int wanted)
        {
            auto sizes = d.getAvailableBufferSizes();
            for (auto s : sizes)
                if (s >= wanted) return s;
            return sizes.isEmpty() ? wanted : sizes.getLast();
        }

        void setBuffer (AppContext& c, int size)
        {
            changeSetup (c, [size] (auto& s) { s.bufferSize = size; });
        }

        //======================================================================
        // A rounded panel of setting rows, like the groups in macOS System Settings.
        class Group : public Component
        {
        public:
            int add (const String& title, const String& description, Component* control, int controlWidth = 240)
            {
                Row row;
                row.title = std::make_unique<Label>();
                row.title->setText (title, dontSendNotification);
                row.title->setFont (theme::ui (14.0f, true));
                row.title->setInterceptsMouseClicks (false, false);
                row.desc = std::make_unique<Label>();
                row.desc->setFont (theme::ui (12.5f));
                row.desc->setColour (Label::textColourId, theme::dim);
                row.desc->setJustificationType (Justification::topLeft);
                row.desc->setText (description, dontSendNotification);
                row.desc->setInterceptsMouseClicks (false, false);
                row.desc->setBorderSize ({});
                row.title->setBorderSize ({});
                row.control = control;
                row.controlWidth = controlWidth;
                addAndMakeVisible (*row.title);
                addAndMakeVisible (*row.desc);
                if (control != nullptr) addAndMakeVisible (control);
                rows.push_back (std::move (row));
                return (int) rows.size() - 1;
            }

            // Returns true when the text changed (the page may need a new layout).
            bool setDescription (int index, const String& text, Colour colour = theme::dim)
            {
                auto& d = *rows[(size_t) index].desc;
                d.setColour (Label::textColourId, colour);
                if (d.getText() == text) return false;
                d.setText (text, dontSendNotification);
                return true;
            }

            void setDot (int index, Colour c)   { rows[(size_t) index].dot = c; repaint(); }

            int idealHeight (int width) const
            {
                int h = 0;
                for (auto& r : rows) h += rowHeight (r, width);
                return h;
            }

            void paint (Graphics& g) override
            {
                auto b = getLocalBounds().toFloat().reduced (0.5f);
                g.setColour (theme::panel);
                g.fillRoundedRectangle (b, 8.0f);
                g.setColour (theme::line);
                g.drawRoundedRectangle (b, 8.0f, 1.0f);

                int y = 0;
                for (size_t i = 0; i < rows.size(); ++i)
                {
                    auto h = rowHeight (rows[i], getWidth());
                    if (! rows[i].dot.isTransparent())
                    {
                        g.setColour (rows[i].dot);
                        g.fillEllipse ((float) padX, (float) y + 16.0f, 9.0f, 9.0f);
                    }
                    if (i + 1 < rows.size())
                    {
                        g.setColour (theme::line.withAlpha (0.7f));
                        g.fillRect (padX, y + h, getWidth() - 2 * padX, 1);
                    }
                    y += h;
                }
            }

            void resized() override
            {
                int y = 0;
                for (auto& r : rows)
                {
                    auto h = rowHeight (r, getWidth());
                    auto area = Rectangle<int> (0, y, getWidth(), h).reduced (padX, padY);
                    if (r.control != nullptr)
                    {
                        auto c = area.removeFromRight (r.controlWidth);
                        r.control->setBounds (c.withHeight (28).withY (y + 10));
                        area.removeFromRight (16);
                    }
                    if (! r.dot.isTransparent() || dotted) area.removeFromLeft (18);
                    r.title->setBounds (area.removeFromTop (titleHeight));
                    area.removeFromTop (3);
                    r.desc->setBounds (area);
                    y += h;
                }
            }

            bool dotted = false;   // leave room for status dots on every row

        private:
            struct Row
            {
                std::unique_ptr<Label> title, desc;
                Component* control = nullptr;
                int controlWidth = 0;
                Colour dot { Colours::transparentBlack };
            };

            int rowHeight (const Row& r, int width) const
            {
                auto textWidth = width - 2 * padX - (r.control != nullptr ? r.controlWidth + 16 : 0) - (dotted ? 18 : 0);
                auto descH = textHeight (r.desc->getText(), r.desc->getFont(), textWidth);
                return jmax (48, padY * 2 + titleHeight + (descH > 0 ? 3 + descH : 0));
            }

            static constexpr int padX = 16, padY = 11, titleHeight = 18;
            std::vector<Row> rows;
        };

        //======================================================================
        // Joined buttons where exactly one is chosen (like a macOS segmented control).
        class Segmented : public Component
        {
        public:
            explicit Segmented (const StringArray& items)
            {
                for (int i = 0; i < items.size(); ++i)
                {
                    auto* b = buttons.add (new TextButton (items[i]));
                    b->setClickingTogglesState (false);
                    int edges = 0;
                    if (i > 0) edges |= Button::ConnectedOnLeft;
                    if (i < items.size() - 1) edges |= Button::ConnectedOnRight;
                    b->setConnectedEdges (edges);
                    b->onClick = [this, i] { if (onChange) onChange (i); };
                    addAndMakeVisible (b);
                }
            }

            void setSelected (int index)
            {
                for (int i = 0; i < buttons.size(); ++i)
                    buttons[i]->setToggleState (i == index, dontSendNotification);
            }

            void setItemEnabled (int index, bool on)   { buttons[index]->setEnabled (on); }
            void setTooltipFor (int index, const String& t) { buttons[index]->setTooltip (t); }

            void resized() override
            {
                auto r = getLocalBounds();
                auto w = r.getWidth() / jmax (1, buttons.size());
                for (int i = 0; i < buttons.size(); ++i)
                    buttons[i]->setBounds (i == buttons.size() - 1 ? r : r.removeFromLeft (w));
            }

            std::function<void (int)> onChange;
            OwnedArray<TextButton> buttons;
        };

        //======================================================================
        class SectionButton : public Button
        {
        public:
            SectionButton (const String& name, int iconKind) : Button (name), icon (iconKind)
            {
                setClickingTogglesState (false);
            }

            void paintButton (Graphics& g, bool over, bool) override
            {
                auto r = getLocalBounds().toFloat().reduced (8.0f, 2.0f);
                if (getToggleState())
                {
                    g.setColour (theme::accent.withAlpha (0.9f));
                    g.fillRoundedRectangle (r, 6.0f);
                }
                else if (over)
                {
                    g.setColour (theme::raised);
                    g.fillRoundedRectangle (r, 6.0f);
                }

                auto iconArea = r.removeFromLeft (34.0f).withSizeKeepingCentre (22.0f, 22.0f);
                auto colour = getToggleState() ? Colours::white : theme::accent;
                g.setColour (getToggleState() ? Colours::white.withAlpha (0.2f) : theme::accent.withAlpha (0.16f));
                g.fillRoundedRectangle (iconArea, 5.0f);
                g.setColour (colour);
                auto c = iconArea.reduced (5.0f);
                Path p;
                if (icon == 0)        // devices: an interface with two knobs
                {
                    p.addRoundedRectangle (c.reduced (0.0f, 3.0f), 1.5f);
                    g.strokePath (p, PathStrokeType (1.4f));
                    g.fillEllipse (Rectangle<float> (3.0f, 3.0f).withCentre ({ c.getX() + c.getWidth() * 0.3f, c.getCentreY() }));
                    g.fillEllipse (Rectangle<float> (3.0f, 3.0f).withCentre ({ c.getX() + c.getWidth() * 0.7f, c.getCentreY() }));
                }
                else if (icon == 1)   // performance: a gauge
                {
                    p.addCentredArc (c.getCentreX(), c.getBottom() - 2.0f, c.getWidth() * 0.5f, c.getWidth() * 0.5f, 0.0f,
                                     -MathConstants<float>::halfPi, MathConstants<float>::halfPi, true);
                    g.strokePath (p, PathStrokeType (1.4f));
                    g.drawLine (c.getCentreX(), c.getBottom() - 2.0f, c.getRight() - 2.0f, c.getY() + 3.0f, 1.6f);
                }
                else                  // troubleshoot: a heartbeat line
                {
                    p.startNewSubPath (c.getX(), c.getCentreY());
                    p.lineTo (c.getX() + c.getWidth() * 0.3f, c.getCentreY());
                    p.lineTo (c.getX() + c.getWidth() * 0.45f, c.getY());
                    p.lineTo (c.getX() + c.getWidth() * 0.6f, c.getBottom());
                    p.lineTo (c.getX() + c.getWidth() * 0.72f, c.getCentreY());
                    p.lineTo (c.getRight(), c.getCentreY());
                    g.strokePath (p, PathStrokeType (1.5f, PathStrokeType::curved, PathStrokeType::rounded));
                }

                r.removeFromLeft (6.0f);
                g.setColour (getToggleState() ? Colours::white : theme::text);
                g.setFont (theme::ui (14.0f, getToggleState()));
                g.drawText (getButtonText(), r, Justification::centredLeft);
            }

        private:
            int icon;
        };

        //======================================================================
        // A big clickable card for the quick setups.
        class PresetCard : public Button
        {
        public:
            PresetCard (const String& title, const String& line1, const String& line2)
                : Button (title), first (line1), second (line2) {}

            void paintButton (Graphics& g, bool over, bool down) override
            {
                auto r = getLocalBounds().toFloat().reduced (0.5f);
                auto on = getToggleState();
                g.setColour (on ? theme::accent.withAlpha (0.16f) : theme::panel.brighter (over ? 0.05f : 0.0f).darker (down ? 0.1f : 0.0f));
                g.fillRoundedRectangle (r, 8.0f);
                g.setColour (on ? theme::accent : theme::line);
                g.drawRoundedRectangle (r, 8.0f, on ? 1.6f : 1.0f);

                auto t = getLocalBounds().reduced (14, 12);
                g.setColour (on ? theme::accent : theme::text);
                g.setFont (theme::ui (15.0f, true));
                g.drawText (getButtonText(), t.removeFromTop (20), Justification::centredLeft);
                t.removeFromTop (4);
                g.setColour (theme::text.withAlpha (0.85f));
                g.setFont (theme::mono (12.5f));
                g.drawText (first, t.removeFromTop (18), Justification::centredLeft);
                g.setColour (theme::dim);
                g.setFont (theme::ui (12.0f));
                g.drawFittedText (second, t, Justification::topLeft, 2);
            }

        private:
            String first, second;
        };

        //======================================================================
        class StatTile : public Component
        {
        public:
            explicit StatTile (const String& t) : title (t) {}

            void set (const String& v, const String& s, float fraction = -1.0f, Colour c = theme::accent)
            {
                if (v == value && s == sub && std::abs (fraction - bar) < 0.005f && c == colour) return;
                value = v; sub = s; bar = fraction; colour = c;
                repaint();
            }

            void paint (Graphics& g) override
            {
                auto r = getLocalBounds().toFloat().reduced (0.5f);
                g.setColour (theme::panel);
                g.fillRoundedRectangle (r, 8.0f);
                g.setColour (theme::line);
                g.drawRoundedRectangle (r, 8.0f, 1.0f);

                auto t = getLocalBounds().reduced (14, 10);
                g.setColour (theme::dim);
                g.setFont (theme::ui (11.5f, true));
                g.drawText (title.toUpperCase(), t.removeFromTop (16), Justification::centredLeft);
                g.setColour (colour);
                g.setFont (theme::mono (26.0f));
                g.drawText (value, t.removeFromTop (34), Justification::centredLeft);
                if (bar >= 0.0f)
                {
                    auto b = t.removeFromTop (6).toFloat();
                    g.setColour (theme::raised);
                    g.fillRoundedRectangle (b, 3.0f);
                    g.setColour (colour);
                    g.fillRoundedRectangle (b.withWidth (b.getWidth() * jlimit (0.0f, 1.0f, bar)), 3.0f);
                    t.removeFromTop (4);
                }
                g.setColour (theme::dim);
                g.setFont (theme::ui (12.0f));
                g.drawText (sub, t.removeFromTop (18), Justification::centredLeft);
            }

        private:
            String title, value, sub;
            float bar = -1.0f;
            Colour colour = theme::accent;
        };
    }

    //==========================================================================
    struct AudioPreferences::Page : public Component
    {
        Page (AppContext& c, PropertiesFile& s, const String& titleText, const String& subtitleText)
            : ctx (c), settings (s)
        {
            title.setText (titleText, dontSendNotification);
            title.setFont (theme::ui (22.0f, true));
            title.setBorderSize ({});
            subtitle.setText (subtitleText, dontSendNotification);
            subtitle.setFont (theme::ui (13.0f));
            subtitle.setColour (Label::textColourId, theme::dim);
            subtitle.setJustificationType (Justification::topLeft);
            subtitle.setBorderSize ({});
            stack (title, [] (int) { return 28; });
            stack (subtitle, [this] (int w) { return textHeight (subtitle.getText(), subtitle.getFont(), w) + 4; });
            gap (14);
        }

        virtual void refresh() {}
        virtual void tick() {}

        int idealHeight (int width)
        {
            int h = margin;
            for (auto& s : items) h += s.height (width - 2 * margin);
            return h + margin;
        }

        void resized() override
        {
            int y = margin;
            auto w = getWidth() - 2 * margin;
            for (auto& s : items)
            {
                auto h = s.height (w);
                if (s.comp != nullptr)
                    s.comp->setBounds (margin, y, s.maxWidth > 0 ? jmin (w, s.maxWidth) : w, h);
                y += h;
            }
        }

        std::function<void()> onLayoutChanged;

    protected:
        void stack (Component& c, std::function<int (int)> height, int maxWidth = 0)
        {
            addAndMakeVisible (c);
            items.push_back ({ &c, std::move (height), maxWidth });
        }

        void stackGroup (Group& g)   { stack (g, [&g] (int w) { return g.idealHeight (w); }); }
        void gap (int h)             { items.push_back ({ nullptr, [h] (int) { return h; }, 0 }); }

        Label& heading (const String& text)
        {
            auto* l = headings.add (new Label ({}, text.toUpperCase()));
            l->setFont (theme::ui (11.5f, true));
            l->setColour (Label::textColourId, theme::dim);
            l->setBorderSize ({ 0, 4, 0, 0 });
            l->setJustificationType (Justification::bottomLeft);
            gap (10);
            stack (*l, [] (int) { return 22; });
            gap (6);
            return *l;
        }

        void relayout()   { if (onLayoutChanged) onLayoutChanged(); }

        void savePrefs()
        {
            audioprefs::save (settings);
            audioprefs::apply();
        }

        AppContext& ctx;
        PropertiesFile& settings;

    private:
        struct Item { Component* comp; std::function<int (int)> height; int maxWidth; };
        std::vector<Item> items;
        OwnedArray<Label> headings;
        Label title, subtitle;
        static constexpr int margin = 28;
    };

    //==========================================================================
    namespace
    {
        const int bufferSizes[] = { 32, 64, 128, 256, 512, 1024, 2048 };

        struct DevicesPage : public AudioPreferences::Page
        {
            DevicesPage (AppContext& c, PropertiesFile& s)
                : Page (c, s, "Devices", "Your audio interface, its sample rate and buffer. For recording vocals, use the "
                                         "Scarlett 2i2 for both input and output.")
            {
                for (auto* box : { &output, &input, &rate })
                    box->setTextWhenNothingSelected ("(none)");

                output.onChange = [this]
                {
                    auto name = output.getText();
                    changeSetup (ctx, [name] (auto& setup) { setup.outputDeviceName = name; setup.useDefaultOutputChannels = true; });
                };
                input.onChange = [this]
                {
                    auto name = input.getSelectedId() == 1 ? String() : input.getText();
                    changeSetup (ctx, [name] (auto& setup) { setup.inputDeviceName = name; setup.useDefaultInputChannels = true; });
                };
                rate.onChange = [this]
                {
                    auto r = rate.getSelectedId() / 10.0;
                    if (r > 0) changeSetup (ctx, [r] (auto& setup) { setup.sampleRate = r; });
                };
                buffer.onChange = [this] (int i) { setBuffer (ctx, bufferSizes[i]); };

                latency.setFont (theme::mono (20.0f));
                latency.setJustificationType (Justification::centredRight);

                allowBluetooth.onClick = [this]
                {
                    audioprefs::get().allowBluetoothInputs = allowBluetooth.getToggleState();
                    savePrefs();
                    auto setup = devicesOf (ctx).getAudioDeviceSetup();
                    if (! audioprefs::get().allowBluetoothInputs && audioprefs::isBluetooth (setup.inputDeviceName))
                        changeSetup (ctx, [] (auto& st) { st.inputDeviceName = {}; });
                    refresh();
                };

                heading ("Interface");
                outputRow = devGroup.add ("Output", {}, &output, 280);
                inputRow  = devGroup.add ("Input", {}, &input, 280);
                stackGroup (devGroup);

                heading ("Timing");
                rateRow    = timingGroup.add ("Sample rate", {}, &rate, 280);
                bufferRow  = timingGroup.add ("Buffer size", {}, &buffer, 400);
                latencyRow = timingGroup.add ("Latency", {}, &latency, 160);
                stackGroup (timingGroup);

                heading ("Bluetooth");
                btGroup.add ("Allow Bluetooth microphones",
                             "Off is recommended. When an app opens the mic of AirPods or another Bluetooth headset, they drop "
                             "to low-quality 16 kHz \"headset\" sound, and that switch made KORD crash at launch. "
                             "With this off, KORD never opens them as an input; you can still listen through them.",
                             &allowBluetooth, 60);
                stackGroup (btGroup);

                refresh();
            }

            void refresh() override
            {
                auto& dm = devicesOf (ctx);
                auto setup = dm.getAudioDeviceSetup();
                auto* type = dm.getCurrentDeviceTypeObject();
                auto* device = dm.getCurrentAudioDevice();
                bool changed = false;

                output.clear (dontSendNotification);
                input.clear (dontSendNotification);
                input.addItem ("None", 1);
                if (type != nullptr)
                {
                    auto outs = type->getDeviceNames (false), ins = type->getDeviceNames (true);
                    for (int i = 0; i < outs.size(); ++i)
                    {
                        output.addItem (outs[i], i + 1);
                        if (outs[i] == setup.outputDeviceName) output.setSelectedId (i + 1, dontSendNotification);
                    }
                    for (int i = 0; i < ins.size(); ++i)
                    {
                        input.addItem (ins[i], i + 2);
                        if (ins[i] == setup.inputDeviceName) input.setSelectedId (i + 2, dontSendNotification);
                    }
                }
                if (setup.inputDeviceName.isEmpty()) input.setSelectedId (1, dontSendNotification);

                auto outBt = audioprefs::isBluetooth (setup.outputDeviceName);
                changed |= devGroup.setDescription (outputRow, outBt
                    ? "This is a Bluetooth device. It adds 150-250 ms of delay: fine for listening back, not for recording."
                    : "Where you hear KORD: headphones or speakers on your interface.",
                    outBt ? theme::warn : theme::dim);

                String inText = "Your microphone comes in here.";
                auto inColour = theme::dim;
                if (setup.inputDeviceName.isEmpty())
                {
                    inText = "No input: you can't record. Pick your Scarlett 2i2.";
                    inColour = theme::warn;
                }
                else if (setup.outputDeviceName.isNotEmpty() && setup.inputDeviceName != setup.outputDeviceName)
                {
                    inText = "Input and output are different devices. Their clocks drift apart, which can click; use one interface for both.";
                    inColour = theme::warn;
                }
                changed |= devGroup.setDescription (inputRow, inText, inColour);

                rate.clear (dontSendNotification);
                for (auto* b : buffer.buttons) b->setEnabled (false);
                buffer.setSelected (-1);

                if (device == nullptr)
                {
                    latency.setText ("-", dontSendNotification);
                    changed |= timingGroup.setDescription (rateRow, "No audio device is open.", theme::warn);
                    changed |= timingGroup.setDescription (bufferRow, {});
                    changed |= timingGroup.setDescription (latencyRow, {});
                    if (changed) relayout();
                    return;
                }

                auto current = device->getCurrentSampleRate();
                for (auto r : device->getAvailableSampleRates())
                {
                    auto hz = roundToInt (r);
                    auto label = String (r / 1000.0, hz % 1000 == 0 ? 0 : 1) + " kHz";
                    if (hz == 48000) label << "  (recommended)";
                    rate.addItem (label, roundToInt (r * 10.0));
                }
                rate.setSelectedId (roundToInt (current * 10.0), dontSendNotification);
                changed |= timingGroup.setDescription (rateRow,
                    current > 50000.0 ? "Above 48 kHz the CPU does double the work for no audible gain on vocals. Use 48 kHz."
                  : current < 44100.0 ? "This is too low for music (Bluetooth headset mode?). Use 48 kHz."
                                      : "48 kHz is the sweet spot: full quality, and what video and streaming use.",
                    current > 50000.0 || current < 44100.0 ? theme::warn : theme::dim);

                auto available = device->getAvailableBufferSizes();
                auto size = device->getCurrentBufferSizeSamples();
                for (int i = 0; i < (int) std::size (bufferSizes); ++i)
                    buffer.setItemEnabled (i, available.contains (bufferSizes[i]));
                for (int i = 0; i < (int) std::size (bufferSizes); ++i)
                    if (bufferSizes[i] == size) buffer.setSelected (i);

                auto blockMs = 1000.0 * size / current;
                changed |= timingGroup.setDescription (bufferRow,
                    "Now " + String (size) + " samples (" + msText (blockMs) + " per block). Smaller means less delay while you sing "
                    "but more strain on the CPU. Record at 128, mix at 512-1024.");

                auto inMs  = 1000.0 * (device->getInputLatencyInSamples() + size) / current;
                auto outMs = 1000.0 * (device->getOutputLatencyInSamples() + size) / current;
                latency.setText (msText (inMs + outMs), dontSendNotification);
                auto total = inMs + outMs;
                latency.setColour (Label::textColourId, total <= 12.0 ? theme::good : total <= 25.0 ? theme::warn : theme::bad);
                changed |= timingGroup.setDescription (latencyRow,
                    "Round trip: in " + msText (inMs) + " + out " + msText (outMs) + ". Under about 12 ms feels instant when you "
                    "hear yourself; above 25 ms you'll notice an echo.");

                allowBluetooth.setToggleState (audioprefs::get().allowBluetoothInputs, dontSendNotification);
                if (changed) relayout();
            }

            ComboBox output, input, rate;
            Segmented buffer { { "32", "64", "128", "256", "512", "1024", "2048" } };
            Label latency;
            ToggleButton allowBluetooth;
            Group devGroup, timingGroup, btGroup;
            int outputRow = 0, inputRow = 0, rateRow = 0, bufferRow = 0, latencyRow = 0;
        };

        //======================================================================
        struct PerformancePage : public AudioPreferences::Page
        {
            struct Preset { const char* name; int buffer; int mode; };
            static constexpr Preset presets[] = { { "Recording", 128, 1 }, { "Balanced", 256, 1 }, { "Mixing & Mastering", 1024, 0 } };

            PerformancePage (AppContext& c, PropertiesFile& s)
                : Page (c, s, "Performance", "Tuned for this MacBook Pro's " + audioprefs::cpuName().trim()
                                             + " (" + String (audioprefs::physicalCores()) + " cores, "
                                             + String (audioprefs::logicalCores()) + " threads). Crackles mean the CPU missed a "
                                             "deadline: give it a bigger buffer or less work.")
            {
                cards.add (new PresetCard ("Recording",          "128 smp  ·  Responsive", "Sing with almost no delay. Turn TRACKING on too."));
                cards.add (new PresetCard ("Balanced",           "256 smp  ·  Responsive", "Editing and light mixing; a few vocal chains."));
                cards.add (new PresetCard ("Mixing & Mastering", "1024 smp  ·  Efficient", "Every plugin on, no crackles, less fan noise."));
                for (int i = 0; i < cards.size(); ++i)
                {
                    cards[i]->setClickingTogglesState (false);
                    cards[i]->onClick = [this, i] { applyPreset (i); };
                    cardRow.addAndMakeVisible (cards[i]);
                }
                cardRow.onResize = [this]
                {
                    auto r = cardRow.getLocalBounds();
                    auto w = (r.getWidth() - 2 * 10) / 3;
                    for (auto* card : cards) { card->setBounds (r.removeFromLeft (w)); r.removeFromLeft (10); }
                };

                threads.addItem ("Automatic (" + String (audioprefs::automaticAudioThreads()) + ")", 1);
                for (int n = 1; n <= audioprefs::logicalCores(); ++n)
                    threads.addItem (String (n) + (n == 1 ? " thread" : " threads"), n + 1);
                threads.onChange = [this]
                {
                    audioprefs::get().audioThreads = jmax (0, threads.getSelectedId() - 1);
                    savePrefs();
                    restart ("Audio threads: " + String (audioprefs::effectiveAudioThreads()));
                };

                mode.setTooltipFor (0, "Helper threads stay alert between blocks: steadiest at small buffers");
                mode.setTooltipFor (1, "Helper threads sleep between blocks: less heat and fan noise");
                mode.onChange = [this] (int i)
                {
                    audioprefs::get().threadMode = i == 0 ? 1 : 0;
                    savePrefs();
                    restart (i == 0 ? "Responsive processing" : "Efficient processing");
                };

                awake.onClick = [this]
                {
                    audioprefs::get().keepAudioAwake = awake.getToggleState();
                    savePrefs();
                };

                trackingBuffer.onChange = [this] (int i)
                {
                    audioprefs::get().trackingBuffer = trackingSizes[i];
                    savePrefs();
                    refresh();
                };

                for (auto ms : bypassChoices)
                    bypass.addItem (String (ms, roundToInt (ms * 10.0) % 10 != 0 ? 1 : 0) + " ms", roundToInt (ms * 10.0));
                bypass.onChange = [this]
                {
                    audioprefs::get().trackingBypassMs = bypass.getSelectedId() / 10.0;
                    savePrefs();
                };

                heading ("Quick setup");
                stack (cardRow, [] (int) { return 96; });

                heading ("Processing");
                threadsRow = processing.add ("Audio threads",
                    "How many CPU threads share the mix. Automatic leaves 2 cores free for Auto-Tune's and Waves' own threads "
                    "and the screen. More isn't faster: two hyperthreads share one core and slow each other down.", &threads, 200);
                processing.add ("Processing mode",
                    "Responsive keeps helper threads ready between blocks, best for recording at small buffers. "
                    "Efficient lets them sleep: cooler, quieter, best for mixing at 512 or more.", &mode, 240);
                processing.add ("Keep audio awake",
                    "Stops macOS App Nap from slowing KORD when it's in the background, like when you read lyrics in another app.",
                    &awake, 60);
                stackGroup (processing);

                heading ("Tracking Mode (the TRACKING button)");
                trackingBufferRow = tracking.add ("Buffer while tracking", {}, &trackingBuffer, 240);
                tracking.add ("Bypass plugins slower than",
                    "Lookahead limiters, linear-phase EQs and The God Particle delay what you hear. They're bypassed while "
                    "tracking and come back when you turn it off. The recording itself is never affected.", &bypass, 120);
                stackGroup (tracking);

                refresh();
            }

            void applyPreset (int i)
            {
                auto& p = presets[i];
                audioprefs::get().threadMode = p.mode;
                savePrefs();
                if (auto* device = devicesOf (ctx).getCurrentAudioDevice())
                    setBuffer (ctx, nearestBuffer (*device, p.buffer));
                restart (String (p.name) + " setup");
            }

            void restart (const String& what)
            {
                if (ctx.session.isRecording())
                {
                    ctx.showMessage (what + ": applies when recording stops and you press play.");
                    return;
                }
                ctx.session.restartPlayback();
                ctx.showMessage (what + " applied.");
                refresh();
            }

            void refresh() override
            {
                auto& prefs = audioprefs::get();
                threads.setSelectedId (prefs.audioThreads <= 0 ? 1 : jmin (prefs.audioThreads, audioprefs::logicalCores()) + 1, dontSendNotification);
                mode.setSelected (prefs.threadMode == 1 ? 0 : 1);
                awake.setToggleState (prefs.keepAudioAwake, dontSendNotification);

                bool changed = processing.setDescription (threadsRow,
                    "How many CPU threads share the mix (now " + String (audioprefs::effectiveAudioThreads()) + "). Automatic leaves "
                    "2 cores free for Auto-Tune's and Waves' own threads and the screen. More isn't faster: two hyperthreads "
                    "share one core and slow each other down.",
                    prefs.audioThreads > audioprefs::physicalCores() ? theme::warn : theme::dim);

                for (int i = 0; i < (int) std::size (trackingSizes); ++i)
                    if (trackingSizes[i] == prefs.trackingBuffer) trackingBuffer.setSelected (i);
                changed |= tracking.setDescription (trackingBufferRow,
                    prefs.trackingBuffer <= 64
                        ? "Very low. Fine with a light chain; with Auto-Tune and a full vocal chain it may crackle. 128 is safer."
                        : "128 is safe with a full vocal chain on this i9 (about 2.7 ms per block at 48 kHz).",
                    prefs.trackingBuffer <= 64 ? theme::warn : theme::dim);
                if (ctx.session.isTrackingMode())
                    changed |= tracking.setDescription (trackingBufferRow, "Tracking Mode is on now; changes apply the next time you turn it on.", theme::warn);

                bypass.setSelectedId (roundToInt (prefs.trackingBypassMs * 10.0), dontSendNotification);

                auto* device = devicesOf (ctx).getCurrentAudioDevice();
                auto size = device != nullptr ? device->getCurrentBufferSizeSamples() : 0;
                for (int i = 0; i < cards.size(); ++i)
                    cards[i]->setToggleState (device != nullptr && nearestBuffer (*device, presets[i].buffer) == size
                                                  && presets[i].mode == prefs.threadMode, dontSendNotification);
                if (changed) relayout();
            }

            struct CardRow : public Component
            {
                std::function<void()> onResize;
                void resized() override { if (onResize) onResize(); }
            };

            static constexpr int trackingSizes[] = { 32, 64, 128, 256 };
            static constexpr double bypassChoices[] = { 0.5, 1.0, 1.5, 3.0, 5.0, 10.0 };

            CardRow cardRow;
            OwnedArray<PresetCard> cards;
            ComboBox threads, bypass;
            Segmented mode { { "Responsive", "Efficient" } };
            Segmented trackingBuffer { { "32", "64", "128", "256" } };
            ToggleButton awake;
            Group processing, tracking;
            int threadsRow = 0, trackingBufferRow = 0;
        };

        //======================================================================
        struct TroubleshootPage : public AudioPreferences::Page
        {
            enum class Level { ok, notice, problem };

            struct Check
            {
                String title;
                std::function<std::pair<Level, String>()> evaluate;
                String fixLabel;
                std::function<bool()> canFix;   // only when the check isn't ok
                std::function<void()> fix;
                int row = 0;
                std::unique_ptr<TextButton> button;
            };

            TroubleshootPage (AppContext& c, PropertiesFile& s)
                : Page (c, s, "Troubleshoot", "Live checks for crackles, high CPU and latency. Green is fine; anything else "
                                              "comes with the reason and, where KORD can, a one-click fix.")
            {
                tiles.addAndMakeVisible (cpu);
                tiles.addAndMakeVisible (dropouts);
                tiles.addAndMakeVisible (latency);
                tiles.addAndMakeVisible (resetButton);
                resetButton.setButtonText ("Reset");
                resetButton.onClick = [this] { resetDropouts(); };
                tiles.onResize = [this]
                {
                    auto r = tiles.getLocalBounds();
                    auto w = (r.getWidth() - 20) / 3;
                    cpu.setBounds (r.removeFromLeft (w)); r.removeFromLeft (10);
                    dropouts.setBounds (r.removeFromLeft (w)); r.removeFromLeft (10);
                    latency.setBounds (r);
                    resetButton.setBounds (dropouts.getBounds().removeFromTop (34).removeFromRight (66).reduced (8, 6));
                };

                fixAll.setButtonText ("Fix everything I can");
                fixAll.onClick = [this]
                {
                    int fixed = 0;
                    for (auto* ch : checks)
                        if (ch->fix && ch->evaluate().first != Level::ok && ch->canFix())
                        {
                            ch->fix();
                            ++fixed;
                        }
                    ctx.showMessage (fixed == 0 ? "Nothing KORD can fix by itself right now." : "Applied " + String (fixed) + " fix(es).");
                    tick();
                };

                addChecks();
                heading ("Right now");
                stack (tiles, [] (int) { return 96; });
                heading ("Checks");
                stackGroup (checkGroup);
                gap (10);
                stack (fixAll, [] (int) { return 30; }, 200);

                heading ("Tips for this MacBook Pro");
                tips.setFont (theme::ui (13.0f));
                tips.setJustificationType (Justification::topLeft);
                tips.setBorderSize ({ 0, 4, 0, 0 });
                tips.setText (String (CharPointer_UTF8 (
                    "\xe2\x80\xa2 Keep it on the charger and on a hard surface. The i9 throttles hard when it's hot or on battery, "
                    "and that's the most common cause of crackles on this model.\n"
                    "\xe2\x80\xa2 Record at 128 with TRACKING on; mix at 512 or 1024.\n"
                    "\xe2\x80\xa2 Quit Chrome, video calls and other audio apps while recording.\n"
                    "\xe2\x80\xa2 Commit or freeze finished tracks with heavy plugins (Auto-Tune Pro, The God Particle).\n"
                    "\xe2\x80\xa2 Use 48 kHz. 96 kHz doubles the CPU load for no audible gain on vocals.\n"
                    "\xe2\x80\xa2 Plug the Scarlett straight into the Mac, not through a hub, if you hear clicks while the CPU is low.\n"
                    "\xe2\x80\xa2 Listen back on AirPods if you like, but record through the Scarlett.")), dontSendNotification);
                stack (tips, [this] (int w) { return textHeight (tips.getText(), tips.getFont(), w - 4) + 8; });

                resetDropouts();
                tick();
            }

            void resetDropouts()
            {
                auto* device = devicesOf (ctx).getCurrentAudioDevice();
                baselineDevice = device;
                baselineXRuns = device != nullptr ? device->getXRunCount() : 0;
                dropoutCount = 0;
                peakCpu = 0.0f;
                resetTime = Time::getCurrentTime();
                tick();
            }

            void addCheck (const String& title, std::function<std::pair<Level, String>()> evaluate,
                           const String& fixLabel = {}, std::function<void()> fix = {}, std::function<bool()> canFix = {})
            {
                auto* ch = checks.add (new Check());
                ch->title = title;
                ch->evaluate = std::move (evaluate);
                ch->fixLabel = fixLabel;
                ch->fix = std::move (fix);
                ch->canFix = canFix ? std::move (canFix) : [] { return true; };
                if (ch->fix)
                {
                    ch->button = std::make_unique<TextButton> (fixLabel);
                    ch->button->onClick = [this, ch] { ch->fix(); tick(); };
                }
                ch->row = checkGroup.add (title, {}, ch->button.get(), ch->button != nullptr ? 150 : 0);
            }

            void addChecks()
            {
                checkGroup.dotted = true;

                addCheck ("Power", []
                {
                    if (audioprefs::isOnBattery())
                        return std::pair { Level::problem, String ("On battery. macOS slows the i9 down to save power, which causes crackles. Plug in the charger.") };
                    return std::pair { Level::ok, String ("Charger connected.") };
                });

                addCheck ("Low Power Mode", []
                {
                    if (audioprefs::isLowPowerMode())
                        return std::pair { Level::problem, String ("On. It caps the CPU speed. Turn it off in System Settings > Battery.") };
                    return std::pair { Level::ok, String ("Off.") };
                }, "Open Settings", [] { URL ("x-apple.systempreferences:com.apple.preference.battery").launchInDefaultBrowser(); });

                addCheck ("Temperature", []
                {
                    switch (audioprefs::thermalState())
                    {
                        case 0:  return std::pair { Level::ok, String ("Normal.") };
                        case 1:  return std::pair { Level::notice, String ("Warm. Fine for now; keep the vents free.") };
                        default: return std::pair { Level::problem, String ("Hot: macOS is slowing the CPU down. Switch to Efficient mode, raise the buffer, "
                                                                            "and keep the Mac on a hard surface (not a bed or your lap).") };
                    }
                }, "Cool it down", [this]
                {
                    audioprefs::get().threadMode = 0;
                    savePrefs();
                    if (auto* d = devicesOf (ctx).getCurrentAudioDevice(); d != nullptr && ! ctx.session.isRecording()
                         && d->getCurrentBufferSizeSamples() < 512)
                        setBuffer (ctx, nearestBuffer (*d, 512));
                    if (! ctx.session.isRecording()) ctx.session.restartPlayback();
                });

                addCheck ("Dropouts", [this]
                {
                    if (dropoutCount == 0)
                        return std::pair { Level::ok, String ("None since " + resetTime.toString (false, true, false) + ".") };
                    return std::pair { Level::problem, String (dropoutCount) + (dropoutCount == 1 ? " dropout" : " dropouts")
                                       + ": the CPU missed a deadline and you heard a click. A bigger buffer gives it more time." };
                }, "Bigger buffer", [this]
                {
                    if (auto* d = devicesOf (ctx).getCurrentAudioDevice())
                        setBuffer (ctx, nearestBuffer (*d, d->getCurrentBufferSizeSamples() * 2));
                    resetDropouts();
                }, [this]
                {
                    auto* d = devicesOf (ctx).getCurrentAudioDevice();
                    return d != nullptr && ! ctx.session.isRecording() && nearestBuffer (*d, d->getCurrentBufferSizeSamples() * 2) > d->getCurrentBufferSizeSamples();
                });

                addCheck ("CPU load", [this]
                {
                    auto pct = roundToInt (peakCpu * 100.0f);
                    if (peakCpu < 0.6f)  return std::pair { Level::ok, String ("Peak " + String (pct) + "%. Plenty of headroom.") };
                    if (peakCpu < 0.85f) return std::pair { Level::notice, String ("Peak " + String (pct) + "%. Getting busy: freeze or commit heavy tracks, or raise the buffer.") };
                    return std::pair { Level::problem, String ("Peak " + String (pct) + "%. Too close to the limit: raise the buffer, or commit tracks with heavy plugins.") };
                });

                addCheck ("Bluetooth", [this]
                {
                    auto setup = devicesOf (ctx).getAudioDeviceSetup();
                    if (audioprefs::isBluetooth (setup.inputDeviceName))
                        return std::pair { Level::problem, String ("Recording from a Bluetooth mic: low quality (16 kHz) and a long delay. Use the Scarlett.") };
                    if (audioprefs::isBluetooth (setup.outputDeviceName))
                        return std::pair { Level::notice, String ("Listening on Bluetooth adds 150-250 ms of delay. Fine for playback, not for recording.") };
                    return std::pair { Level::ok, String ("Not in use.") };
                }, "Use Scarlett", [this] { useInterfaceForBoth(); }, [this] { return interfaceName().isNotEmpty(); });

                addCheck ("Devices", [this]
                {
                    auto setup = devicesOf (ctx).getAudioDeviceSetup();
                    if (setup.outputDeviceName.isEmpty())
                        return std::pair { Level::problem, String ("No output device is open.") };
                    if (setup.inputDeviceName.isEmpty())
                        return std::pair { Level::notice, String ("No input device, so you can't record.") };
                    if (setup.inputDeviceName != setup.outputDeviceName)
                        return std::pair { Level::notice, String ("Input and output are different devices; their clocks drift and can click.") };
                    return std::pair { Level::ok, String (setup.outputDeviceName + " for input and output.") };
                }, "Use Scarlett", [this] { useInterfaceForBoth(); }, [this] { return interfaceName().isNotEmpty(); });

                addCheck ("Sample rate", [this]
                {
                    auto* d = devicesOf (ctx).getCurrentAudioDevice();
                    if (d == nullptr) return std::pair { Level::notice, String ("No device.") };
                    auto r = d->getCurrentSampleRate();
                    auto text = String (r / 1000.0, 1) + " kHz";
                    if (r > 50000.0)  return std::pair { Level::notice, text + ": double the CPU work of 48 kHz." };
                    if (r < 44100.0)  return std::pair { Level::problem, text + ": too low for music." };
                    return std::pair { Level::ok, text + "." };
                }, "Use 48 kHz", [this] { changeSetup (ctx, [] (auto& st) { st.sampleRate = 48000.0; }); }, [this]
                {
                    auto* d = devicesOf (ctx).getCurrentAudioDevice();
                    return d != nullptr && d->getAvailableSampleRates().contains (48000.0) && ! ctx.session.isRecording();
                });

                addCheck ("Audio threads", []
                {
                    auto n = audioprefs::effectiveAudioThreads();
                    if (audioprefs::get().audioThreads > audioprefs::physicalCores())
                        return std::pair { Level::notice, String (n) + " threads is more than the " + String (audioprefs::physicalCores())
                                           + " real cores; hyperthreads fight over them. Automatic is better." };
                    return std::pair { Level::ok, String (n) + " threads (of " + String (audioprefs::logicalCores()) + ")." };
                }, "Automatic", [this]
                {
                    audioprefs::get().audioThreads = 0;
                    savePrefs();
                    if (! ctx.session.isRecording()) ctx.session.restartPlayback();
                });
            }

            String interfaceName() const
            {
                if (auto* type = devicesOf (ctx).getCurrentDeviceTypeObject())
                {
                    auto ins = type->getDeviceNames (true), outs = type->getDeviceNames (false);
                    for (auto& n : outs)
                        if (n.containsIgnoreCase ("Scarlett") && ins.contains (n))
                            return n;
                }
                return {};
            }

            void useInterfaceForBoth()
            {
                auto name = interfaceName();
                if (name.isEmpty()) return;
                changeSetup (ctx, [name] (auto& st)
                {
                    st.outputDeviceName = st.inputDeviceName = name;
                    st.useDefaultInputChannels = st.useDefaultOutputChannels = true;
                });
            }

            void tick() override
            {
                auto& dm = devicesOf (ctx);
                auto* device = dm.getCurrentAudioDevice();

                // CPU: show the live value, judge by a slowly falling peak
                auto load = (float) ctx.engine.getDeviceManager().getCpuUsage();
                peakCpu = jmax (load, peakCpu * 0.985f);
                cpu.set (String (roundToInt (load * 100.0f)) + "%", "peak " + String (roundToInt (peakCpu * 100.0f)) + "%", load,
                         load < 0.6f ? theme::good : load < 0.85f ? theme::warn : theme::bad);

                if (device != baselineDevice)
                {
                    baselineDevice = device;
                    baselineXRuns = device != nullptr ? device->getXRunCount() : 0;
                }
                if (device != nullptr)
                {
                    auto x = device->getXRunCount();
                    if (x > baselineXRuns) dropoutCount += x - baselineXRuns;
                    baselineXRuns = x;
                }
                dropouts.set (String (dropoutCount), "since " + resetTime.toString (false, true, false), -1.0f,
                              dropoutCount == 0 ? theme::good : theme::bad);

                if (device != nullptr)
                {
                    auto r = device->getCurrentSampleRate();
                    auto size = device->getCurrentBufferSizeSamples();
                    auto total = 1000.0 * (device->getInputLatencyInSamples() + device->getOutputLatencyInSamples() + 2 * size) / r;
                    latency.set (msText (total), String (size) + " smp at " + String (r / 1000.0, 1) + " kHz", -1.0f,
                                 total <= 12.0 ? theme::good : total <= 25.0 ? theme::warn : theme::bad);
                }
                else
                {
                    latency.set ("-", "no device", -1.0f, theme::dim);
                }

                bool changed = false;
                for (auto* ch : checks)
                {
                    auto [level, text] = ch->evaluate();
                    auto colour = level == Level::ok ? theme::good : level == Level::notice ? theme::warn : theme::bad;
                    checkGroup.setDot (ch->row, colour);
                    changed |= checkGroup.setDescription (ch->row, text, level == Level::ok ? theme::dim : colour.interpolatedWith (theme::text, 0.35f));
                    if (ch->button != nullptr)
                        ch->button->setVisible (level != Level::ok && ch->canFix());
                }
                if (changed) relayout();
            }

            struct Tiles : public Component
            {
                std::function<void()> onResize;
                void resized() override { if (onResize) onResize(); }
            };

            Tiles tiles;
            StatTile cpu { "CPU" }, dropouts { "Dropouts" }, latency { "Round-trip latency" };
            TextButton resetButton, fixAll;
            Group checkGroup;
            Label tips;
            OwnedArray<Check> checks;

            AudioIODevice* baselineDevice = nullptr;
            int baselineXRuns = 0, dropoutCount = 0;
            float peakCpu = 0.0f;
            Time resetTime;
        };
    }

    //==========================================================================
    AudioPreferences::AudioPreferences (AppContext& c, PropertiesFile& s) : ctx (c), settings (s)
    {
        const char* names[] = { "Devices", "Performance", "Troubleshoot" };
        for (int i = 0; i < 3; ++i)
        {
            auto* b = sectionButtons.add (new SectionButton (names[i], i));
            b->onClick = [this, i] { showSection (i); };
            addAndMakeVisible (b);
        }

        pages.add (new DevicesPage (ctx, settings));
        pages.add (new PerformancePage (ctx, settings));
        pages.add (new TroubleshootPage (ctx, settings));
        for (auto* p : pages)
            p->onLayoutChanged = [this] { resized(); };

        viewport.setScrollBarsShown (true, false);
        viewport.setScrollBarThickness (8);
        addAndMakeVisible (viewport);

        devicesOf (ctx).addChangeListener (this);
        ctx.session.addChangeListener (this);
        showSection (settings.getIntValue ("audioPrefsSection", devices));
        startTimerHz (4);
        setSize (900, 660);
    }

    AudioPreferences::~AudioPreferences()
    {
        devicesOf (ctx).removeChangeListener (this);
        ctx.session.removeChangeListener (this);
        viewport.setViewedComponent (nullptr, false);
    }

    void AudioPreferences::showSection (int s)
    {
        s = jlimit (0, pages.size() - 1, s);
        current = s;
        settings.setValue ("audioPrefsSection", s);
        for (int i = 0; i < sectionButtons.size(); ++i)
            sectionButtons[i]->setToggleState (i == s, dontSendNotification);
        pages[s]->refresh();
        viewport.setViewedComponent (pages[s], false);
        viewport.setViewPosition (0, 0);
        resized();
    }

    void AudioPreferences::changeListenerCallback (ChangeBroadcaster* source)
    {
        // Device changes rebuild the lists; session changes only matter for the Tracking Mode note.
        if (current >= 0 && (source == &devicesOf (ctx) || current == performance))
            pages[current]->refresh();
    }

    void AudioPreferences::timerCallback()
    {
        // Troubleshoot always counts dropouts and CPU (even while hidden), so the numbers are true.
        pages[troubleshoot]->tick();
        if (current >= 0 && current != troubleshoot) pages[current]->tick();
    }

    void AudioPreferences::paint (Graphics& g)
    {
        g.fillAll (theme::bg);
        auto side = getLocalBounds().removeFromLeft (sidebarWidth);
        g.setColour (theme::panel);
        g.fillRect (side);
        g.setColour (theme::line);
        g.fillRect (side.removeFromRight (1));

        auto info = getLocalBounds().removeFromLeft (sidebarWidth).removeFromBottom (70).reduced (16, 10);
        g.setColour (theme::dim);
        g.setFont (theme::ui (11.0f));
        g.drawFittedText (audioprefs::cpuName().trim() + "\n" + String (audioprefs::physicalCores()) + " cores, "
                          + String (audioprefs::logicalCores()) + " threads", info, Justification::bottomLeft, 4);
    }

    void AudioPreferences::resized()
    {
        auto r = getLocalBounds();
        auto side = r.removeFromLeft (sidebarWidth);
        side.removeFromTop (18);
        for (auto* b : sectionButtons)
            b->setBounds (side.removeFromTop (38));

        viewport.setBounds (r);
        if (current >= 0)
        {
            auto w = r.getWidth() - (viewport.isVerticalScrollBarShown() ? viewport.getScrollBarThickness() : 0);
            pages[current]->setSize (w, pages[current]->idealHeight (w));
        }
    }

    //==========================================================================
    AudioPreferencesWindow::AudioPreferencesWindow (AppContext& c, PropertiesFile& s, std::function<void()> close)
        : DocumentWindow ("Audio Preferences", theme::bg, DocumentWindow::closeButton), onClose (std::move (close))
    {
        prefs = new AudioPreferences (c, s);
        setUsingNativeTitleBar (true);
        setContentOwned (prefs, true);
        setResizable (true, false);
        setResizeLimits (760, 480, 1400, 1400);
        centreWithSize (getWidth(), getHeight());
    }
}
