// KORD adapter for the Analog DSP Pack: registers all 14 devices as KORD stock plugins.
//
// Copy this file to Source/Kord/ (or list it from the pack's folder in CMakeLists.txt). It needs KORD's own headers and
// the library target AnalogPack::AnalogPack. Nothing else in KORD has to change.
//
// How it maps:
//   - continuous parameters -> DeviceParameter 0..1 with the device's own text ("-12.0 dB")
//   - stepped parameters    -> AudioParameterChoice, on/off switches -> AudioParameterBool
//   - the devices have their own Mix, latency compensated -> KORD's mix stays off for them. The console EQs have no mix
//     of their own -> KORD's mix is on; it already delays the dry path by getLatencySamples().
//   - parameters that only switch the needle of the original panel are left out

#include "KordPlugin.h"
#include "KordRegistry.h"
#include "KordUI.h"
#include "KordViews.h"

#include "analogpack/AnalogPack.h"

#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <vector>

namespace kord
{
    using namespace juce;

    namespace
    {
        // KORD's own test expects every stock plugin to be called "KRD - ..."
        constexpr const char* namePrefix = "KRD - ";

        struct Look
        {
            const char* id;
            uint32 colour;
        };

        Colour accentFor (const std::string& id)
        {
            static constexpr Look looks[] = {
                { "re76", 0xff8fb7ff },       { "re78", 0xffb9a5ff },        { "lacomp", 0xffffd27a },
                { "vmcomp", 0xffff9d66 },     { "vmlimit", 0xffff7a66 },     { "comp3630", 0xff66d9c2 },
                { "tubeeq", 0xff7ab8ff },     { "classa73", 0xffe0826a },    { "classa81", 0xff6fa8c9 },
                { "consolee02", 0xffc79a6b }, { "consolee242", 0xffb8bec9 }, { "consoleg292", 0xffd98ac0 },
                { "discrete550", 0xff6fc3ff }, { "console32", 0xff9ad07a }
            };
            for (auto& l : looks)
                if (id == l.id) return Colour (l.colour);
            return Colour (0xff59b8ff);
        }

        String utf8 (const std::string& s)   { return String::fromUTF8 (s.c_str(), (int) s.size()); }
        std::string plain (const String& s)  { return s.toStdString(); }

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
    }

    // A continuous control, 0..1, whose text comes from the device ("-12.0 dB", "4.13 kHz", "off"). Not an
    // AudioParameterFloat on purpose: KORD's Knob prints those as plain numbers and asks every other type for its text.
    class DeviceParameter final : public RangedAudioParameter
    {
    public:
        DeviceParameter (const ParameterID& pid, const String& title, std::shared_ptr<analogpack::Device> d, int i)
            : RangedAudioParameter (pid, title), device (std::move (d)), index (i),
              def (device->params()[(size_t) i].def), current (def)
        {
        }

        const NormalisableRange<float>& getNormalisableRange() const override   { return range; }
        float getValue() const override          { return current.load (std::memory_order_relaxed); }
        void setValue (float v) override         { current.store (jlimit (0.0f, 1.0f, v), std::memory_order_relaxed); }
        float getDefaultValue() const override   { return def; }
        String getText (float v, int maxLength) const override
        {
            const auto t = utf8 (device->text (index, v));
            return maxLength > 0 ? t.substring (0, maxLength) : t;
        }
        float getValueForText (const String& t) const override
        {
            float v = def;
            return device->parse (index, plain (t.trim()), v) ? v : def;
        }

    private:
        NormalisableRange<float> range { 0.0f, 1.0f };
        std::shared_ptr<analogpack::Device> device;
        int index;
        float def;
        std::atomic<float> current;
    };

    class AnalogPackProcessor final : public KordProcessor
    {
    public:
        explicit AnalogPackProcessor (const std::string& id)
            : KordProcessor (namePrefix + utf8 (infoOf (id).name), optionsFor (id)),
              device (analogpack::create (id)), deviceId (id)
        {
        }

        String tagline() const override   { return utf8 (infoOf (deviceId).description); }
        Colour accent() const override    { return accentFor (deviceId); }
        AudioProcessorEditor* createEditor() override;

        Array<std::pair<String, std::function<void (KordProcessor&)>>> factoryPresets() override
        {
            Array<std::pair<String, std::function<void (KordProcessor&)>>> list;
            for (auto& preset : device->presets())
            {
                auto presetName = preset.group.empty() ? utf8 (preset.name) : utf8 (preset.group + ": " + preset.name);
                list.add ({ presetName, [values = preset.values] (KordProcessor& p)
                            {
                                if (auto* self = dynamic_cast<AnalogPackProcessor*> (&p)) self->apply (values);
                            } });
            }
            return list;
        }

        // The device's magnitude response in dB, for the editor (message thread).
        float responseDb (float hz) const
        {
            pushParameters();
            const double f = (double) hz;
            double db = 0.0;
            return device->response (&f, &db, 1) ? (float) db : 0.0f;
        }

