// KORD's side of the Analog DSP Pack (external/analog-dsp-pack, by becauseofreasons, GPL version 3): registers its
// 14 devices as KRD plugins. The mapping of the parameters follows the pack's own adapters/kord/KordAnalogPack.cpp;
// the hardware fronts, the draggable EQ bands, the starting levels and the presets in extraPresets() are KORD's.

#include "KordRegistry.h"
#include "KordUI.h"
#include "KordViews.h"
#include "SignatureViews.h"

#include "analogpack/AnalogPack.h"

namespace kord
{
    using namespace juce;

    namespace analog
    {
        String utf8 (const std::string& s)   { return String::fromUTF8 (s.c_str(), (int) s.size()); }

        // How each device looks: the metal, the print on it, its accent, and the meter's face.
        struct Look
        {
            const char* id;
            uint32 plate, ink, accent, face;
            enum Meter { needle, leds, curve } meter;
        };

        const Look& lookOf (const std::string& id)
        {
            static const Look looks[] = {
                { "re76",        0xff1d1f24, 0xffe8eaee, 0xff8fb7ff, 0xfff4ead0, Look::needle },
                { "re78",        0xffb9bcc2, 0xff1c1d20, 0xffb9a5ff, 0xffe6e9f5, Look::needle },
                { "lacomp",      0xffcfc8b6, 0xff24211b, 0xffffd27a, 0xffffe3a0, Look::needle },
                { "vmcomp",      0xff4c5a4a, 0xfff0ead8, 0xffff9d66, 0xfff3dfb4, Look::needle },
                { "vmlimit",     0xff5b3532, 0xfff3e6d8, 0xffff7a66, 0xffffd9b8, Look::needle },
                { "comp3630",    0xff16181a, 0xffd7dde0, 0xff66d9c2, 0xff000000, Look::leds },
                { "tubeeq",      0xff2f5d8c, 0xfff2f6fb, 0xff7ab8ff, 0, Look::curve },
                { "classa73",    0xff4a5660, 0xffe9eef2, 0xffe0826a, 0, Look::curve },
                { "classa81",    0xff39444d, 0xffe3ecf2, 0xff6fc0c9, 0, Look::curve },
                { "consolee02",  0xff4b3a2d, 0xfff3e8da, 0xffd9a56b, 0, Look::curve },
                { "consolee242", 0xff222326, 0xfff0f1f4, 0xffc8ced9, 0, Look::curve },
                { "consoleg292", 0xff5a5560, 0xfff6eef4, 0xffe28fc8, 0, Look::curve },
                { "discrete550", 0xff101216, 0xffdfe9f5, 0xff6fc3ff, 0, Look::curve },
                { "console32",   0xff55604f, 0xffeff3e8, 0xff9ad07a, 0, Look::curve },
            };
            for (auto& l : looks)
                if (id == l.id) return l;
            return looks[0];
        }

        const analogpack::DeviceInfo& infoOf (const std::string& id)
        {
            for (auto& d : analogpack::devices())
                if (d.id == id) return d;
            jassertfalse;
            return analogpack::devices().front();
        }

        bool isConsoleEq (const std::string& id)   { return infoOf (id).category == "EQ" && id != "tubeeq"; }

        KordProcessor::Options optionsFor (const std::string& id)
        {
            KordProcessor::Options o;
            o.inputTrim = o.outputTrim = o.mix = isConsoleEq (id);   // the outboard devices bring their own
            o.sidechain = id == "comp3630";
            return o;
        }

        // The devices start with their knobs where the hardware's usually are, which turns a vocal down by
        // 4 to 12 dB. KORD starts them at about the level that went in.
        const char* startValue (const std::string& device, const std::string& param)
        {
            struct Start { const char *device, *param, *text; };
            static const Start starts[] = {
                { "re76", "output", "-12 dB" },
                { "re78", "output_a", "-14 dB" }, { "re78", "output_b", "-14 dB" },
                { "lacomp", "gain", "61" },
                { "vmcomp", "output", "-6 dB" },
                { "vmlimit", "output", "-7 dB" },
                { "comp3630", "gain", "+5.5 dB" },
            };
            for (auto& s : starts)
                if (device == s.device && param == s.param) return s.text;
            return nullptr;
        }

