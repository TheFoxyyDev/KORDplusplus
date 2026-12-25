#include "FitWindow.h"
#include "ListenShare.h"
#include "Views.h"
#include "Theme.h"

#include <thread>

namespace mixchive
{
    using namespace juce;

    //==========================================================================
    ListenServer& ListenServer::get()
    {
        static ListenServer* server = new ListenServer();   // lives until KORD quits
        return *server;
    }

    ListenServer::ListenServer() : Thread ("KORD listen links")
    {
        storage = File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile ("Mixchive/listen-links.json");
        load();
        startTimer (1000);
    }

    ListenServer::~ListenServer()
    {
        stop();
    }

    String ListenServer::lanAddress()
    {
        // Prefer a private network address (Wi-Fi or Ethernet at home or in the studio).
        String fallback;
        for (auto& a : IPAddress::getAllAddresses (false))
        {
            auto s = a.toString();
            if (s.startsWith ("127.") || s.startsWith ("169.254.") || s == "0.0.0.0") continue;
            if (s.startsWith ("192.168.") || s.startsWith ("10.")) return s;
            if (s.startsWith ("172."))
            {
                auto second = s.fromFirstOccurrenceOf (".", false, false).upToFirstOccurrenceOf (".", false, false).getIntValue();
                if (second >= 16 && second <= 31) return s;
            }
            if (fallback.isEmpty()) fallback = s;
        }
        return fallback;
    }

    String ListenServer::linkFor (const String& token) const
    {
        auto ip = lanAddress();
        return "http://" + (ip.isEmpty() ? String ("localhost") : ip) + ":" + String (port.load()) + "/l/" + token;
    }

    bool ListenServer::start (String& error)
    {
        if (isRunning()) return true;
        for (int p = 8457; p < 8477; ++p)
        {
            auto s = std::make_unique<StreamingSocket>();
            if (s->createListener (p, {}))
            {
                listener = std::move (s);
                port = p;
                startThread();
                return true;
            }
        }
        error = "KORD couldn't open a network port for listen links (8457-8476 are all in use).";
        return false;
    }

    void ListenServer::stop()
    {
        signalThreadShouldExit();
        if (listener != nullptr) listener->close();
        stopThread (2000);
        listener.reset();
        port = 0;
    }

    void ListenServer::run()
    {
        while (! threadShouldExit() && listener != nullptr)
        {
            std::unique_ptr<StreamingSocket> client (listener->waitForNextConnection());
            if (client == nullptr) { if (threadShouldExit()) break; Thread::sleep (20); continue; }
            // Each visitor on its own thread: a phone asks for the page and for pieces of the audio at once.
            std::thread ([this, c = client.release()] { serve (std::unique_ptr<StreamingSocket> (c)); }).detach();
        }
    }

    //==========================================================================
    static String randomToken()
    {
        static const char* chars = "abcdefghijkmnpqrstuvwxyz23456789";
        Random r (Time::currentTimeMillis() ^ (int64) Time::getHighResolutionTicks() ^ (int64) (pointer_sized_int) &r);
        String t;
        for (int i = 0; i < 14; ++i) t << String::charToString ((juce_wchar) chars[r.nextInt (32)]);
        return t;
    }

    String ListenServer::addShare (const File& audio, const String& title, const File& session, double seconds)
    {
        Share s;
        s.token = randomToken();
        s.audio = audio;
        s.title = title;
        s.session = session;
        s.created = Time::currentTimeMillis();
        s.seconds = seconds;
        {
            std::lock_guard<std::mutex> l (lock);
            shares.push_back (s);
        }
        dirty = true;
        save();
        return s.token;
    }

    void ListenServer::removeShare (const String& token)
    {
        {
            std::lock_guard<std::mutex> l (lock);
            shares.erase (std::remove_if (shares.begin(), shares.end(), [&] (auto& s) { return s.token == token; }), shares.end());
        }
        save();
        if (onChange) onChange();
    }

    void ListenServer::sessionRenamed (const File& from, const File& to)
    {
        {
            std::lock_guard<std::mutex> l (lock);
            for (auto& s : shares)
                if (s.session == from) s.session = to;
        }
        save();
    }

    std::vector<ListenServer::Share> ListenServer::sharesFor (const File& session) const
    {
        std::vector<Share> out;
        std::lock_guard<std::mutex> l (lock);
        for (auto& s : shares)
            if (s.session == session) out.push_back (s);
        std::sort (out.begin(), out.end(), [] (auto& a, auto& b) { return a.created > b.created; });
        return out;
    }

