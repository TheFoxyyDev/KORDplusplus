#include "MasterGuard.h"

namespace mixchive
{
    using namespace juce;

    const char* MasterGuardPlugin::xmlTypeName = "mixchiveMasterGuard";

    MasterGuardPlugin::MasterGuardPlugin (te::PluginCreationInfo info)
        : te::Plugin (info), loudnessMeter (std::make_unique<loudness::Meter>())
    {
        auto* um = getUndoManager();
        limiterOn.referTo (state, "limiterOn", um, false);
        ceilingDb.referTo (state, "ceilingDb", um, -1.0f);
        referencePath.referTo (state, "referenceFile", nullptr, {});
        matchReferenceLoudness.referTo (state, "matchReference", nullptr, true);
        state.setProperty ("mixchivePostFader", true, nullptr);   // engine patch: runs after the master fader
        loudnessMeter->prepare (rate);
        limiter.prepare (rate);
        tapL.assign ((size_t) tapCapacity, 0.0f);
        tapR.assign ((size_t) tapCapacity, 0.0f);
        tapBlocks.resize ((size_t) tapBlockCapacity);
    }

    MasterGuardPlugin::~MasterGuardPlugin()
    {
        notifyListenersOfDeletion();
    }

    double MasterGuardPlugin::getLatencySeconds()
    {
        return limiter.latencySamples() / rate;
    }

    void MasterGuardPlugin::initialise (const te::PluginInitialisationInfo& info)
    {
        if (info.sampleRate > 0 && std::abs (info.sampleRate - rate) > 0.5)
        {
            rate = info.sampleRate;
            loudnessMeter->prepare (rate);
            limiter.prepare (rate);
        }
    }

    void MasterGuardPlugin::resetMeters()
    {
        resetPending.store (true);
        caught.store (0);
    }

    void MasterGuardPlugin::setReference (std::shared_ptr<ReferenceAudio> r)
    {
        {
            const SpinLock::ScopedLockType sl (referenceLock);
            std::swap (reference, r);
        }
        // the old one (now in r) is freed here, on this thread, never on the audio thread
    }

    std::shared_ptr<ReferenceAudio> MasterGuardPlugin::getReference() const
    {
        const SpinLock::ScopedLockType sl (referenceLock);
        return reference;
    }

    void MasterGuardPlugin::applyToBuffer (const te::PluginRenderContext& fc)
    {
        if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0)
            return;

        if (resetPending.exchange (false))
            loudnessMeter->reset();