        // For the devices that come without presets: "param=text; param=text".
        struct ExtraPreset { const char *device, *name, *values; };
        const std::vector<ExtraPreset>& extraPresets()
        {
            static const std::vector<ExtraPreset> list {
                { "vmlimit", "Vocal: gentle tube limiting",      "input=-14 dB; output=-6 dB; attack=5; release=5" },
                { "vmlimit", "Drums: fat and squashed (50%)",    "input=-4 dB; output=-12 dB; attack=5; release=6; mix=50" },
                { "vmlimit", "Mix bus: a little tube glue",      "input=-16 dB; output=-3 dB; attack=2; release=3" },
                { "comp3630", "Vocal: fast rap compression",     "threshold=-28 dB; ratio=4; attack=1 ms; release=60 ms; gain=6 dB; softknee=Soft" },
                { "comp3630", "Drums: hard pump",                "threshold=-32 dB; ratio=8; attack=0.3 ms; release=120 ms; gain=9 dB; peak=Peak" },
                { "comp3630", "Mix bus: French house pump",      "threshold=-30 dB; ratio=10; attack=0.1 ms; release=200 ms; gain=8 dB" },
                { "classa73", "Vocal: warm and airy",            "hpFreq=80 Hz; hfGain=4 dB; mfFreq=3.2 kHz; mfGain=2 dB; lfFreq=110 Hz; lfGain=1.5 dB" },
                { "classa73", "Vocal: thick preamp drive",       "trim=+15 dB; hpFreq=80 Hz; hfGain=2 dB; out=-12" },
                { "classa73", "808 & Bass: big low end",         "lfFreq=60 Hz; lfGain=5 dB; mfFreq=700 Hz; mfGain=-3 dB" },
                { "classa73", "Drums: snare body and snap",      "hpFreq=80 Hz; lfFreq=220 Hz; lfGain=3 dB; mfFreq=4.8 kHz; mfGain=4 dB; hfGain=2 dB" },
                { "classa81", "Vocal: clear mids",               "hpFreq=82 Hz; lmFreq=330 Hz; lmGain=-3 dB; hmFreq=3.3 kHz; hmGain=2.5 dB; hfFreq=10 kHz; hfGain=3 dB" },
                { "classa81", "Vocal: take out the box",         "hpFreq=82 Hz; lmFreq=470 Hz; lmHiQ=on; lmGain=-5 dB" },
                { "classa81", "Instruments: guitar in its place", "hpFreq=150 Hz; lmFreq=270 Hz; lmGain=-2 dB; hmFreq=2.7 kHz; hmGain=3 dB; lpFreq=12 kHz" },
                { "consolee02", "Vocal: rap upfront",            "hp=90 Hz; lmfFreq=350 Hz; lmfGain=-3 dB; hmfFreq=3.5 kHz; hmfGain=3 dB; hfFreq=9 kHz; hfGain=2.5 dB" },
                { "consolee02", "Drums: kick punch",             "lfFreq=60 Hz; lfGain=4 dB; lfBell=on; lmfFreq=350 Hz; lmfGain=-5 dB; hmfFreq=4 kHz; hmfGain=4 dB" },
                { "consolee02", "808 & Bass: tight",             "hp=30 Hz; lfFreq=60 Hz; lfGain=2 dB; lmfFreq=280 Hz; lmfGain=-3 dB" },
                { "consolee242", "Vocal: modern and crisp",      "hp=100 Hz; lmfFreq=300 Hz; lmfGain=-3 dB; hmfFreq=4.5 kHz; hmfGain=2 dB; hfFreq=12 kHz; hfGain=4 dB" },
                { "consolee242", "Vocal: backing vocals thin",   "hp=250 Hz; lmfFreq=500 Hz; lmfGain=-3 dB; hfFreq=10 kHz; hfGain=3 dB" },
                { "consolee242", "Drums: snare crack",           "hp=90 Hz; lfFreq=200 Hz; lfGain=3 dB; lfBell=on; lmfFreq=700 Hz; lmfGain=-3 dB; hmfFreq=5 kHz; hmfGain=4 dB" },
                { "consoleg292", "Mix bus: smooth smile",        "lfFreq=80 Hz; lfGain=1.5 dB; hfFreq=12 kHz; hfGain=2 dB" },
                { "consoleg292", "Vocal: silky top",             "hp=80 Hz; lmfFreq=300 Hz; lmfGain=-2 dB; hfFreq=14 kHz; hfGain=4 dB" },
                { "consoleg292", "Mix bus: room for the vocal",  "hmfFreq=2.6 kHz; hmfGain=-2 dB; hmfQ=Q 0.8" },
                { "discrete550", "Drums: punchy kick",           "lfFreq=50 Hz; lfGain=4 dB; mfFreq=3.00 kHz; mfGain=4 dB; hfFreq=5.00 kHz; hfGain=2 dB" },
                { "discrete550", "Vocal: aggressive presence",   "lfFreq=200 Hz; lfGain=-2 dB; mfFreq=3.00 kHz; mfGain=4 dB; hfFreq=12.5 kHz; hfGain=4 dB; hfShelf=on" },
                { "discrete550", "Instruments: guitar bite",     "lfFreq=200 Hz; lfGain=-2 dB; mfFreq=1.50 kHz; mfGain=2 dB; hfFreq=5.00 kHz; hfGain=4 dB" },
                { "console32", "Vocal: British sheen",           "filter=on; hp=90 Hz; loMidFreq=400 Hz; loMidGain=-3 dB; hiMidFreq=3 kHz; hiMidGain=2 dB; hiFreq=9 kHz; hiGain=3 dB" },
                { "console32", "Lo-fi: small radio",             "filter=on; hp=500 Hz; lp=3.5 kHz; hiMidFreq=1.5 kHz; hiMidGain=6 dB" },
                { "console32", "808 & Bass: round",              "loFreq=80 Hz; loGain=3 dB; loMidFreq=300 Hz; loMidGain=-2 dB" },
            };
            return list;
        }