    String ListenServer::noteText (const Comment& c)
    {
        return "Listen comment" + (c.name.isNotEmpty() ? " from " + c.name : String()) + ": " + c.text;
    }

    int ListenServer::importInto (SessionController& session)
    {
        if (session.isUntitled()) return 0;
        std::vector<Comment> toAdd;
        {
            std::lock_guard<std::mutex> l (lock);
            for (auto& s : shares)
                if (s.session == session.getFile())
                    for (auto& c : s.comments)
                        if (! c.imported) { toAdd.push_back (c); c.imported = true; }
        }
        for (auto& c : toAdd)
            session.addNote (c.time, noteText (c));
        if (! toAdd.empty()) { dirty = true; save(); }
        return (int) toAdd.size();
    }

    void ListenServer::timerCallback()
    {
        if (attached != nullptr)
        {
            auto n = importInto (*attached);
            if (n > 0 && attached->onMessage)
                attached->onMessage (String (n) + (n == 1 ? " new listen comment is" : " new listen comments are") + " on the timeline now.");
        }
        if (dirty.exchange (false)) save();
        if (changed.exchange (false) && onChange) onChange();
    }

    //== Storage ===============================================================
    void ListenServer::load()
    {
        auto json = JSON::parse (storage);
        std::lock_guard<std::mutex> l (lock);
        shares.clear();
        if (auto* arr = json.getArray())
            for (auto& v : *arr)
            {
                Share s;
                s.token = v["token"].toString();
                s.title = v["title"].toString();
                s.audio = File (v["audio"].toString());
                s.session = File (v["session"].toString());
                s.created = (int64) v["created"];
                s.seconds = (double) v["seconds"];
                if (auto* cs = v["comments"].getArray())
                    for (auto& c : *cs)
                        s.comments.push_back ({ (double) c["t"], c["name"].toString(), c["text"].toString(), (int64) c["at"], (bool) c["imported"] });
                if (s.token.isNotEmpty() && s.audio.existsAsFile()) shares.push_back (s);
            }
    }

    void ListenServer::save()
    {
        Array<var> arr;
        {
            std::lock_guard<std::mutex> l (lock);
            for (auto& s : shares)
            {
                auto* o = new DynamicObject();
                o->setProperty ("token", s.token);
                o->setProperty ("title", s.title);
                o->setProperty ("audio", s.audio.getFullPathName());
                o->setProperty ("session", s.session.getFullPathName());
                o->setProperty ("created", s.created);
                o->setProperty ("seconds", s.seconds);
                Array<var> cs;
                for (auto& c : s.comments)
                {
                    auto* co = new DynamicObject();
                    co->setProperty ("t", c.time);
                    co->setProperty ("name", c.name);
                    co->setProperty ("text", c.text);
                    co->setProperty ("at", c.at);
                    co->setProperty ("imported", c.imported);
                    cs.add (var (co));
                }
                o->setProperty ("comments", cs);
                arr.add (var (o));
            }
        }
        storage.getParentDirectory().createDirectory();
        storage.replaceWithText (JSON::toString (var (arr)));
    }

    //== HTTP ==================================================================
    static String statusText (int code)
    {
        switch (code)
        {
            case 200: return "OK";
            case 201: return "Created";
            case 206: return "Partial Content";
            case 400: return "Bad Request";
            case 404: return "Not Found";
            case 413: return "Payload Too Large";
            case 416: return "Range Not Satisfiable";
            default:  return "Error";
        }
    }

    static String htmlEscape (const String& s)
    {
        return s.replace ("&", "&amp;").replace ("<", "&lt;").replace (">", "&gt;").replace ("\"", "&quot;").replace ("'", "&#39;");
    }

    static MemoryBlock utf8 (const String& s)
    {
        return MemoryBlock (s.toRawUTF8(), s.getNumBytesAsUTF8());
    }

