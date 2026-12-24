#pragma once

#include "SessionController.h"

namespace mixchive
{
    // Listen links. KORD serves a bounce as a small private web page on this Mac's network
    // (http://<this Mac>:<port>/l/<secret>): anyone on the same Wi-Fi opens the link on their phone,
    // plays the song, and leaves comments at a moment in it. The comments come back into KORD as
    // notes on the timeline of the session the bounce came from. Each link has its own random secret;
    // only the shared bounce is served, and only while KORD is open.
    class ListenServer : private juce::Thread, private juce::Timer
    {
    public:
        static ListenServer& get();

        struct Comment { double time = 0; juce::String name, text; juce::int64 at = 0; bool imported = false; };
        struct Share
        {
            juce::String token, title;
            juce::File audio, session;
            juce::int64 created = 0;
            double seconds = 0;
            std::vector<Comment> comments;
        };

        bool start (juce::String& error);      // listens on the network (a free port from 8457 up)
        void stop();
        bool isRunning() const                  { return port > 0; }
        int getPort() const                     { return port; }

        static juce::String lanAddress();       // this Mac on the local network, e.g. 192.168.1.20; empty if offline
        juce::String linkFor (const juce::String& token) const;

        juce::String addShare (const juce::File& audio, const juce::String& title, const juce::File& session, double seconds);
        void removeShare (const juce::String& token);
        void sessionRenamed (const juce::File& from, const juce::File& to);   // its links and comments come along
        std::vector<Share> sharesFor (const juce::File& session) const;   // newest first
        bool hasShares() const                  { std::lock_guard<std::mutex> l (lock); return ! shares.empty(); }

        // The open session: its comments are added to it as timeline notes (checked every second).
        void attach (SessionController* s)      { attached = s; }
        int importInto (SessionController&);    // returns how many notes were added
        static juce::String noteText (const Comment&);

        std::function<void()> onChange;          // message thread: shares or comments changed

        //== The web side, without sockets (tests use this) ========================
        struct Request  { juce::String method, path; juce::StringPairArray headers; juce::String body; };
        struct Response
        {
            int status = 404;
            juce::String contentType = "text/plain; charset=utf-8";
            juce::MemoryBlock body;
            juce::File file;                     // when set: send these bytes of the file instead of body
            juce::int64 from = 0, length = 0, total = 0;
            bool partial = false;
        };
        Response respond (const Request&);

        // Other pages served by the same server (the booth remote). Called on the server's threads:
        // return true after filling the response for paths it owns.
        using Route = std::function<bool (const Request&, Response&)>;
        void setExtraRoute (Route r)            { std::lock_guard<std::mutex> l (lock); extraRoute = std::move (r); }
        void setStorageForTests (const juce::File& f)   { storage = f; shares.clear(); }

    private:
        ListenServer();
        ~ListenServer() override;
        void run() override;
        void timerCallback() override;
        void serve (std::unique_ptr<juce::StreamingSocket>);
        void load();
        void save();
        juce::String page (const Share&) const;

        mutable std::mutex lock;
        std::vector<Share> shares;
        juce::File storage;
        std::atomic<bool> dirty { false }, changed { false };
        std::unique_ptr<juce::StreamingSocket> listener;
        std::atomic<int> port { 0 };
        SessionController* attached = nullptr;
        Route extraRoute;
    };

    struct AppContext;
    void showListenShare (AppContext&, std::unique_ptr<juce::DocumentWindow>& holder);
}