        // "4.13 kHz" -> 4130, "-3.0 dB" -> -3. False for words ("off").
        bool number (const String& shown, float& out)
        {
            auto t = shown.trim();
            if (! t.containsAnyOf ("0123456789")) return false;
            out = t.retainCharacters ("+-.0123456789").getFloatValue() * (t.containsIgnoreCase ("k") ? 1000.0f : 1.0f);
            return true;
        }
    }

    //==========================================================================
    // A continuous control, 0..1, whose text comes from the device ("-12.0 dB", "4.13 kHz", "off").
    class AnalogParameter final : public RangedAudioParameter
    {
    public:
        AnalogParameter (const ParameterID& pid, const String& title, std::shared_ptr<analogpack::Device> d, int i, float start)
            : RangedAudioParameter (pid, title), device (std::move (d)), index (i), def (start), current (start) {}

        const NormalisableRange<float>& getNormalisableRange() const override   { return range; }
        float getValue() const override          { return current.load (std::memory_order_relaxed); }
        void setValue (float v) override         { current.store (jlimit (0.0f, 1.0f, v), std::memory_order_relaxed); }
        float getDefaultValue() const override   { return def; }
        String getText (float v, int maxLength) const override
        {
            auto t = analog::utf8 (device->text (index, v));
            return maxLength > 0 ? t.substring (0, maxLength) : t;
        }
        float getValueForText (const String& t) const override
        {
            float v = def;
            return device->parse (index, t.trim().toStdString(), v) ? v : getValue();
        }

    private:
        NormalisableRange<float> range { 0.0f, 1.0f };
        std::shared_ptr<analogpack::Device> device;
        int index;
        float def;
        std::atomic<float> current;
    };

    class AnalogDevice final : public KordProcessor
    {
    public:
        explicit AnalogDevice (const std::string& id)
            : KordProcessor ("KRD - " + analog::utf8 (analog::infoOf (id).name), analog::optionsFor (id)),
              deviceId (id), device (analogpack::create (id)) {}

        String tagline() const override   { return analog::utf8 (analog::infoOf (deviceId).description); }
        Colour accent() const override    { return Colour (analog::lookOf (deviceId).accent); }
        AudioProcessorEditor* createEditor() override;

        Array<std::pair<String, std::function<void (KordProcessor&)>>> factoryPresets() override
        {
            Array<std::pair<String, std::function<void (KordProcessor&)>>> list;
            for (auto& preset : device->presets())
                list.add ({ preset.group.empty() ? analog::utf8 (preset.name) : analog::utf8 (preset.group + ": " + preset.name),
                            [values = preset.values] (KordProcessor& p)
                            {
                                if (auto* self = dynamic_cast<AnalogDevice*> (&p)) self->apply (values);
                            } });
            for (auto& extra : analog::extraPresets())
                if (deviceId == extra.device)
                    list.add ({ extra.name, [values = String (extra.values)] (KordProcessor& p)
                                {
                                    if (auto* self = dynamic_cast<AnalogDevice*> (&p)) self->applyText (values);
                                } });
            return list;
        }

        // The magnitude response in dB for a list of frequencies (message thread). False: no curve.
        bool response (const std::vector<double>& hz, std::vector<double>& db) const
        {
            pushParameters();
            db.resize (hz.size());
            return device->response (hz.data(), db.data(), (int) hz.size());
        }

        const std::string deviceId;
        const analogpack::Device& hardware() const   { return *device; }

        // Every setting as "param=text"; anything that can't be read is returned (for the tests).
        StringArray applyText (const String& values)
        {
            StringArray problems;
            for (auto& token : StringArray::fromTokens (values, ";", {}))
            {
                auto id = token.upToFirstOccurrenceOf ("=", false, false).trim();
                auto text = token.fromFirstOccurrenceOf ("=", false, false).trim();
                auto* p = param (id.toRawUTF8());
                if (p == nullptr) { problems.add (id); continue; }
                auto index = device->indexOf (id.toStdString());
                float v = 0;
                if (index < 0) v = p->convertTo0to1 (text.getFloatValue());             // KORD's own trims and mix
                else if (! device->parse (index, text.toStdString(), v)) { problems.add (token.trim()); continue; }
                p->setValueNotifyingHost (v);
            }
            return problems;
        }