    ListenServer::Response ListenServer::respond (const Request& req)
    {
        Response res;
        auto path = req.path.upToFirstOccurrenceOf ("?", false, false);
        Route extra;
        {
            std::lock_guard<std::mutex> l (lock);
            extra = extraRoute;
        }
        if (extra != nullptr && extra (req, res))
            return res;
        if (! path.startsWith ("/l/")) { res.body = utf8 ("Not found"); return res; }
        auto rest = path.substring (3);
        auto token = rest.upToFirstOccurrenceOf ("/", false, false);
        auto what = rest.fromFirstOccurrenceOf ("/", false, false);

        Share share;
        {
            std::lock_guard<std::mutex> l (lock);
            auto it = std::find_if (shares.begin(), shares.end(), [&] (auto& s) { return s.token == token; });
            if (it == shares.end()) { res.body = utf8 ("This listen link has ended."); return res; }
            share = *it;
        }

        if (req.method == "GET" && what.isEmpty())
        {
            res.status = 200;
            res.contentType = "text/html; charset=utf-8";
            res.body = utf8 (page (share));
            return res;
        }

        if (req.method == "GET" && what == "audio")
        {
            auto total = share.audio.getSize();
            if (total <= 0) { res.body = utf8 ("The bounce is gone."); return res; }
            res.file = share.audio;
            res.total = total;
            res.contentType = share.audio.hasFileExtension ("m4a") ? "audio/mp4" : share.audio.hasFileExtension ("mp3") ? "audio/mpeg" : "audio/wav";
            auto range = req.headers.getValue ("range", {}).trim();
            if (range.startsWithIgnoreCase ("bytes="))
            {
                auto spec = range.substring (6).upToFirstOccurrenceOf (",", false, false);
                int64 from = 0, to = total - 1;
                auto a = spec.upToFirstOccurrenceOf ("-", false, false).trim(), b = spec.fromFirstOccurrenceOf ("-", false, false).trim();
                if (a.isEmpty()) { from = jmax ((int64) 0, total - b.getLargeIntValue()); }   // the last N bytes
                else { from = a.getLargeIntValue(); if (b.isNotEmpty()) to = jmin (total - 1, b.getLargeIntValue()); }
                if (from >= total || from > to)
                {
                    res.status = 416;
                    res.file = File();
                    return res;
                }
                res.status = 206;
                res.partial = true;
                res.from = from;
                res.length = to - from + 1;
            }
            else
            {
                res.status = 200;
                res.from = 0;
                res.length = total;
            }
            return res;
        }

        if (what == "comments")
        {
            if (req.method == "POST")
            {
                if (req.body.length() > 4000) { res.status = 413; return res; }
                auto v = JSON::parse (req.body);
                auto text = v["text"].toString().trim().substring (0, 500);
                auto name = v["name"].toString().trim().substring (0, 40);
                auto t = jlimit (0.0, jmax (0.0, share.seconds + 5.0), (double) v["t"]);
                if (text.isEmpty()) { res.status = 400; res.body = utf8 ("Write something first."); return res; }
                {
                    std::lock_guard<std::mutex> l (lock);
                    for (auto& s : shares)
                        if (s.token == token)
                            s.comments.push_back ({ t, name, text, Time::currentTimeMillis(), false });
                }
                dirty = true;
                changed = true;
                res.status = 201;
            }
            else res.status = 200;

            Array<var> arr;
            {
                std::lock_guard<std::mutex> l (lock);
                for (auto& s : shares)
                    if (s.token == token)
                        for (auto& c : s.comments)
                        {
                            auto* o = new DynamicObject();
                            o->setProperty ("t", c.time);
                            o->setProperty ("name", c.name);
                            o->setProperty ("text", c.text);
                            arr.add (var (o));
                        }
            }
            res.contentType = "application/json; charset=utf-8";
            res.body = utf8 (JSON::toString (var (arr), true));
            return res;
        }

        res.body = utf8 ("Not found");
        return res;
    }

