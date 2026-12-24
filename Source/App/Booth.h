#pragma once

#include "SessionController.h"
#include "ListenShare.h"

namespace mixchive
{
    // Booth remote: the artist in the booth opens a link on their phone (same Wi-Fi) and gets the
    // lyrics big with the current line lit, record / play / stop, "redo this line", a punch-in at any
    // line they tap, and their own headphone level. It runs on the listen-link server
    // (http://<this Mac>:<port>/b/<secret>); every command runs on KORD's message thread.
    class BoothRemote : private juce::Timer
    {
    public:
        static BoothRemote& get();

        void attach (SessionController* s);          // the open session (nullptr when KORD closes)
        bool start (juce::String& error);            // makes a new secret link each time
        void stop();
        bool isOn() const                            { return on.load(); }
        juce::String link() const;
        bool phoneConnected() const;                 // the page asked for the state in the last 3 s

        // The web side (server threads). Also used by the tests, without sockets.
        bool route (const ListenServer::Request&, ListenServer::Response&);
        juce::String token() const                   { std::lock_guard<std::mutex> l (lock); return secret; }

        // Message thread: runs one command from the phone, returns what to show there.
        juce::String run (const juce::var& command);
        juce::String stateJson();                    // message thread: the state right now
        void refreshState()                          { timerCallback(); }

        // Punch-in on a pinned lyric line (with a lead-in), restoring your loop and record options
        // when the transport stops. Returns a message.
        juce::String punchLine (int line);
        int redoTarget();                            // the line "redo this line" means right now

    private:
        BoothRemote() = default;
        void timerCallback() override;
        juce::String page() const;

        SessionController* session = nullptr;
        std::atomic<bool> on { false };
        mutable std::mutex lock;
        juce::String secret, cachedState;
        std::atomic<juce::int64> lastPoll { 0 };
        int lastSungLine = -1;

        struct Restore { bool active = false; te::TimeRange loop; bool looping = false; bool punch = false; int preRoll = 0, countIn = 0; bool started = false; } restore;
    };

    struct AppContext;
    void showBoothRemote (AppContext&, std::unique_ptr<juce::DocumentWindow>& holder);
}