    protected:
        void addParameters (Layout& layout) override
        {
            auto& infos = device->params();
            for (int i = 0; i < (int) infos.size(); ++i)
            {
                auto& info = infos[(size_t) i];
                if (info.display) continue;      // only moves the needle of the original panel
                const ParameterID pid { analog::utf8 (info.id), 1 };
                const auto title = analog::utf8 (info.name);
                auto start = info.def;
                if (auto* text = analog::startValue (deviceId, info.id)) device->parse (i, text, start);

                if (info.steps >= 2)
                {
                    StringArray texts;
                    for (int s = 0; s < info.steps; ++s)
                        texts.add (analog::utf8 (device->text (i, (float) s / (float) (info.steps - 1))));
                    if (info.steps == 2 && texts[0].equalsIgnoreCase ("off") && texts[1].equalsIgnoreCase ("on"))
                        layout.add (std::make_unique<AudioParameterBool> (pid, title, start > 0.5f));
                    else
                        layout.add (std::make_unique<AudioParameterChoice> (pid, title, texts, roundToInt (start * (float) (info.steps - 1))));
                }
                else
                    layout.add (std::make_unique<AnalogParameter> (pid, title, device, i, start));
            }
        }

        void prepare (double rate, int block, int) override
        {
            bindParameters();
            pushParameters();
            device->prepare (rate, block);
            setLatencySamples (device->latencySamples());
        }

        void process (AudioBuffer<float>& b, int n) override
        {
            pushParameters();
            const float* key[2] = { sidechainL, sidechainR != nullptr ? sidechainR : sidechainL };
            auto useKey = device->hasSidechain() && sidechainHasSignal && sidechainL != nullptr;
            device->process (b.getArrayOfWritePointers(), b.getNumChannels(), n, useKey ? key : nullptr);
            if (device->hasGainReduction()) reportGainReduction (device->gainReductionDb());
        }

        double tailSeconds() const override   { return device->tailSeconds(); }

    private:
        struct Bound
        {
            int index = 0;
            float scale = 1.0f;                      // choices report their position: 1 / (steps - 1)
            std::atomic<float>* source = nullptr;
        };
        std::shared_ptr<analogpack::Device> device;
        std::vector<Bound> bound;   // filled once, before the first sound or window; then only read

        friend AudioProcessorEditor* createAnalogEditor (AnalogDevice&);
        void bindParameters()
        {
            if (! bound.empty()) return;
            auto& infos = device->params();
            for (int i = 0; i < (int) infos.size(); ++i)
                if (auto* source = params().getRawParameterValue (analog::utf8 (infos[(size_t) i].id)))
                    bound.push_back ({ i, infos[(size_t) i].steps > 2 ? 1.0f / (float) (infos[(size_t) i].steps - 1) : 1.0f, source });
        }

        // KORD's parameters are the truth, the device follows. No locks, no allocation.
        void pushParameters() const
        {
            for (auto& b : bound)
                device->set (b.index, b.source->load (std::memory_order_relaxed) * b.scale);
        }

        void apply (const std::vector<float>& values)
        {
            auto& infos = device->params();
            for (size_t i = 0; i < infos.size() && i < values.size(); ++i)
                if (auto* p = param (infos[i].id.c_str()))
                    p->setValueNotifyingHost (values[i]);
        }
    };

    //==========================================================================
    // The front of the unit: brushed metal in the device's own colour, screws and its name; and in it a needle
    // meter or LED ladder with the last seconds beside it, or the EQ curve with a dot to drag for every band.
    class AnalogFront final : public Component, public ui::Tickable, private ui::ParamDrag, public SettableTooltipClient
    {
    public:
        explicit AnalogFront (AnalogDevice& d)
            : ParamDrag (d), dev (d), look (analog::lookOf (d.deviceId)), history (d)
        {
            if (look.meter == analog::Look::curve)
            {
                for (int i = 0; i <= 240; ++i) hz.push_back (20.0 * std::pow (1000.0, i / 240.0));
                findBands();
                if (! bands.empty()) setTooltip ("Drag a dot: sideways for the frequency, up and down for the gain. Double-click it for 0 dB.");
            }
            else
            {
                addAndMakeVisible (history);
                if (look.meter == analog::Look::needle)
                {
                    vu.face = Colour (look.face);
                    vu.brand = analog::utf8 (analog::infoOf (d.deviceId).name).toUpperCase();
                    addAndMakeVisible (vu);
                }
            }
        }