        auto& buffer = *fc.destBuffer;
        auto* l = buffer.getWritePointer (0, fc.bufferStartSample);
        auto* r = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1, fc.bufferStartSample) : nullptr;
        auto n = fc.bufferNumSamples;

        // Count overs the limiter catches (so it can say how often it saved you).
        if (limiterOn.get())
        {
            for (int i = 0; i < n; ++i)
            {
                auto over = std::abs (l[i]) >= 1.0f || (r != nullptr && std::abs (r[i]) >= 1.0f);
                if (over && ! wasOver)
                    caught.store (caught.load (std::memory_order_relaxed) + 1, std::memory_order_relaxed);
                wasOver = over;
            }
        }

        limiter.process (l, r, n, limiterOn.get(), ceilingDb.get());
        loudnessMeter->process (l, r != nullptr ? r : l, n);

        // The listening level applies last, after the meters and the reference, and never in a bounce.
        struct ListenTrim
        {
            float gain; bool on; float* l; float* r; int n;
            ~ListenTrim() { if (on && gain != 1.0f) { juce::FloatVectorOperations::multiply (l, gain, n); if (r != nullptr) juce::FloatVectorOperations::multiply (r, gain, n); } }
        } trim { listenGain.load (std::memory_order_relaxed), ! fc.isRendering, l, r, n };

        if (tapActive.load (std::memory_order_relaxed) && fc.isPlaying && ! fc.isRendering)
            writeTap (l, r != nullptr ? r : l, n, fc.editTime.getStart().inSeconds());

        // Reference A/B: what you hear becomes the reference, at the same song position. Never in a bounce.
        if (fc.isRendering || ! fc.isPlaying || ! listeningToReference.load (std::memory_order_relaxed))
            return;

        const SpinLock::ScopedTryLockType sl (referenceLock);
        if (! sl.isLocked() || reference == nullptr || reference->audio.getNumSamples() == 0)
            return;

        auto& ref = *reference;
        auto gain = referenceGain.load (std::memory_order_relaxed);
        auto length = ref.audio.getNumSamples();
        auto ratio = ref.sampleRate / rate;
        auto start = fc.editTime.getStart().inSeconds() * ref.sampleRate;

        for (int ch = 0; ch < (r != nullptr ? 2 : 1); ++ch)
        {
            auto* dest = ch == 0 ? l : r;
            auto* src = ref.audio.getReadPointer (jmin (ch, ref.audio.getNumChannels() - 1));
            for (int i = 0; i < n; ++i)
            {
                auto pos = start + i * ratio;
                auto i0 = (int64) pos;
                if (i0 < 0 || i0 + 1 >= length) { dest[i] = 0.0f; continue; }   // the reference has ended
                auto frac = (float) (pos - (double) i0);
                dest[i] = gain * (src[i0] + frac * (src[i0 + 1] - src[i0]));
            }
        }
    }

    void MasterGuardPlugin::writeTap (const float* l, const float* r, int n, double time)
    {
        if (tapL.empty() || n > tapCapacity / 4 || tapAudioFifo.getFreeSpace() < n || tapBlockFifo.getFreeSpace() < 1)
            return;   // reader is behind: drop this block (that bit stays "not heard")

        {
            const auto scope = tapAudioFifo.write (n);
            if (scope.blockSize1 > 0) { std::copy (l, l + scope.blockSize1, tapL.data() + scope.startIndex1); std::copy (r, r + scope.blockSize1, tapR.data() + scope.startIndex1); }
            if (scope.blockSize2 > 0) { std::copy (l + scope.blockSize1, l + n, tapL.data() + scope.startIndex2); std::copy (r + scope.blockSize1, r + n, tapR.data() + scope.startIndex2); }
        }
        {
            const auto scope = tapBlockFifo.write (1);
            auto index = scope.blockSize1 > 0 ? scope.startIndex1 : scope.startIndex2;
            tapBlocks[(size_t) index] = { time, n };
        }
    }

    void MasterGuardPlugin::readTap (const std::function<void (double, const float*, const float*, int)>& use)
    {
        if (tapL.empty()) return;
        readL.resize ((size_t) tapCapacity / 4);
        readR.resize ((size_t) tapCapacity / 4);

        while (tapBlockFifo.getNumReady() > 0)
        {
            TapBlock b;
            {
                const auto scope = tapBlockFifo.read (1);
                b = tapBlocks[(size_t) (scope.blockSize1 > 0 ? scope.startIndex1 : scope.startIndex2)];
            }
            if (b.num <= 0 || b.num > (int) readL.size() || tapAudioFifo.getNumReady() < b.num)
                return;
            {
                const auto scope = tapAudioFifo.read (b.num);
                std::copy (tapL.data() + scope.startIndex1, tapL.data() + scope.startIndex1 + scope.blockSize1, readL.data());
                std::copy (tapR.data() + scope.startIndex1, tapR.data() + scope.startIndex1 + scope.blockSize1, readR.data());
                if (scope.blockSize2 > 0)
                {
                    std::copy (tapL.data() + scope.startIndex2, tapL.data() + scope.startIndex2 + scope.blockSize2, readL.data() + scope.blockSize1);
                    std::copy (tapR.data() + scope.startIndex2, tapR.data() + scope.startIndex2 + scope.blockSize2, readR.data() + scope.blockSize1);
                }
            }
            use (b.time, readL.data(), readR.data(), b.num);
        }
    }

    //==========================================================================
    std::shared_ptr<ReferenceAudio> loadReference (const File& file, double sampleRate, String& error)
    {
        AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr)
        {
            error = "Couldn't read " + file.getFileName() + " (WAV, AIFF, MP3, M4A and FLAC work).";
            return {};
        }

        auto maxSamples = (int64) (reader->sampleRate * 60.0 * 15.0);   // 15 minutes is plenty for a song
        auto length = (int) jmin (reader->lengthInSamples, maxSamples);
        AudioBuffer<float> source (2, length);
        reader->read (&source, 0, length, 0, true, true);

        auto ref = std::make_shared<ReferenceAudio>();
        ref->file = file;

        if (sampleRate > 0 && std::abs (reader->sampleRate - sampleRate) > 0.5)
        {
            // Resample once here, with a good interpolator, so playback is a plain copy.
            auto ratio = reader->sampleRate / sampleRate;
            auto outLength = (int) (length / ratio);
            ref->audio.setSize (2, outLength);
            for (int ch = 0; ch < 2; ++ch)
            {
                LagrangeInterpolator interp;
                interp.process (ratio, source.getReadPointer (ch), ref->audio.getWritePointer (ch), outLength);
            }
            ref->sampleRate = sampleRate;
        }
        else
        {
            ref->audio = std::move (source);
            ref->sampleRate = reader->sampleRate;
        }

        ref->report = loudness::analyseBuffer (ref->audio, ref->sampleRate);
        return ref;
    }
}
