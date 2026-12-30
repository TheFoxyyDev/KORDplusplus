#include "KordPlugin.h"
#include "KordRegistry.h"

namespace kord
{
    using namespace juce;

    //==========================================================================
    KordProcessor::KordProcessor (String pluginName, Options o)
        : AudioPluginInstance (o.sidechain ? BusesProperties().withInput  ("Input",  AudioChannelSet::stereo(), true)
                                                              .withInput  ("Sidechain", AudioChannelSet::stereo(), true)
                                                              .withOutput ("Output", AudioChannelSet::stereo(), true)
                                           : BusesProperties().withInput  ("Input",  AudioChannelSet::stereo(), true)
                                                              .withOutput ("Output", AudioChannelSet::stereo(), true)),
          name (std::move (pluginName)), options (o)
    {
    }

    void KordProcessor::build()
    {
        Layout layout;
        if (options.inputTrim)
            layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "in", 1 }, "Input", NormalisableRange<float> (-24.0f, 24.0f, 0.01f), 0.0f,
                                                               AudioParameterFloatAttributes().withLabel ("dB")));
        addParameters (layout);
        if (options.mix)
            layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "mix", 1 }, "Mix", NormalisableRange<float> (0.0f, 100.0f, 0.1f), options.mixDefault,
                                                               AudioParameterFloatAttributes().withLabel ("%")));
        if (options.outputTrim)
            layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "out", 1 }, "Output", NormalisableRange<float> (-24.0f, 24.0f, 0.01f), 0.0f,
                                                               AudioParameterFloatAttributes().withLabel ("dB")));
        apvts = std::make_unique<AudioProcessorValueTreeState> (*this, nullptr, "KORD", std::move (layout));
    }

    bool KordProcessor::isBusesLayoutSupported (const BusesLayout& l) const
    {
        auto in = l.getMainInputChannelSet(), out = l.getMainOutputChannelSet();
        if (options.isInstrument)
            return (out == AudioChannelSet::stereo() || out == AudioChannelSet::mono())
                && (in.isDisabled() || in == out || in == AudioChannelSet::stereo());
        return in == out && (out == AudioChannelSet::mono() || out == AudioChannelSet::stereo());
    }

    void KordProcessor::prepareToPlay (double rate, int block)
    {
        sr = rate > 0 ? rate : 48000.0;
        maxBlock = jmax (1, block);
        auto ch = jmax (getTotalNumInputChannels(), getTotalNumOutputChannels(), 1);
        dry.setSize (ch, maxBlock, false, false, true);
        dryLine.setSize (ch, nextPowerOfTwo (maxBlock + 16384), false, true, false);
        dryWrite = 0;
        for (auto* s : { &inGain, &outGain, &mixAmt })
            s->reset (sr, 0.03);
        inGain.setCurrentAndTargetValue  (options.inputTrim  ? Decibels::decibelsToGain (value ("in"))  : 1.0f);
        outGain.setCurrentAndTargetValue (options.outputTrim ? Decibels::decibelsToGain (value ("out")) : 1.0f);
        mixAmt.setCurrentAndTargetValue  (options.mix ? value ("mix") * 0.01f : 1.0f);
        prepare (sr, maxBlock, ch);
    }

    void KordProcessor::processBlock (AudioBuffer<float>& buffer, MidiBuffer& midi)
    {
        // With a sidechain bus, channels 2-3 are the key signal: hand them over, process the main pair.
        if (options.sidechain && buffer.getNumChannels() > 2)
        {
            sidechainL = buffer.getReadPointer (2);
            sidechainR = buffer.getNumChannels() > 3 ? buffer.getReadPointer (3) : sidechainL;
            sidechainHasSignal = buffer.getMagnitude (2, 0, buffer.getNumSamples()) > 1.0e-6f
                                 || (buffer.getNumChannels() > 3 && buffer.getMagnitude (3, 0, buffer.getNumSamples()) > 1.0e-6f);
            AudioBuffer<float> main (buffer.getArrayOfWritePointers(), 2, buffer.getNumSamples());
            processMain (main);
            sidechainL = sidechainR = nullptr;
            return;
        }
        sidechainL = sidechainR = nullptr;
        sidechainHasSignal = false;
        processMain (buffer, options.isInstrument ? &midi : nullptr);
    }

    void KordProcessor::processMain (AudioBuffer<float>& buffer, MidiBuffer* midi)
    {
        ScopedNoDenormals noDenormals;
        auto n = buffer.getNumSamples();
        auto ch = buffer.getNumChannels();
        for (auto i = getTotalNumInputChannels(); i < getTotalNumOutputChannels(); ++i)
            buffer.clear (i, 0, n);
        if (n == 0 || ch == 0)
            return;

        // A host may send a bigger block than it announced: process it in pieces.
        if (n > maxBlock)
        {
            auto* scL = sidechainL; auto* scR = sidechainR;
            for (int start = 0; start < n; start += maxBlock)
            {
                auto len = jmin (maxBlock, n - start);
                AudioBuffer<float> part (buffer.getArrayOfWritePointers(), ch, start, len);
                if (scL != nullptr) { sidechainL = scL + start; sidechainR = scR + start; }
                if (midi != nullptr)
                {
                    MidiBuffer slice;
                    for (const auto meta : *midi)
                    {
                        const int pos = meta.samplePosition;
                        if (pos >= start && pos < start + len)
                            slice.addEvent (meta.getMessage(), pos - start);
                    }
                    processMain (part, &slice);
                }
                else
                {
                    processMain (part, nullptr);
                }
            }
            return;
        }

        if (options.isInstrument)
        {
            buffer.clear();
            MidiBuffer emptyMidi;
            processInstrument (buffer, midi != nullptr ? *midi : emptyMidi);

            bool bad = false;
            for (int c = 0; c < ch && ! bad; ++c)
            {
                auto* d = buffer.getReadPointer (c);
                for (int i = 0; i < n; ++i)
                    if (! std::isfinite (d[i])) { bad = true; break; }
            }
            if (bad)
            {
                buffer.clear();
                prepare (sr, maxBlock, ch);
            }

            if (options.outputTrim)
            {
                outGain.setTargetValue (Decibels::decibelsToGain (value ("out")));
                outGain.applyGain (buffer, n);
            }

            outLevel.set (buffer, n);
            postTap.push (buffer.getReadPointer (0), ch > 1 ? buffer.getReadPointer (1) : nullptr, n);
            postTapL.push (buffer.getReadPointer (0), nullptr, n);
            postTapR.push (buffer.getReadPointer (ch > 1 ? 1 : 0), nullptr, n);
            return;
        }

        // Broken input (NaN, infinity, absurd levels from a misbehaving plugin before this one) would
        // stay in filters and delay lines forever. Clean it on the way in.
        for (int c = 0; c < ch; ++c)
        {
            auto* d = buffer.getWritePointer (c);
            for (int i = 0; i < n; ++i)
                if (! (std::abs (d[i]) <= 16.0f)) d[i] = std::isfinite (d[i]) ? jlimit (-16.0f, 16.0f, d[i]) : 0.0f;
        }

        if (options.inputTrim) inGain.setTargetValue (Decibels::decibelsToGain (value ("in")));
        if (options.inputTrim) inGain.applyGain (buffer, n);

        inLevel.set (buffer, n);
        preTap.push (buffer.getReadPointer (0), ch > 1 ? buffer.getReadPointer (1) : nullptr, n);
        preTapL.push (buffer.getReadPointer (0), nullptr, n);
        preTapR.push (buffer.getReadPointer (ch > 1 ? 1 : 0), nullptr, n);

        auto useMix = options.mix;
        if (useMix)
        {
            mixAmt.setTargetValue (value ("mix") * 0.01f);
            useMix = mixAmt.isSmoothing() || mixAmt.getTargetValue() < 0.999f;
            // Keep a delayed copy of the dry signal, so the blend lines up with a plugin that has latency.
            const auto size = dryLine.getNumSamples();
            const auto lat = jlimit (0, size - maxBlock - 1, getLatencySamples());
            for (int c = 0; c < ch && c < dryLine.getNumChannels(); ++c)
            {
                auto* line = dryLine.getWritePointer (c);
                auto* src = buffer.getReadPointer (c);
                auto* d = dry.getWritePointer (c);
                for (int i = 0; i < n; ++i)
                {
                    auto wpos = (dryWrite + i) & (size - 1);
                    line[wpos] = src[i];
                    if (useMix) d[i] = line[(wpos - lat) & (size - 1)];
                }
            }
            dryWrite = (dryWrite + n) & (size - 1);
        }

        process (buffer, n);

        // If the plugin's own state ever goes bad anyway, silence this block and start it fresh,
        // instead of sending broken audio to everything after it.
        bool bad = false;
        for (int c = 0; c < ch && ! bad; ++c)
        {
            auto* d = buffer.getReadPointer (c);
            for (int i = 0; i < n; ++i)
                if (! std::isfinite (d[i])) { bad = true; break; }
        }
        if (bad)
        {
            buffer.clear();
            prepare (sr, maxBlock, ch);
            if (useMix) dry.clear();
        }

        if (useMix)
        {
            for (int i = 0; i < n; ++i)
            {
                auto w = mixAmt.getNextValue();
                for (int c = 0; c < ch && c < dry.getNumChannels(); ++c)
                {
                    auto* d = buffer.getWritePointer (c);
                    d[i] = dry.getSample (c, i) + w * (d[i] - dry.getSample (c, i));
                }
            }
        }
        else if (options.mix)
            mixAmt.skip (n);

        if (options.outputTrim)
        {
            outGain.setTargetValue (Decibels::decibelsToGain (value ("out")));
            outGain.applyGain (buffer, n);
        }

        outLevel.set (buffer, n);
        postTap.push (buffer.getReadPointer (0), ch > 1 ? buffer.getReadPointer (1) : nullptr, n);
        postTapL.push (buffer.getReadPointer (0), nullptr, n);
        postTapR.push (buffer.getReadPointer (ch > 1 ? 1 : 0), nullptr, n);
    }

    void KordProcessor::getStateInformation (MemoryBlock& dest)
    {
        auto state = apvts->copyState();
        state.setProperty ("kordPlugin", pluginId, nullptr);
        state.setProperty ("kordVersion", 1, nullptr);
        if (auto xml = state.createXml())
            copyXmlToBinary (*xml, dest);
    }

    void KordProcessor::setStateInformation (const void* data, int size)
    {
        if (auto xml = getXmlFromBinary (data, size))
            if (xml->hasTagName (apvts->state.getType()))
                apvts->replaceState (ValueTree::fromXml (*xml));
    }

    void KordProcessor::fillInPluginDescription (PluginDescription& d) const
    {
        for (auto& p : allPlugins())
            if (p.id == pluginId)
                d = describe (p);
    }

    //==========================================================================
    std::vector<PluginInfo>& registry()
    {
        static std::vector<PluginInfo> list;
        return list;
    }

    Registration::Registration (PluginInfo info)
    {
        registry().push_back (std::move (info));
    }

    const std::vector<PluginInfo>& allPlugins()
    {
        auto& r = registry();
        static bool sorted = false;
        if (! sorted)
        {
            std::stable_sort (r.begin(), r.end(), [] (const PluginInfo& a, const PluginInfo& b) { return a.name.compareNatural (b.name) < 0; });
            sorted = true;
        }
        return r;
    }

    PluginDescription describe (const PluginInfo& p)
    {
        PluginDescription d;
        d.name = p.name;
        d.descriptiveName = p.name;
        d.pluginFormatName = KordFormat::formatName;
        d.category = p.category;
        d.manufacturerName = "KORD";
        d.version = "1.0";
        d.fileOrIdentifier = "KORD:" + p.id;
        d.uniqueId = d.deprecatedUid = (int) (DefaultHashFunctions::generateHash (d.fileOrIdentifier, 0x7fffffff) | 0x1000000);
        d.isInstrument = p.isInstrument;
        d.numInputChannels = p.isInstrument ? 0 : 2;
        d.numOutputChannels = 2;
        d.hasSharedContainer = false;
        d.hasARAExtension = false;
        return d;
    }

    Array<PluginDescription> allDescriptions()
    {
        Array<PluginDescription> out;
        for (auto& p : allPlugins())
            out.add (describe (p));
        return out;
    }

    static const PluginInfo* infoFor (const String& idOrFile)
    {
        auto id = idOrFile.fromFirstOccurrenceOf ("KORD:", false, false);
        if (id.isEmpty()) id = idOrFile;
        for (auto& p : allPlugins())
            if (p.id == id)
                return &p;
        return nullptr;
    }

    std::unique_ptr<AudioPluginInstance> createInstance (const String& id)
    {
        if (auto* info = infoFor (id))
            if (auto p = info->create())
            {
                p->pluginId = info->id;
                p->build();
                return p;
            }
        return {};
    }

    //==========================================================================
    void KordFormat::findAllTypesForFile (OwnedArray<PluginDescription>& out, const String& id)
    {
        if (auto* info = infoFor (id))
            out.add (new PluginDescription (describe (*info)));
    }

    bool KordFormat::fileMightContainThisPluginType (const String& id)
    {
        return id.startsWith ("KORD:") && infoFor (id) != nullptr;
    }

    String KordFormat::getNameOfPluginFromIdentifier (const String& id)
    {
        if (auto* info = infoFor (id)) return info->name;
        return id;
    }

    StringArray KordFormat::searchPathsForPlugins (const FileSearchPath&, bool, bool)
    {
        StringArray ids;
        for (auto& p : allPlugins())
            ids.add ("KORD:" + p.id);
        return ids;
    }

    void KordFormat::createPluginInstance (const PluginDescription& d, double rate, int block, PluginCreationCallback callback)
    {
        auto instance = createInstance (d.fileOrIdentifier);
        if (instance == nullptr)
        {
            callback (nullptr, "KORD doesn't have a plugin called " + d.name);
            return;
        }
        instance->setRateAndBufferSizeDetails (rate, block);
        callback (std::move (instance), {});
    }
}