        void tick() override
        {
            if (look.meter == analog::Look::curve)
            {
                spectrum.update (dev.postTap, dev.getSampleRateSafe(), 0.8f);
                float now = 0;
                for (auto* p : dev.getParameters()) now = now * 1.37f + p->getValue();
                if (db.empty() || now != shownSettings || dev.getSampleRateSafe() != shownRate)
                {
                    shownSettings = now;
                    shownRate = dev.getSampleRateSafe();
                    dev.response (hz, db);
                }
                repaint();
                return;
            }
            history.tick();
            auto gr = dev.gainReductionDb.load();
            vu.advance (gr);
            vu.repaint();
            ledDb = gr > ledDb ? gr : ledDb + (gr - ledDb) * 0.2f;
            if (look.meter == analog::Look::leds) repaint (meterArea().toNearestInt());
        }

        void resized() override
        {
            if (look.meter == analog::Look::curve) return;
            vu.setBounds (meterArea().toNearestInt());
            history.setBounds (screen().withTrimmedLeft (meterArea().getWidth() + 14.0f).toNearestInt());
        }

        void paint (Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();
            Colour plate (look.plate), ink (look.ink);
            g.setGradientFill (ColourGradient (plate.brighter (0.16f), 0.0f, r.getY(), plate.darker (0.28f), 0.0f, r.getBottom(), false));
            g.fillRoundedRectangle (r, 8.0f);
            g.saveState();
            g.reduceClipRegion (r.toNearestInt());
            Random grain (7);
            for (float y = r.getY() + 1.0f; y < r.getBottom(); y += 2.0f)
            {
                g.setColour ((grain.nextBool() ? Colours::white : Colours::black).withAlpha (0.012f + 0.02f * grain.nextFloat()));
                g.drawHorizontalLine ((int) y, r.getX(), r.getRight());
            }
            g.restoreState();
            g.setColour (Colours::white.withAlpha (0.16f));
            g.drawHorizontalLine ((int) r.getY() + 1, r.getX() + 8.0f, r.getRight() - 8.0f);
            g.setColour (Colours::black.withAlpha (0.7f));
            g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, 1.0f);
            for (auto c : { Point<float> (13, 13), Point<float> (r.getWidth() - 13, 13),
                            Point<float> (13, r.getHeight() - 13), Point<float> (r.getWidth() - 13, r.getHeight() - 13) })
                ui::drawScrew (g, c, 5.0f);

            auto top = r.reduced (32.0f, 0.0f).removeFromTop (32.0f);
            g.setColour (ink);
            g.setFont (ui::font (15.0f, true).withExtraKerningFactor (0.12f));
            g.drawText (analog::utf8 (analog::infoOf (dev.deviceId).name).toUpperCase(), top, Justification::centredLeft);
            g.setColour (ink.withAlpha (0.65f));
            g.setFont (ui::font (10.5f, true));
            g.drawText (look.meter == analog::Look::curve && ! bands.empty() ? "DRAG A DOT TO TURN ITS BAND" : "CALCULATED FROM THE CIRCUIT", top, Justification::centredRight);
            g.setColour (Colour (look.accent));
            g.fillRect (r.reduced (32.0f, 0.0f).withY (31.0f).withHeight (1.5f));

            if (look.meter == analog::Look::curve) paintCurve (g);
            else if (look.meter == analog::Look::leds) paintLeds (g);
        }

        void mouseMove (const MouseEvent& e) override
        {
            auto h = bandAt (e.position);
            if (h != hover) { hover = h; repaint(); }
            setMouseCursor (h >= 0 ? MouseCursor::DraggingHandCursor : MouseCursor::NormalCursor);
        }
        void mouseExit (const MouseEvent&) override   { hover = -1; repaint(); }
        void mouseDown (const MouseEvent& e) override
        {
            dragging = bandAt (e.position);
            if (dragging < 0) return;
            auto& b = bands[(size_t) dragging];
            grab = dot (b) - e.position;
            begin (b.gain.toRawUTF8());
            if (b.freq.isNotEmpty()) begin (b.freq.toRawUTF8());
        }
        void mouseDrag (const MouseEvent& e) override
        {
            if (dragging < 0) return;
            auto& b = bands[(size_t) dragging];
            auto pos = e.position + grab;
            auto a = screen();
            setNearest (b.gain, b.gains, jmap (jlimit (a.getY(), a.getBottom(), pos.y), a.getBottom(), a.getY(), -range, range), false);
            if (b.freq.isNotEmpty()) setNearest (b.freq, b.freqs, ui::xToFreq (jlimit (a.getX(), a.getRight(), pos.x), a), true);
            repaint();
        }
        void mouseUp (const MouseEvent&) override
        {
            if (dragging < 0) return;
            auto& b = bands[(size_t) dragging];
            end (b.gain.toRawUTF8());
            if (b.freq.isNotEmpty()) end (b.freq.toRawUTF8());
            dragging = -1;
        }
        void mouseDoubleClick (const MouseEvent& e) override
        {
            if (auto h = bandAt (e.position); h >= 0)
                setNearest (bands[(size_t) h].gain, bands[(size_t) h].gains, 0.0f, false);
        }