    protected:
        void addParameters (Layout& layout) override
        {
            auto& infos = device->params();
            for (int i = 0; i < (int) infos.size(); ++i)
            {
                auto& info = infos[(size_t) i];
                if (info.display) continue;
                const ParameterID pid { utf8 (info.id), 1 };
                const auto title = utf8 (info.name);

                if (info.steps >= 2)
                {
                    StringArray texts;
                    for (int s = 0; s < info.steps; ++s)
                        texts.add (utf8 (device->text (i, (float) s / (float) (info.steps - 1))));
                    const auto isSwitch = info.steps == 2 && texts[0].equalsIgnoreCase ("off") && texts[1].equalsIgnoreCase ("on");
                    if (isSwitch)
                        layout.add (std::make_unique<AudioParameterBool> (pid, title, info.def > 0.5f));
                    else
                        layout.add (std::make_unique<AudioParameterChoice> (pid, title, texts, roundToInt (info.def * (float) (info.steps - 1))));
                    continue;
                }

                layout.add (std::make_unique<DeviceParameter> (pid, title, device, i));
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
            const auto useKey = device->hasSidechain() && sidechainHasSignal && sidechainL != nullptr;
            device->process (b.getArrayOfWritePointers(), b.getNumChannels(), n, useKey ? key : nullptr);
            if (device->hasGainReduction()) reportGainReduction (device->gainReductionDb());
        }

        double tailSeconds() const override   { return device->tailSeconds(); }

    private:
        struct Bound
        {
            int index = 0;
            float scale = 1.0f;                      // choice parameters report their position: 1 / (steps - 1)
            std::atomic<float>* source = nullptr;
        };

        std::shared_ptr<analogpack::Device> device;
        std::string deviceId;
        mutable std::vector<Bound> bound;   // filled once by bindParameters(), then only read

        void bindParameters() const
        {
            if (! bound.empty()) return;
            auto& infos = device->params();
            auto& state = const_cast<AnalogPackProcessor*> (this)->params();
            for (int i = 0; i < (int) infos.size(); ++i)
                if (auto* source = state.getRawParameterValue (utf8 (infos[(size_t) i].id)))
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
                if (auto* p = params().getParameter (utf8 (infos[i].id)))
                    p->setValueNotifyingHost (values[i]);
        }

        friend class AnalogPackEditorBuilder;
    };

    //==========================================================================
    // One editor for all of them: gain reduction history or response curve on top, knobs in cards below.
    class AnalogPackEditorBuilder
    {
    public:
        using Item = ui::Item;
        using K = ui::Item::Kind;

        static AudioProcessorEditor* make (AnalogPackProcessor& p)
        {
            p.bindParameters();
            auto& infos = p.device->params();
            std::unique_ptr<Component> display;
            double hz = 1000.0, db = 0.0;
            if (p.device->response (&hz, &db, 1))
                display = std::make_unique<ui::ResponseView> (p, [&p] (float f) { return p.responseDb (f); });
            else
                display = std::make_unique<ui::History> (p);

            // Cards: EQs by band (the id's prefix), everything else in "Controls", "Switches" and "Output".
            std::vector<ui::Section> sections;
            const auto consoleEq = isConsoleEq (p.deviceId);
            for (size_t i = 0; i < infos.size(); ++i)
            {
                auto& info = infos[i];
                if (p.param (info.id.c_str()) == nullptr || info.isMix) continue;   // KORD's footer shows "mix", "in" and "out"
                const auto title = consoleEq ? bandOf (info.id) : cardOf (info);
                ui::Section* card = nullptr;
                for (auto& s : sections)
                    if (s.title == title) card = &s;
                if (card == nullptr)
                {
                    sections.push_back ({ title, {}, 0.4f });
                    card = &sections.back();
                }
                const auto isBool = dynamic_cast<AudioParameterBool*> (p.param (info.id.c_str())) != nullptr;
                const auto kind = isBool ? K::toggle : info.steps == 2 ? K::segments : K::smallKnob;
                card->items.push_back (Item { kind, info.id.c_str(), utf8 (info.label), info.bipolar, utf8 (info.name) });
                card->weight += kind == K::segments ? 2.0f : 1.0f;
            }
            for (auto& s : sections) s.weight = jmax (s.weight, 2.0f);
            float units = 0.0f;
            for (auto& s : sections) units += s.weight;
            return new ui::GenericEditor (p, std::move (display), std::move (sections), jlimit (980, 1480, roundToInt (units * 76.0f)), 600);
        }

    private:
        static String bandOf (const std::string& id)
        {
            auto starts = [&id] (const char* s) { return id.rfind (s, 0) == 0; };
            if (starts ("hmf") || starts ("hm") || starts ("hiMid")) return "High mids";
            if (starts ("lmf") || starts ("lm") || starts ("loMid")) return "Low mids";
            if (starts ("hf") || starts ("hi"))                      return "Highs";
            if (starts ("mf"))                                       return "Mids";
            if (starts ("lf") || starts ("lo"))                      return "Lows";
            return "Preamp and filters";
        }
        static String cardOf (const analogpack::Param& info)
        {
            if (info.id.rfind ("output", 0) == 0) return "Output";
            return info.steps == 2 ? "Switches" : "Controls";
        }
    };

    AudioProcessorEditor* AnalogPackProcessor::createEditor()
    {
        return AnalogPackEditorBuilder::make (*this);
    }

    //==========================================================================
    namespace
    {
        struct RegisterAll
        {
            RegisterAll()
            {
                for (auto& d : analogpack::devices())
                    Registration ({ "analog_" + utf8 (d.id), namePrefix + utf8 (d.name), utf8 (d.category),
                                    [id = d.id] { return std::make_unique<AnalogPackProcessor> (id); } });
            }
        };
        const RegisterAll registerAll;
    }
}
