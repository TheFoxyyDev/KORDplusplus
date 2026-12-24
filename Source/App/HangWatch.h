#pragma once

#include <juce_events/juce_events.h>
#include <atomic>
#if JUCE_MAC
 #include <unistd.h>
#endif

namespace mixchive
{
    // If the window stops responding (the message thread is stuck) for 5 seconds, record what
    // every thread is doing, once per freeze, in ~/Library/Logs/KORD/. A force quit leaves no
    // crash report, so without this a freeze leaves no trace. macOS only (uses /usr/bin/sample).
    class HangWatch final : private juce::Thread, private juce::Timer
    {
    public:
        HangWatch() : juce::Thread ("KORD hang watch")
        {
           #if JUCE_MAC
            beat.store (juce::Time::getMillisecondCounter());
            startTimer (250);
            startThread (juce::Thread::Priority::low);
           #endif
        }
        ~HangWatch() override
        {
            stopTimer();
            stopThread (60000);   // let a running sample finish writing its file
        }
        static juce::File folder()
        {
            return juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Library/Logs/KORD");
        }

    private:
        std::atomic<juce::uint32> beat { 0 };

        void timerCallback() override   { beat.store (juce::Time::getMillisecondCounter()); }

        void run() override
        {
            bool reported = false;
            while (! threadShouldExit())
            {
                wait (1000);
                auto stuckFor = juce::Time::getMillisecondCounter() - beat.load();
                if (stuckFor < 5000) { reported = false; continue; }
                if (reported) continue;
                reported = true;

                folder().createDirectory();
                auto out = folder().getChildFile ("KORD-freeze-" + juce::Time::getCurrentTime().formatted ("%Y-%m-%d-%H%M%S") + ".txt");
                juce::ChildProcess sample;
                if (sample.start (juce::StringArray { "/usr/bin/sample", juce::String ((int) getpid()), "2", "-mayDie", "-file", out.getFullPathName() }))
                    sample.waitForProcessToFinish (55000);
            }
        }
    };
}