        int numBands() const   { return (int) bands.size(); }

    private:
        static constexpr float range = 21.0f;
        using Table = std::vector<std::pair<float, float>>;   // knob position 0..1 -> what it reads
        struct Band { String gain, freq; Table gains, freqs; float fixedHz = 0; };

        AnalogDevice& dev;
        const analog::Look& look;
        ui::VuMeter vu;
        ui::History history;
        ui::Spectrum spectrum;
        std::vector<double> hz, db;
        std::vector<Band> bands;
        double shownRate = 0;
        float shownSettings = -1, ledDb = 0;
        int hover = -1, dragging = -1;
        Point<float> grab;

        Rectangle<float> screen() const      { return getLocalBounds().toFloat().reduced (30.0f, 0.0f).withTrimmedTop (42.0f).withTrimmedBottom (22.0f); }
        Rectangle<float> meterArea() const   { auto s = screen(); return s.withWidth (jmin (s.getWidth() * 0.45f, s.getHeight() * 1.7f)); }

        Table tableFor (const String& id) const
        {
            Table t;
            auto* p = dev.param (id.toRawUTF8());
            if (p == nullptr) return t;
            const int points = dynamic_cast<AudioParameterChoice*> (p) != nullptr ? p->getNumSteps() : 129;
            for (int i = 0; i < points; ++i)
            {
                auto pos = (float) i / (float) (points - 1);
                if (float v = 0; analog::number (p->getText (pos, 0), v)) t.push_back ({ pos, v });
            }
            return t;
        }

        void findBands()
        {
            for (auto& info : dev.hardware().params())
            {
                auto id = analog::utf8 (info.id);
                if (! id.endsWith ("Gain")) continue;
                Band b;
                b.gain = id;
                b.gains = tableFor (id);
                auto freq = id.dropLastCharacters (4) + "Freq";
                if (dev.param (freq.toRawUTF8()) != nullptr) { b.freq = freq; b.freqs = tableFor (freq); }
                else b.fixedHz = 12000.0f;       // the one fixed shelf: Class A 73's highs
                if (! b.gains.empty() && (b.fixedHz > 0 || ! b.freqs.empty())) bands.push_back (b);
            }
            std::stable_sort (bands.begin(), bands.end(), [] (const Band& x, const Band& y) { return middle (x) < middle (y); });
        }
        static float middle (const Band& b)   { return b.fixedHz > 0 ? b.fixedHz : b.freqs[b.freqs.size() / 2].second; }

        void setNearest (const String& id, const Table& t, float want, bool ratio)
        {
            auto* p = dev.param (id.toRawUTF8());
            if (p == nullptr || t.empty()) return;
            auto distance = [&] (float v) { return ratio ? std::abs (std::log (jmax (1.0f, v) / jmax (1.0f, want))) : std::abs (v - want); };
            auto best = std::min_element (t.begin(), t.end(), [&] (auto& x, auto& y) { return distance (x.second) < distance (y.second); });
            // Between two positions of a smooth knob
            auto pos = best->first;
            if (dynamic_cast<AudioParameterChoice*> (p) == nullptr)
                for (auto next : { best - (best != t.begin() ? 1 : 0), best + (best + 1 != t.end() ? 1 : 0) })
                    if (next != best && (next->second - want) * (best->second - want) < 0)
                    {
                        auto a = distance (best->second), b = distance (next->second);
                        pos = best->first + (next->first - best->first) * a / jmax (1.0e-6f, a + b);
                    }
            if (std::abs (pos - p->getValue()) > 1.0e-5f) p->setValueNotifyingHost (pos);
        }

        // Where a band's dot is. A band whose frequency is "off" waits, hollow, in the middle of its range.
        Point<float> dot (const Band& b, bool* on = nullptr) const
        {
            auto a = screen();
            float f = b.fixedHz, gain = 0;
            bool active = true;
            if (b.freq.isNotEmpty())
            {
                active = analog::number (dev.param (b.freq.toRawUTF8())->getCurrentValueAsText(), f);
                if (! active) f = middle (b);
            }
            analog::number (dev.param (b.gain.toRawUTF8())->getCurrentValueAsText(), gain);
            if (on != nullptr) *on = active;
            return { ui::freqToX (f, a), jmap (jlimit (-range, range, gain), -range, range, a.getBottom(), a.getY()) };
        }
        int bandAt (Point<float> p) const
        {
            int best = -1;
            float nearest = 16.0f;
            for (int i = 0; i < (int) bands.size(); ++i)
                if (auto d = dot (bands[(size_t) i]).getDistanceFrom (p); d < nearest) { nearest = d; best = i; }
            return best;
        }