    void ListenServer::serve (std::unique_ptr<StreamingSocket> socket)
    {
        // Read the request: headers up to the blank line, then the body (small: comments only).
        MemoryBlock buf;
        char chunk[4096];
        int headerEnd = -1;
        auto deadline = Time::getMillisecondCounter() + 8000;
        while (headerEnd < 0 && buf.getSize() < 16384 && Time::getMillisecondCounter() < deadline)
        {
            if (socket->waitUntilReady (true, 1000) <= 0) continue;
            auto n = socket->read (chunk, sizeof (chunk), false);
            if (n <= 0) return;
            buf.append (chunk, (size_t) n);
            auto text = String::fromUTF8 ((const char*) buf.getData(), (int) buf.getSize());
            headerEnd = text.indexOf ("\r\n\r\n");
        }
        if (headerEnd < 0) return;

        auto all = String::fromUTF8 ((const char*) buf.getData(), (int) buf.getSize());
        auto head = all.substring (0, headerEnd);
        auto lines = StringArray::fromLines (head);
        Request req;
        auto first = StringArray::fromTokens (lines[0], " ", {});
        req.method = first[0].toUpperCase();
        req.path = URL::removeEscapeChars (first[1]);
        for (int i = 1; i < lines.size(); ++i)
            if (lines[i].containsChar (':'))
                req.headers.set (lines[i].upToFirstOccurrenceOf (":", false, false).trim().toLowerCase(), lines[i].fromFirstOccurrenceOf (":", false, false).trim());

        auto contentLength = jlimit (0, 8000, req.headers.getValue ("content-length", "0").getIntValue());
        auto bodyStart = (size_t) head.getNumBytesAsUTF8() + 4;
        while (buf.getSize() < bodyStart + (size_t) contentLength && Time::getMillisecondCounter() < deadline)
        {
            if (socket->waitUntilReady (true, 1000) <= 0) continue;
            auto n = socket->read (chunk, sizeof (chunk), false);
            if (n <= 0) break;
            buf.append (chunk, (size_t) n);
        }
        if (buf.getSize() > bodyStart)
            req.body = String::fromUTF8 ((const char*) buf.getData() + bodyStart, (int) jmin ((size_t) contentLength, buf.getSize() - bodyStart));

        auto res = respond (req);

        auto bodyLength = res.file.existsAsFile() ? res.length : (int64) res.body.getSize();
        String h;
        h << "HTTP/1.1 " << res.status << " " << statusText (res.status) << "\r\n"
          << "Content-Type: " << res.contentType << "\r\n"
          << "Content-Length: " << String (bodyLength) << "\r\n"
          << "Cache-Control: no-store\r\n"
          << "Connection: close\r\n";
        if (res.file.existsAsFile())
            h << "Accept-Ranges: bytes\r\n";
        if (res.partial)
            h << "Content-Range: bytes " << String (res.from) << "-" << String (res.from + res.length - 1) << "/" << String (res.total) << "\r\n";
        if (res.status == 416)
            h << "Content-Range: bytes */" << String (res.total) << "\r\n";
        h << "\r\n";

        auto sendAll = [&] (const void* data, int size)
        {
            auto* p = (const char*) data;
            while (size > 0)
            {
                auto n = socket->write (p, size);
                if (n <= 0) return false;
                p += n; size -= n;
            }
            return true;
        };

        if (! sendAll (h.toRawUTF8(), (int) h.getNumBytesAsUTF8())) return;
        if (req.method == "HEAD") return;

        if (res.file.existsAsFile())
        {
            FileInputStream in (res.file);
            if (! in.openedOk() || ! in.setPosition (res.from)) return;
            auto left = res.length;
            HeapBlock<char> block (65536);
            while (left > 0)
            {
                auto n = in.read (block.get(), (int) jmin ((int64) 65536, left));
                if (n <= 0 || ! sendAll (block.get(), n)) return;
                left -= n;
            }
        }
        else if (res.body.getSize() > 0)
            sendAll (res.body.getData(), (int) res.body.getSize());
    }

