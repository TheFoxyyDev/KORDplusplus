#pragma once

#include <juce_audio_devices/juce_audio_devices.h>

// A silent stand-in audio interface for diagnostics and tests: it runs the audio callback on its
// own thread in real time but never touches real hardware, so nothing reaches the speakers.
// Its shape (inputs, outputs, sample rate) can copy awkward real devices, such as AirPods in
// headset mode: 1 input, 1 output, 16 kHz.
namespace mixchive
{
    class FakeAudioDevice : public juce::AudioIODevice, private juce::Thread
    {
    public:
        FakeAudioDevice (int ins, int outs, double rate, int block)
            : AudioIODevice ("Fake " + juce::String (outs) + "-out " + juce::String (rate / 1000.0, 0) + " kHz", "Fake"),
              Thread ("Fake audio"), numIns (ins), numOuts (outs), sampleRate (rate), blockSize (block) {}

        ~FakeAudioDevice() override  { close(); }

        juce::StringArray getOutputChannelNames() override   { return names ("Output", numOuts); }
        juce::StringArray getInputChannelNames() override    { return names ("Input", numIns); }
        juce::Array<double> getAvailableSampleRates() override { return { sampleRate }; }
        juce::Array<int> getAvailableBufferSizes() override  { return { blockSize }; }
        int getDefaultBufferSize() override                  { return blockSize; }

        juce::String open (const juce::BigInteger& ins, const juce::BigInteger& outs, double, int) override
        {
            activeIns = ins;  activeIns.setRange (numIns, 256, false);
            activeOuts = outs; activeOuts.setRange (numOuts, 256, false);
            opened = true;
            return {};
        }
        void close() override                                { stop(); opened = false; }
        bool isOpen() override                               { return opened; }

        void start (juce::AudioIODeviceCallback* cb) override
        {
            stop();
            callback = cb;
            if (callback != nullptr)
            {
                callback->audioDeviceAboutToStart (this);
                startThread (juce::Thread::Priority::high);
            }
        }

        void stop() override
        {
            stopThread (2000);
            if (auto* cb = std::exchange (callback, nullptr))
                cb->audioDeviceStopped();
        }

        bool isPlaying() override                            { return callback != nullptr; }
        juce::String getLastError() override                 { return {}; }
        int getCurrentBufferSizeSamples() override           { return blockSize; }
        double getCurrentSampleRate() override               { return sampleRate; }
        int getCurrentBitDepth() override                    { return 32; }
        juce::BigInteger getActiveOutputChannels() const override { return activeOuts; }
        juce::BigInteger getActiveInputChannels() const override  { return activeIns; }
        int getOutputLatencyInSamples() override             { return 0; }
        int getInputLatencyInSamples() override              { return 0; }

        std::atomic<int> callbacks { 0 };

    private:
        void run() override
        {
            auto ins = activeIns.countNumberOfSetBits(), outs = activeOuts.countNumberOfSetBits();
            juce::AudioBuffer<float> in (juce::jmax (1, ins), blockSize), out (juce::jmax (1, outs), blockSize);
            auto period = blockSize * 1000.0 / sampleRate;
            auto next = juce::Time::getMillisecondCounterHiRes();

            while (! threadShouldExit())
            {
                in.clear();   // silence in, and whatever comes out is thrown away
                callback->audioDeviceIOCallbackWithContext (in.getArrayOfReadPointers(), ins, out.getArrayOfWritePointers(), outs,
                                                            blockSize, {});
                ++callbacks;
                next += period;
                auto ms = next - juce::Time::getMillisecondCounterHiRes();
                if (ms > 0) wait (juce::roundToInt (ms));
            }
        }

        static juce::StringArray names (const juce::String& prefix, int n)
        {
            juce::StringArray s;
            for (int i = 1; i <= n; ++i) s.add (prefix + " " + juce::String (i));
            return s;
        }

        int numIns, numOuts;
        double sampleRate;
        int blockSize;
        juce::BigInteger activeIns, activeOuts;
        bool opened = false;
        juce::AudioIODeviceCallback* callback = nullptr;
    };

    class FakeAudioDeviceType : public juce::AudioIODeviceType
    {
    public:
        FakeAudioDeviceType (int ins, int outs, double rate, int block)
            : AudioIODeviceType ("Fake"), numIns (ins), numOuts (outs), sampleRate (rate), blockSize (block) {}

        void scanForDevices() override {}
        juce::StringArray getDeviceNames (bool) const override   { return { deviceName() }; }
        int getDefaultDeviceIndex (bool) const override          { return 0; }
        int getIndexOfDevice (juce::AudioIODevice* d, bool) const override { return d != nullptr ? 0 : -1; }
        bool hasSeparateInputsAndOutputs() const override        { return false; }
        juce::AudioIODevice* createDevice (const juce::String&, const juce::String&) override
        {
            return new FakeAudioDevice (numIns, numOuts, sampleRate, blockSize);
        }

    private:
        juce::String deviceName() const { return "Fake " + juce::String (numOuts) + "-out " + juce::String (sampleRate / 1000.0, 0) + " kHz"; }
        int numIns, numOuts;
        double sampleRate;
        int blockSize;
    };
}