        void paintGlass (Graphics& g, Rectangle<float> a) const
        {
            g.setColour (Colours::black.withAlpha (0.5f));
            g.fillRoundedRectangle (a.expanded (4.0f), 7.0f);
            g.setColour (Colour (0xff0b0c0e));
            g.fillRoundedRectangle (a, 5.0f);
        }

        void paintCurve (Graphics& g)
        {
            auto a = screen();
            Colour accent (look.accent);
            paintGlass (g, a);
            g.saveState();
            g.reduceClipRegion (a.toNearestInt());
            ui::drawFrequencyGrid (g, a, range, -range, 7.0f);
            if (spectrum.hasData())
            {
                g.setColour (Colours::white.withAlpha (0.09f));
                g.fillPath (spectrum.path (a, 6.0f, -90.0f, true));
            }
            if (db.size() == hz.size())
            {
                Path line;
                for (size_t i = 0; i < hz.size(); ++i)
                {
                    Point<float> p (ui::freqToX ((float) hz[i], a), jmap (jlimit (-range * 1.5f, range * 1.5f, (float) db[i]), -range, range, a.getBottom(), a.getY()));
                    if (i == 0) line.startNewSubPath (p); else line.lineTo (p);
                }
                auto fill = line;
                fill.lineTo (a.getRight(), a.getCentreY());
                fill.lineTo (a.getX(), a.getCentreY());
                fill.closeSubPath();
                g.setColour (accent.withAlpha (0.16f));
                g.fillPath (fill);
                g.setColour (accent.withAlpha (0.28f));
                g.strokePath (line, PathStrokeType (6.0f));
                g.setColour (accent.brighter (0.15f));
                g.strokePath (line, PathStrokeType (2.2f));
            }
            for (int i = 0; i < (int) bands.size(); ++i)
            {
                bool on = true;
                auto p = dot (bands[(size_t) i], &on);
                auto live = i == hover || i == dragging;
                auto knob = Rectangle<float> (16.0f, 16.0f).withCentre (p);
                g.setColour (accent.withAlpha (live ? 0.45f : 0.2f));
                g.fillEllipse (knob.expanded (5.0f));
                g.setColour (on ? accent : Colour (0xff0b0c0e));
                g.fillEllipse (knob);
                g.setColour (on ? Colours::black.withAlpha (0.8f) : accent);
                g.drawEllipse (knob, 1.2f);
                g.setFont (ui::font (10.5f, true));
                g.drawText (String (i + 1), knob, Justification::centred);
                if (live)
                {
                    auto& b = bands[(size_t) i];
                    auto text = (b.freq.isNotEmpty() ? dev.param (b.freq.toRawUTF8())->getCurrentValueAsText() : String ("12 kHz"))
                                + "   " + dev.param (b.gain.toRawUTF8())->getCurrentValueAsText();
                    auto box = Rectangle<float> (150.0f, 22.0f).withCentre (p.translated (0.0f, -28.0f)).constrainedWithin (a.reduced (3.0f));
                    g.setColour (Colours::black.withAlpha (0.85f));
                    g.fillRoundedRectangle (box, 5.0f);
                    g.setColour (accent);
                    g.drawRoundedRectangle (box, 5.0f, 1.0f);
                    g.setColour (Colours::white);
                    g.setFont (ui::mono (12.0f));
                    g.drawText (text, box, Justification::centred);
                }
            }
            g.restoreState();
        }