    //== The page the phone sees ===============================================
    String ListenServer::page (const Share& s) const
    {
        String html = R"HTML(<!DOCTYPE html>
<html lang="en"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="robots" content="noindex"><title>{{TITLE}}</title>
<style>
:root{--bg:#09090b;--card:#141418;--line:#26262c;--text:#f4f4f6;--dim:#9a9aa3;--accent:#59b8ff}
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
body{margin:0;background:radial-gradient(1200px 500px at 50% -200px,#1b2a3a 0,var(--bg) 60%);color:var(--text);
font:16px/1.4 -apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif;min-height:100vh;padding:24px 16px 40px}
.wrap{max-width:560px;margin:0 auto}
.brand{font-weight:800;letter-spacing:.18em;font-size:12px;color:var(--dim)}
h1{font-size:26px;margin:6px 0 2px;line-height:1.15;word-wrap:break-word}
.sub{color:var(--dim);font-size:13px;margin-bottom:22px}
.card{background:var(--card);border:1px solid var(--line);border-radius:18px;padding:18px}
.player{display:flex;align-items:center;gap:16px}
#play{width:64px;height:64px;border-radius:50%;border:0;background:var(--accent);color:#06121c;flex:none;
box-shadow:0 8px 30px rgba(89,184,255,.35);display:grid;place-items:center;cursor:pointer}
#play svg{width:26px;height:26px}
.track{flex:1;min-width:0}
.bar{position:relative;height:34px;cursor:pointer;touch-action:none}
.rail{position:absolute;left:0;right:0;top:14px;height:6px;border-radius:3px;background:#2a2a31}
.fill{position:absolute;left:0;top:14px;height:6px;border-radius:3px;background:var(--accent);width:0}
.knob{position:absolute;top:9px;width:16px;height:16px;border-radius:50%;background:#fff;margin-left:-8px;left:0;box-shadow:0 2px 8px rgba(0,0,0,.5)}
.dot{position:absolute;top:2px;width:8px;height:8px;border-radius:50%;background:#ffb526;margin-left:-4px}
.times{display:flex;justify-content:space-between;color:var(--dim);font:12px ui-monospace,Menlo,monospace}
.compose{margin-top:16px}
.at{font-size:12px;color:var(--dim);margin-bottom:6px}
textarea,input{width:100%;background:#0d0d10;border:1px solid var(--line);border-radius:12px;color:var(--text);
font:inherit;padding:12px;outline:none}
textarea:focus,input:focus{border-color:var(--accent)}
textarea{min-height:74px;resize:vertical}
.row{display:flex;gap:8px;margin-top:8px}
.row input{flex:1}
button.send{border:0;border-radius:12px;background:var(--accent);color:#06121c;font-weight:700;padding:0 18px;cursor:pointer}
button.send:disabled{opacity:.4}
.list{margin-top:18px}
.c{display:flex;gap:12px;padding:12px 4px;border-top:1px solid var(--line);cursor:pointer}
.c:first-child{border-top:0}
.t{font:12px ui-monospace,Menlo,monospace;color:var(--accent);background:rgba(89,184,255,.12);border-radius:8px;padding:3px 7px;height:fit-content}
.who{font-size:12px;color:var(--dim)}
.empty{color:var(--dim);font-size:14px;padding:8px 4px}
.note{color:var(--dim);font-size:12px;text-align:center;margin-top:22px}
</style></head><body><div class="wrap">
<div class="brand">KORD &middot; LISTEN</div>
<h1>{{TITLE}}</h1><div class="sub">{{WHEN}}</div>
<div class="card">
 <div class="player">
  <button id="play" aria-label="Play"><svg viewBox="0 0 24 24" fill="currentColor"><path id="icon" d="M8 5v14l11-7z"/></svg></button>
  <div class="track"><div class="bar" id="bar"><div class="rail"></div><div class="fill" id="fill"></div><div id="dots"></div><div class="knob" id="knob"></div></div>
  <div class="times"><span id="cur">0:00</span><span id="dur">{{DURTEXT}}</span></div></div>
 </div>
 <div class="compose">
  <div class="at" id="at">Comment at 0:00</div>
  <textarea id="text" maxlength="500" placeholder="What do you hear here? (vocal louder, cut this, love this part...)"></textarea>
  <div class="row"><input id="name" maxlength="40" placeholder="Your name"><button class="send" id="send">Send</button></div>
 </div>
</div>
<div class="list card" id="list" style="margin-top:14px"><div class="empty">No comments yet. Pause where you want to say something.</div></div>
<div class="note">Private link from KORD. Comments go straight to the session as notes on the timeline.</div>
</div>
<audio id="a" preload="metadata" src="{{AUDIO}}"></audio>
<script>
const a=document.getElementById('a'),dur={{DURATION}};let comments=[];
const fmt=s=>{s=Math.max(0,Math.floor(s));return Math.floor(s/60)+':'+String(s%60).padStart(2,'0')};
const len=()=>isFinite(a.duration)&&a.duration>0?a.duration:dur;
const nameEl=document.getElementById('name');nameEl.value=localStorage.getItem('kordName')||'';
document.getElementById('play').onclick=()=>a.paused?a.play():a.pause();
a.onplay=()=>document.getElementById('icon').setAttribute('d','M7 5h4v14H7zM13 5h4v14h-4z');
a.onpause=()=>document.getElementById('icon').setAttribute('d','M8 5v14l11-7z');
function draw(){const p=len()?a.currentTime/len():0;document.getElementById('fill').style.width=(p*100)+'%';
document.getElementById('knob').style.left=(p*100)+'%';document.getElementById('cur').textContent=fmt(a.currentTime);
document.getElementById('at').textContent='Comment at '+fmt(a.currentTime);document.getElementById('dur').textContent=fmt(len())}
a.ontimeupdate=draw;a.onloadedmetadata=()=>{draw();dots()};
const bar=document.getElementById('bar');
function seek(e){const r=bar.getBoundingClientRect();const x=(e.touches?e.touches[0].clientX:e.clientX)-r.left;a.currentTime=Math.max(0,Math.min(1,x/r.width))*len();draw()}
let dragging=false;bar.addEventListener('pointerdown',e=>{dragging=true;seek(e)});addEventListener('pointermove',e=>{if(dragging)seek(e)});addEventListener('pointerup',()=>dragging=false);
function esc(s){const d=document.createElement('div');d.textContent=s;return d.innerHTML}
function dots(){document.getElementById('dots').innerHTML=comments.map(c=>'<div class="dot" style="left:'+(Math.min(1,c.t/len())*100)+'%"></div>').join('')}
function render(){const l=document.getElementById('list');if(!comments.length){l.innerHTML='<div class="empty">No comments yet. Pause where you want to say something.</div>';return}
l.innerHTML=comments.slice().sort((x,y)=>x.t-y.t).map(c=>'<div class="c" data-t="'+c.t+'"><span class="t">'+fmt(c.t)+'</span><div><div>'+esc(c.text)+'</div>'+(c.name?'<div class="who">'+esc(c.name)+'</div>':'')+'</div></div>').join('');
l.querySelectorAll('.c').forEach(el=>el.onclick=()=>{a.currentTime=+el.dataset.t;draw()});dots()}
async function load(){try{const r=await fetch('{{BASE}}/comments',{cache:'no-store'});if(r.ok){comments=await r.json();render()}}catch(e){}}
document.getElementById('send').onclick=async()=>{const t=document.getElementById('text');if(!t.value.trim())return;
const b=document.getElementById('send');b.disabled=true;localStorage.setItem('kordName',nameEl.value);
try{const r=await fetch('{{BASE}}/comments',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({t:a.currentTime,name:nameEl.value,text:t.value})});
if(r.ok){comments=await r.json();t.value='';render()}else alert('Could not send: is KORD still open?')}catch(e){alert('Could not send: is KORD still open, and are you on the same Wi-Fi?')}b.disabled=false};
load();setInterval(load,5000);draw();
</script></body></html>)HTML";

        auto base = "/l/" + s.token;
        auto durText = String ((int) s.seconds / 60) + ":" + String ((int) s.seconds % 60).paddedLeft ('0', 2);
        return html.replace ("{{TITLE}}", htmlEscape (s.title))
                   .replace ("{{WHEN}}", htmlEscape ("Shared " + Time (s.created).formatted ("%d %b %Y, %H:%M")))
                   .replace ("{{DURTEXT}}", durText)
                   .replace ("{{DURATION}}", String (s.seconds, 2))
                   .replace ("{{AUDIO}}", base + "/audio")
                   .replace ("{{BASE}}", base);
    }

    //==========================================================================
    // The window: bounce this version and share it, see the links and the comments that came back.
    class ListenSharePanel : public Component, private Timer
    {
    public:
        explicit ListenSharePanel (AppContext& c) : ctx (c)
        {
            for (auto* b : { &shareButton, &copyButton, &openButton })
                addAndMakeVisible (*b);
            shareButton.setColour (TextButton::buttonColourId, theme::accent);
            shareButton.setColour (TextButton::textColourOffId, theme::bg);
            shareButton.onClick = [this] { shareNow(); };
            copyButton.onClick = [this] { if (current.isNotEmpty()) { SystemClipboard::copyTextToClipboard (current); ctx.showMessage ("Link copied. Send it to the artist."); } };
            openButton.onClick = [this] { if (current.isNotEmpty()) URL (current).launchInDefaultBrowser(); };
            addAndMakeVisible (linkBox);
            linkBox.setReadOnly (true);
            linkBox.setFont (theme::mono (14.0f));
            linkBox.setColour (TextEditor::backgroundColourId, theme::bg);
            linkBox.setColour (TextEditor::outlineColourId, theme::line);
            addAndMakeVisible (status);
            status.setFont (theme::ui (12.5f));
            status.setColour (Label::textColourId, theme::dim);
            status.setJustificationType (Justification::topLeft);
            ListenServer::get().onChange = [this] { refresh(); };
            refresh();
            startTimer (2000);
        }

        ~ListenSharePanel() override { ListenServer::get().onChange = nullptr; }

        void paint (Graphics& g) override
        {
            g.fillAll (theme::bg);
            auto r = getLocalBounds().reduced (24, 18);
            g.setColour (theme::text);
            g.setFont (theme::ui (20.0f, true));
            g.drawText ("Share a listen link", r.removeFromTop (30), Justification::centredLeft);
            g.setColour (theme::dim);
            g.setFont (theme::ui (13.0f));
            g.drawFittedText ("Bounces the song as it sounds now and gives you a private link. The artist opens it on their phone, "
                              "plays it, and leaves comments at a moment in the song. They come back here as notes on the timeline.",
                              r.removeFromTop (54), Justification::topLeft, 3);

            // links and comments for this song
            auto list = listArea();
            g.setColour (theme::dim);
            g.setFont (theme::ui (10.5f, true));
            g.drawText ("LINKS FOR THIS SONG", list.removeFromTop (20), Justification::centredLeft);
            rows.clear();
            if (shares.empty())
            {
                g.setFont (theme::ui (13.0f));
                g.drawText ("None yet.", list.removeFromTop (24), Justification::centredLeft);
            }
            for (size_t i = 0; i < shares.size() && list.getHeight() > 30; ++i)
            {
                auto& s = shares[i];
                auto row = list.removeFromTop (30);
                g.setColour (i % 2 ? theme::panel : theme::raised);
                g.fillRoundedRectangle (row.toFloat(), 6.0f);
                auto stop = row.removeFromRight (96).reduced (6, 4);
                auto copy = row.removeFromRight (70).reduced (6, 4);
                rows.push_back ({ s.token, copy, stop });
                g.setColour (theme::text);
                g.setFont (theme::ui (13.0f));
                g.drawText (Time (s.created).formatted ("%d %b, %H:%M") + "   " + String ((int) s.comments.size()) + " comment" + (s.comments.size() == 1 ? "" : "s"),
                            row.reduced (10, 0), Justification::centredLeft);
                for (auto [b, label] : { std::pair { copy, "Copy" }, std::pair { stop, "Stop sharing" } })
                {
                    g.setColour (theme::line);
                    g.drawRoundedRectangle (b.toFloat(), 5.0f, 1.0f);
                    g.setColour (theme::dim);
                    g.setFont (theme::ui (11.5f));
                    g.drawText (label, b, Justification::centred);
                }
                list.removeFromTop (4);
            }

            list.removeFromTop (10);
            g.setColour (theme::dim);
            g.setFont (theme::ui (10.5f, true));
            g.drawText ("COMMENTS", list.removeFromTop (20), Justification::centredLeft);
            std::vector<std::pair<double, String>> all;
            for (auto& s : shares)
                for (auto& c : s.comments)
                    all.push_back ({ c.time, (c.name.isNotEmpty() ? c.name + ": " : String()) + c.text });
            std::sort (all.begin(), all.end(), [] (auto& a, auto& b) { return a.first < b.first; });
            if (all.empty())
            {
                g.setFont (theme::ui (13.0f));
                g.drawText ("Nothing yet. They also show up as flags in the ruler.", list.removeFromTop (24), Justification::centredLeft);
            }
            for (auto& [t, text] : all)
            {
                if (list.getHeight() < 22) break;
                auto row = list.removeFromTop (22);
                g.setColour (theme::accent);
                g.setFont (theme::mono (11.5f));
                g.drawText (String ((int) t / 60) + ":" + String ((int) t % 60).paddedLeft ('0', 2), row.removeFromLeft (48), Justification::centredLeft);
                g.setColour (theme::text);
                g.setFont (theme::ui (13.0f));
                g.drawText (text, row, Justification::centredLeft, true);
            }
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (24, 18);
            r.removeFromTop (92);
            auto top = r.removeFromTop (40);
            shareButton.setBounds (top.removeFromLeft (240));
            r.removeFromTop (12);
            auto link = r.removeFromTop (34);
            openButton.setBounds (link.removeFromRight (70));
            link.removeFromRight (6);
            copyButton.setBounds (link.removeFromRight (90));
            link.removeFromRight (6);
            linkBox.setBounds (link);
            r.removeFromTop (6);
            status.setBounds (r.removeFromTop (54));
        }

        void mouseUp (const MouseEvent& e) override
        {
            for (auto& row : rows)
            {
                if (row.copy.contains (e.getPosition()))
                {
                    SystemClipboard::copyTextToClipboard (ListenServer::get().linkFor (row.token));
                    ctx.showMessage ("Link copied.");
                }
                if (row.stop.contains (e.getPosition()))
                {
                    ListenServer::get().removeShare (row.token);
                    if (current.endsWith (row.token)) { current = {}; linkBox.setText ({}); }
                    ctx.showMessage ("That link no longer works. The bounce file stays in the project's Bounces folder.");
                }
            }
        }

    private:
        struct Row { String token; Rectangle<int> copy, stop; };

        Rectangle<int> listArea() const
        {
            auto r = getLocalBounds().reduced (24, 18);
            r.removeFromTop (92 + 40 + 12 + 34 + 6 + 54 + 8);
            return r;
        }

        void refresh()
        {
            shares = ListenServer::get().sharesFor (ctx.session.getFile());
            auto& server = ListenServer::get();
            String s;
            if (! server.isRunning()) s = "Not sharing yet.";
            else if (ListenServer::lanAddress().isEmpty()) s = "This Mac isn't on a network, so phones can't reach the link.";
            else s = "Works on phones and computers on the same Wi-Fi as this Mac, while KORD is open. "
                     "If macOS asks whether KORD may accept incoming connections, click Allow.";
            status.setText (s, dontSendNotification);
            repaint();
        }

        void timerCallback() override { refresh(); }

        void shareNow()
        {
            auto& session = ctx.session;
            if (session.isUntitled())
            {
                ctx.showMessage ("Save the session first (Cmd+S), so comments can find their way back to it.");
                return;
            }
            String error;
            if (! ListenServer::get().start (error)) { ctx.showMessage (error); return; }
            if (session.isPlaying()) session.getEdit().getTransport().stop (false, false);

            SessionController::BounceOptions o;
            o.format = SessionController::BounceOptions::Format::aac256;
            shareButton.setEnabled (false);
            status.setText ("Bouncing...", dontSendNotification);
            auto result = session.bounce (o, [this] (const String& m) { status.setText (m, dontSendNotification); });
            shareButton.setEnabled (true);
            if (result.files.isEmpty())
            {
                ctx.showMessage (result.problems.isEmpty() ? String ("The bounce failed.") : result.problems[0]);
                refresh();
                return;
            }
            File audio (result.files[0]);
            double seconds = 0;
            {
                AudioFormatManager fm;
                fm.registerBasicFormats();
                if (auto reader = std::unique_ptr<AudioFormatReader> (fm.createReaderFor (audio)))
                    seconds = (double) reader->lengthInSamples / reader->sampleRate;
                if (seconds <= 0) seconds = session.getEdit().getLength().inSeconds();
            }
            auto title = session.getFile().getFileNameWithoutExtension();
            auto token = ListenServer::get().addShare (audio, title, session.getFile(), seconds);
            current = ListenServer::get().linkFor (token);
            linkBox.setText (current, dontSendNotification);
            SystemClipboard::copyTextToClipboard (current);
            ctx.showMessage ("Listen link ready and copied: " + current);
            refresh();
        }

        AppContext& ctx;
        TextButton shareButton { "Bounce and share this version" }, copyButton { "Copy link" }, openButton { "Open" };
        TextEditor linkBox;
        Label status;
        String current;
        std::vector<ListenServer::Share> shares;
        std::vector<Row> rows;
    };

    void showListenShare (AppContext& ctx, std::unique_ptr<DocumentWindow>& holder)
    {
        struct Window : public FittedWindow
        {
            explicit Window (AppContext& c) : FittedWindow ("Share a listen link", theme::bg, DocumentWindow::closeButton)
            {
                setUsingNativeTitleBar (true);
                setContentOwned (new ListenSharePanel (c), true);
                setResizable (true, false);
                fitToScreen ({ 620, 640 }, { 620, 600 }, { 520, 520 }, { 1200, 1400 });
            }
            void closeButtonPressed() override { setVisible (false); }
        };
        if (holder == nullptr) holder = std::make_unique<Window> (ctx);
        holder->setVisible (true);
        holder->toFront (true);
    }
}