        // Rows of LEDs, like a rack unit from the nineties: gain reduction from the right.
        void paintLeds (Graphics& g)
        {
            auto a = meterArea();
            paintGlass (g, a);
            auto inner = a.reduced (18.0f, 14.0f);
            g.setColour (Colours::white.withAlpha (0.75f));
            g.setFont (ui::font (11.0f, true));
            g.drawText ("GAIN REDUCTION", inner.removeFromTop (16.0f), Justification::centredLeft);
            g.setFont (ui::mono (22.0f));
            g.setColour (Colour (look.accent));
            g.drawText ("-" + String (ledDb, 1) + " dB", inner.removeFromTop (34.0f), Justification::centredLeft);
            static const int marks[] = { 1, 2, 3, 4, 6, 8, 10, 12, 15, 20, 25, 30 };
            constexpr int count = (int) std::size (marks);
            auto labels = inner.removeFromBottom (18.0f);
            auto row = inner.withSizeKeepingCentre (inner.getWidth(), jmin (44.0f, inner.getHeight()));
            auto w = row.getWidth() / (float) count;
            for (int i = 0; i < count; ++i)
            {
                auto x = row.getX() + (float) (count - 1 - i) * w;     // reduction grows to the left
                auto on = ledDb >= (float) marks[i] - 0.25f;
                auto c = marks[i] >= 15 ? Colour (0xffff4b3a) : marks[i] >= 8 ? Colour (0xffffb84d) : Colour (0xff5ee68a);
                auto led = Rectangle<float> (x, row.getY(), w, row.getHeight()).reduced (3.0f, 6.0f);
                if (on) { g.setColour (c.withAlpha (0.25f)); g.fillRoundedRectangle (led.expanded (3.0f), 5.0f); }
                g.setColour (on ? c : c.withAlpha (0.12f));
                g.fillRoundedRectangle (led, 3.0f);
                g.setColour (Colours::white.withAlpha (0.6f));
                g.setFont (ui::font (10.0f, true));
                g.drawText (String (marks[i]), Rectangle<float> (x, labels.getY(), w, labels.getHeight()), Justification::centred);
            }
        }
    };

    //==========================================================================
    AudioProcessorEditor* createAnalogEditor (AnalogDevice& p)
    {
        using K = ui::Item::Kind;
        p.bindParameters();
        auto consoleEq = analog::isConsoleEq (p.deviceId);

        auto bandOf = [] (const std::string& id) -> String
        {
            auto starts = [&id] (const char* s) { return id.rfind (s, 0) == 0; };
            if (starts ("hmf") || starts ("hm") || starts ("hiMid")) return "High mids";
            if (starts ("lmf") || starts ("lm") || starts ("loMid")) return "Low mids";
            if (starts ("hf") || starts ("hi"))                      return "Highs";
            if (starts ("mf"))                                       return "Mids";
            if (starts ("lf") || starts ("lo"))                      return "Lows";
            return "Preamp and filters";
        };
        auto cardOf = [] (const analogpack::Param& info) -> String
        {
            if (info.id.rfind ("gate", 0) == 0) return "Gate";
            return info.steps == 2 ? "Switches" : "Controls";
        };

        std::vector<ui::Section> sections;
        for (auto& info : p.hardware().params())
        {
            auto* prm = p.param (info.id.c_str());
            if (prm == nullptr || info.isMix) continue;      // the footer shows mix, in and out
            auto title = consoleEq ? bandOf (info.id) : cardOf (info);
            auto card = std::find_if (sections.begin(), sections.end(), [&] (auto& s) { return s.title == title; });
            if (card == sections.end())
            {
                sections.push_back ({ title, {}, 0.4f });
                card = std::prev (sections.end());
            }
            auto isSwitch = dynamic_cast<AudioParameterBool*> (prm) != nullptr;
            auto kind = isSwitch ? K::toggle : info.steps == 2 ? K::segments : consoleEq ? K::smallKnob : K::knob;
            // The device lives as long as its window, so its id can be pointed at.
            card->items.push_back ({ kind, info.id.c_str(), analog::utf8 (info.label), info.bipolar, analog::utf8 (info.name) });
            card->weight += kind == K::segments ? 2.0f : 1.0f;
        }
        float units = 0;
        for (auto& s : sections) { s.weight = jmax (s.weight, 1.9f); units += s.weight; }
        return new ui::GenericEditor (p, std::make_unique<AnalogFront> (p), std::move (sections),
                                      jlimit (1000, 1500, roundToInt (units * 80.0f)), 640);
    }

    AudioProcessorEditor* AnalogDevice::createEditor()   { return createAnalogEditor (*this); }

    juce::StringArray analogPresetProblems()
    {
        StringArray problems;
        for (auto& extra : analog::extraPresets())
        {
            auto made = createInstance ("analog_" + String (extra.device));
            if (auto* d = dynamic_cast<AnalogDevice*> (made.get()))
                for (auto& bad : d->applyText (extra.values)) problems.add (String (extra.name) + ": " + bad);
            else
                problems.add ("no device " + String (extra.device));
        }
        return problems;
    }

    namespace
    {
        // The ids are in people's sessions: never change them.
        struct RegisterAnalogPack
        {
            RegisterAnalogPack()
            {
                for (auto& d : analogpack::devices())
                    Registration ({ "analog_" + analog::utf8 (d.id), "KRD - " + analog::utf8 (d.name), analog::utf8 (d.category),
                                    [id = d.id] { return std::make_unique<AnalogDevice> (id); } });
            }
        };
        const RegisterAnalogPack registerAnalogPack;
    }
}
