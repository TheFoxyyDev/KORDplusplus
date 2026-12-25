#include "FitWindow.h"
#include "Booth.h"
#include "MasterGuard.h"
#include "QrCode.h"
#include "Theme.h"
#include "Views.h"

namespace mixchive
{
    using namespace juce;

    static MemoryBlock boothUtf8 (const String& s)
    {
        MemoryBlock b;
        b.append (s.toRawUTF8(), s.getNumBytesAsUTF8());
        return b;
    }

    BoothRemote& BoothRemote::get()
    {
        static BoothRemote b;
        return b;
    }

    void BoothRemote::attach (SessionController* s)
    {
        session = s;
        if (s == nullptr)
        {
            stop();
            ListenServer::get().setExtraRoute (nullptr);
        }
        else
        {
            ListenServer::get().setExtraRoute ([] (const ListenServer::Request& q, ListenServer::Response& r) { return BoothRemote::get().route (q, r); });
        }
    }

    bool BoothRemote::start (String& error)
    {
        if (session == nullptr) { error = "No session is open."; return false; }
        auto& server = ListenServer::get();
        if (! server.isRunning() && ! server.start (error))
            return false;
        {
            std::lock_guard<std::mutex> l (lock);
            secret = Uuid().toString().removeCharacters ("-").substring (0, 16);
        }
        on = true;
        timerCallback();
        startTimerHz (10);
        return true;
    }

    void BoothRemote::stop()
    {
        on = false;
        stopTimer();
        std::lock_guard<std::mutex> l (lock);
        secret.clear();
        cachedState.clear();
    }

    String BoothRemote::link() const
    {
        auto& server = ListenServer::get();
        auto t = token();
        if (t.isEmpty() || ! server.isRunning()) return {};
        auto host = ListenServer::lanAddress();
        return "http://" + (host.isNotEmpty() ? host : String ("127.0.0.1")) + ":" + String (server.getPort()) + "/b/" + t;
    }

    bool BoothRemote::phoneConnected() const
    {
        return on.load() && Time::currentTimeMillis() - lastPoll.load() < 3000;
    }

    //== State =================================================================
    String BoothRemote::stateJson()
    {
        if (session == nullptr) return "{}";
        auto& s = *session;
        auto& edit = s.getEdit();
        auto& t = edit.getTransport();
        auto pos = t.getPosition().inSeconds();

        DynamicObject::Ptr o = new DynamicObject();
        o->setProperty ("playing", t.isPlaying());
        o->setProperty ("recording", s.isRecording());
        o->setProperty ("pos", pos);
        o->setProperty ("bpm", s.getBpm());
        o->setProperty ("bar", s.barLabel (pos));
        o->setProperty ("song", s.getFile() == File() ? String ("Untitled session") : s.getFile().getFileNameWithoutExtension());
        o->setProperty ("tracking", s.isTrackingMode());

        Array<var> lines, pins;
        for (auto& line : s.getLyricLines()) lines.add (line);
        for (auto p : s.getLyricPins()) pins.add (p);
        o->setProperty ("lines", lines);
        o->setProperty ("pins", pins);
        o->setProperty ("line", s.lyricLineAt (pos));
        o->setProperty ("redo", redoTarget());
        o->setProperty ("punching", restore.active);

        if (auto* g = s.masterGuard()) o->setProperty ("level", g->listenLevelDb());
        if (auto* rec = s.getRecTrack())
            if (auto* v = s.volumeFor (rec))
                o->setProperty ("voice", v->getVolumeDb());
        return JSON::toString (var (o.get()), true);
    }

    void BoothRemote::timerCallback()
    {
        if (session == nullptr) return;
        auto& t = session->getEdit().getTransport();

        if (t.isPlaying())
        {
            auto line = session->lyricLineAt (t.getPosition().inSeconds());
            if (line >= 0) lastSungLine = line;
        }

        // A punch-in from the phone: put your loop and record options back once it's stopped.
        if (restore.active)
        {
            if (t.isPlaying()) restore.started = true;
            else if (restore.started)
            {
                t.setLoopRange (restore.loop);
                t.looping = restore.looping;
                session->recordOptions.punch = restore.punch;
                session->recordOptions.preRollBars = restore.preRoll;
                session->recordOptions.countInBars = restore.countIn;
                session->getEdit().recordingPunchInOut = restore.punch;
                restore = {};
            }
        }

        auto json = on.load() ? stateJson() : String();
        std::lock_guard<std::mutex> l (lock);
        cachedState = json;
    }

    int BoothRemote::redoTarget()
    {
        if (session == nullptr) return -1;
        auto& t = session->getEdit().getTransport();
        if (t.isPlaying())
        {
            auto line = session->lyricLineAt (t.getPosition().inSeconds());
            if (line >= 0) return line;
        }
        if (lastSungLine >= 0) return lastSungLine;
        return session->lyricLineAt (t.getPosition().inSeconds());
    }

    String BoothRemote::punchLine (int line)
    {
        if (session == nullptr) return "No session is open.";
        auto& s = *session;
        auto pins = s.getLyricPins();
        auto lines = s.getLyricLines();
        if (line < 0 || line >= (int) pins.size() || line >= lines.size())
            return "Tap a lyric line first.";
        auto start = pins[(size_t) line];
        if (start < 0)
            return "This line has no time yet. In KORD, press T in Lyrics as the line starts to pin it.";

        auto bar = 4.0 * 60.0 / jmax (20.0, s.getBpm());
        auto end = start + 2.0 * bar;
        double nextPin = -1.0;
        for (auto p : pins)
            if (p > start + 0.05 && (nextPin < 0 || p < nextPin))
                nextPin = p;
        if (nextPin > 0) end = nextPin;

        auto& t = s.getEdit().getTransport();
        if (s.isRecording() || t.isPlaying())
            s.stopTransport();

        if (! restore.active)
            restore = { true, t.getLoopRange(), t.looping.get(), s.recordOptions.punch, s.recordOptions.preRollBars, s.recordOptions.countInBars, false };
        restore.started = false;

        // A short breath before the line, so the first word isn't cut.
        auto in = jmax (0.0, start - 0.15);
        t.setLoopRange ({ te::TimePosition::fromSeconds (in), te::TimePosition::fromSeconds (end) });
        t.looping = false;
        s.recordOptions.punch = true;
        s.recordOptions.preRollBars = jmax (1, s.recordOptions.preRollBars);
        s.recordOptions.countInBars = 0;   // the pre-roll is the lead-in
        t.setPosition (te::TimePosition::fromSeconds (in));
        s.startRecording();
        if (! s.isRecording() && ! t.isPlaying())
        {
            // Didn't start (no input chosen): put everything back now.
            t.setLoopRange (restore.loop);
            t.looping = restore.looping;
            s.recordOptions.punch = restore.punch;
            s.recordOptions.preRollBars = restore.preRoll;
            s.recordOptions.countInBars = restore.countIn;
            restore = {};
            return "KORD couldn't start recording. Ask the engineer to choose your mic input on the REC track.";
        }

        auto text = lines[line].trim();
        if (text.length() > 40) text = text.substring (0, 38) + "...";
        if (s.onMessage) s.onMessage ("Booth: punching in on line " + String (line + 1) + " (\"" + text + "\") after a 1-bar lead-in.");
        return "Punching in on line " + String (line + 1) + " after a bar of lead-in.";
    }

    String BoothRemote::run (const var& cmd)
    {
        if (session == nullptr) return "KORD has no session open.";
        auto& s = *session;
        auto& t = s.getEdit().getTransport();
        auto c = cmd.getProperty ("c", {}).toString();

        if (c == "play")
        {
            if (s.isRecording()) { s.stopTransport(); return "Stopped recording."; }
            s.togglePlay();
            return t.isPlaying() ? "Playing." : "Paused.";
        }
        if (c == "stop")
        {
            if (t.isPlaying() || s.isRecording()) s.stopTransport();
            else t.setPosition (te::TimePosition());
            return "Stopped.";
        }
        if (c == "record")
        {
            if (s.isRecording()) { s.stopTransport(); return "Recording stopped."; }
            if (s.getInputNames().isEmpty()) return "No audio input. Ask the engineer to connect the interface.";
            s.startRecording();
            if (s.onMessage) s.onMessage ("Booth: recording started from the phone.");
            return s.isRecording() || t.isPlaying() ? "Recording." : "KORD couldn't start recording. Ask the engineer to choose your mic input on the REC track.";
        }
        if (c == "redo")
        {
            auto line = redoTarget();
            if (line < 0) return "No lyric line here yet. Tap a line in the lyrics instead.";
            return punchLine (line);
        }
        if (c == "punch")
            return punchLine ((int) cmd.getProperty ("line", -1));
        if (c == "jump")
        {
            auto pins = s.getLyricPins();
            auto line = (int) cmd.getProperty ("line", -1);
            if (line < 0 || line >= (int) pins.size() || pins[(size_t) line] < 0) return "This line has no time yet.";
            auto bar = 4.0 * 60.0 / jmax (20.0, s.getBpm());
            t.setPosition (te::TimePosition::fromSeconds (jmax (0.0, pins[(size_t) line] - bar)));
            if (! t.isPlaying()) s.togglePlay();
            lastSungLine = line;
            return "Playing from a bar before line " + String (line + 1) + ".";
        }
        if (c == "level")
        {
            if (auto* g = s.masterGuard()) { g->setListenLevelDb ((float) (double) cmd.getProperty ("db", 0.0)); return {}; }
            return "The master has no level control.";
        }
        if (c == "voice")
        {
            if (auto* rec = s.getRecTrack())
                if (auto* v = s.volumeFor (rec)) { v->setVolumeDb ((float) jlimit (-40.0, 6.0, (double) cmd.getProperty ("db", 0.0))); return {}; }
            return "There's no REC track in this session.";
        }
        return "Unknown command.";
    }

    //== Web side ===============================================================
    bool BoothRemote::route (const ListenServer::Request& req, ListenServer::Response& res)
    {
        auto path = req.path.upToFirstOccurrenceOf ("?", false, false);
        if (! path.startsWith ("/b/"))
            return false;

        auto rest = path.substring (3);
        auto tok = rest.upToFirstOccurrenceOf ("/", false, false);
        auto what = rest.fromFirstOccurrenceOf ("/", false, false);
        {
            std::lock_guard<std::mutex> l (lock);
            if (! on.load() || secret.isEmpty() || tok != secret)
            {
                res.status = 404;
                res.body = boothUtf8 ("This booth link has ended. Ask the engineer for a new one.");
                return true;
            }
        }

        if (req.method == "GET" && what.isEmpty())
        {
            res.status = 200;
            res.contentType = "text/html; charset=utf-8";
            res.body = boothUtf8 (page().replace ("{{BASE}}", "/b/" + tok));
            return true;
        }
        if (req.method == "GET" && what == "state")
        {
            lastPoll = Time::currentTimeMillis();
            String json;
            {
                std::lock_guard<std::mutex> l (lock);
                json = cachedState;
            }
            res.status = 200;
            res.contentType = "application/json; charset=utf-8";
            res.body = boothUtf8 (json.isEmpty() ? "{}" : json);
            return true;
        }
        if (req.method == "POST" && what == "cmd")
        {
            lastPoll = Time::currentTimeMillis();
            auto cmd = JSON::parse (req.body);
            if (! cmd.isObject()) { res.status = 400; res.body = boothUtf8 ("Bad command"); return true; }

            struct Result { WaitableEvent done; String message; };
            auto result = std::make_shared<Result>();
            if (MessageManager::getInstance()->isThisTheMessageThread())
                result->message = run (cmd);
            else
            {
                MessageManager::callAsync ([result, cmd]
                {
                    auto& b = BoothRemote::get();
                    result->message = b.run (cmd);
                    b.refreshState();
                    result->done.signal();
                });
                if (! result->done.wait (3000))
                    result->message = "KORD is busy. Try again in a moment.";
            }

            DynamicObject::Ptr o = new DynamicObject();
            o->setProperty ("msg", result->message);
            res.status = 200;
            res.contentType = "application/json; charset=utf-8";
            res.body = boothUtf8 (JSON::toString (var (o.get()), true));
            return true;
        }

        res.status = 404;
        res.body = boothUtf8 ("Not found");
        return true;
    }

    String BoothRemote::page() const
    {
        return R"HTML(<!DOCTYPE html>
<html lang="en"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover,user-scalable=no">
<meta name="robots" content="noindex"><meta name="apple-mobile-web-app-capable" content="yes">
<meta name="theme-color" content="#070707"><title>KORD Booth</title>
<style>
:root{--bg:#070707;--card:#121215;--line:#26262c;--text:#f5f5f6;--dim:#8d8d96;--accent:#59b8ff;--rec:#ff4a4a;--good:#32dc7c}
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent;-webkit-user-select:none;user-select:none}
html,body{margin:0;height:100%;background:var(--bg);color:var(--text);font:16px/1.35 -apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif;overflow:hidden}
.app{display:flex;flex-direction:column;height:100%;padding:env(safe-area-inset-top) 0 env(safe-area-inset-bottom)}
header{display:flex;align-items:center;gap:10px;padding:14px 18px 10px}
.brand{font-weight:800;letter-spacing:.22em;font-size:12px;color:var(--dim)}
.song{flex:1;min-width:0;font-weight:700;font-size:15px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.pill{font:700 12px ui-monospace,Menlo,monospace;padding:6px 10px;border-radius:99px;background:#1a1a1f;color:var(--dim);display:flex;gap:6px;align-items:center}
.pill i{width:8px;height:8px;border-radius:50%;background:var(--dim)}
.pill.play i{background:var(--good)}.pill.rec{background:rgba(255,74,74,.16);color:#ffd0d0}.pill.rec i{background:var(--rec);animation:blink 1s infinite}
@keyframes blink{50%{opacity:.25}}
.lyrics{flex:1;min-height:0;overflow-y:auto;padding:0 22px;scroll-behavior:smooth;-webkit-overflow-scrolling:touch;mask-image:linear-gradient(transparent,#000 18%,#000 70%,transparent)}
.lyrics::before{content:"";display:block;height:26vh}.lyrics::after{content:"";display:block;height:34vh}
.l{font-size:20px;font-weight:600;color:#55555d;padding:9px 12px;margin:2px -12px;border-radius:14px;transition:color .25s,font-size .25s,background .2s;cursor:pointer}
.l.np{opacity:.7}
.l.cur{color:var(--text);font-size:31px;font-weight:800;line-height:1.18}
.l.next{color:#a9a9b2;font-size:23px}
.l.sel{background:#1b1b21}
.l .t{display:block;font:600 11px ui-monospace,Menlo,monospace;color:var(--dim);margin-bottom:2px}
.empty{color:var(--dim);text-align:center;margin-top:-10vh;padding:0 20px;font-size:17px}
.dock{background:linear-gradient(transparent,var(--bg) 22%);padding:6px 16px 14px}
.row{display:flex;gap:10px;align-items:center;justify-content:center}
button{font:inherit;color:inherit;border:0;cursor:pointer}
.b{width:62px;height:62px;border-radius:50%;background:#1a1a1f;border:1px solid var(--line);display:grid;place-items:center}
.b svg{width:24px;height:24px;fill:currentColor}
.b:active,.redo:active{transform:scale(.94)}
.recb{width:84px;height:84px;background:radial-gradient(circle at 50% 40%,#ff6a6a,#d62626);border:0;box-shadow:0 10px 34px rgba(255,74,74,.35)}
.recb.on{animation:pulse 1.2s infinite}
@keyframes pulse{50%{box-shadow:0 0 0 12px rgba(255,74,74,.15),0 10px 34px rgba(255,74,74,.35)}}
.recb svg{width:30px;height:30px}
.redo{margin-top:12px;width:100%;height:54px;border-radius:16px;background:#17171b;border:1px solid var(--line);font-weight:700;font-size:16px;display:flex;align-items:center;justify-content:center;gap:10px}
.redo small{color:var(--dim);font-weight:500;max-width:55%;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.mix{display:grid;grid-template-columns:auto 1fr auto;gap:2px 12px;align-items:center;margin-top:10px;font-size:13px;color:var(--dim)}
.mix b{color:var(--text);font:600 12px ui-monospace,Menlo,monospace;min-width:52px;text-align:right}
input[type=range]{-webkit-appearance:none;appearance:none;width:100%;height:30px;background:transparent}
input[type=range]::-webkit-slider-runnable-track{height:6px;border-radius:3px;background:#2a2a31}
input[type=range]::-webkit-slider-thumb{-webkit-appearance:none;width:26px;height:26px;border-radius:50%;background:#fff;margin-top:-10px;box-shadow:0 2px 10px rgba(0,0,0,.5)}
.toast{position:fixed;left:50%;bottom:calc(210px + env(safe-area-inset-bottom));transform:translateX(-50%) translateY(20px);background:#222228;color:var(--text);padding:10px 16px;border-radius:12px;font-size:14px;opacity:0;transition:.25s;max-width:88%;text-align:center;pointer-events:none}
.toast.show{opacity:1;transform:translateX(-50%)}
.sheet{position:fixed;inset:0;background:rgba(0,0,0,.55);display:none;align-items:flex-end}
.sheet.show{display:flex}
.panel{width:100%;background:#141418;border-radius:22px 22px 0 0;padding:18px 16px calc(18px + env(safe-area-inset-bottom))}
.panel p{margin:0 4px 14px;color:var(--dim);font-size:14px}.panel p b{color:var(--text);display:block;font-size:18px;margin-top:4px}
.panel button{width:100%;height:54px;border-radius:14px;margin-top:8px;font-weight:700;font-size:16px;background:#1e1e24}
.panel .go{background:var(--rec)}
.off{position:fixed;top:0;left:0;right:0;background:#3a2a10;color:#ffd58a;text-align:center;font-size:13px;padding:6px;display:none}
</style></head><body>
<div class="off" id="off">Lost the connection to KORD. Retrying…</div>
<div class="app">
<header><span class="brand">KORD</span><span class="song" id="song">Booth</span><span class="pill" id="pill"><i></i><span id="ptext">STOPPED</span></span></header>
<div class="lyrics" id="lyrics"></div>
<div class="dock">
 <div class="row">
  <button class="b" id="stop" aria-label="Stop"><svg viewBox="0 0 24 24"><rect x="6" y="6" width="12" height="12" rx="2"/></svg></button>
  <button class="b recb" id="rec" aria-label="Record"><svg viewBox="0 0 24 24"><circle cx="12" cy="12" r="7" fill="#fff"/></svg></button>
  <button class="b" id="play" aria-label="Play"><svg viewBox="0 0 24 24" id="playIcon"><path d="M8 5v14l11-7z"/></svg></button>
 </div>
 <button class="redo" id="redo">↺ Redo this line <small id="redoLine"></small></button>
 <div class="mix">
  <span>Music</span><input type="range" id="level" min="-30" max="6" step="0.5" value="0"><b id="levelV">0 dB</b>
  <span>My voice</span><input type="range" id="voice" min="-30" max="6" step="0.5" value="0"><b id="voiceV">0 dB</b>
 </div>
</div></div>
<div class="toast" id="toast"></div>
<div class="sheet" id="sheet"><div class="panel">
 <p>Line <span id="sNum"></span><b id="sText"></b></p>
 <button class="go" id="sPunch">● Punch in here</button>
 <button id="sPlay">▶ Play from here</button>
 <button id="sCancel">Cancel</button>
</div></div>
<script>
const $=id=>document.getElementById(id);const base='{{BASE}}';
let st={},linesKey='',sel=-1,dragging=null,fails=0,lastScroll=-2;
function toast(t){if(!t)return;const e=$('toast');e.textContent=t;e.classList.add('show');clearTimeout(e._t);e._t=setTimeout(()=>e.classList.remove('show'),2600)}
async function cmd(o){try{const r=await fetch(base+'/cmd',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(o)});const j=await r.json();toast(j.msg);poll()}catch(e){toast('Couldn\'t reach KORD.')}}
function fmt(s){if(s<0)return'';const m=Math.floor(s/60),x=Math.floor(s%60);return m+':'+String(x).padStart(2,'0')}
function render(){
 const L=st.lines||[],P=st.pins||[];const key=JSON.stringify([L,P]);const box=$('lyrics');
 if(key!==linesKey){linesKey=key;box.innerHTML='';
  if(!L.length){box.innerHTML='<div class="empty">No lyrics in this song yet.<br><br>The engineer can paste them in KORD (Cmd+L), then press T as each line starts.</div>'}
  L.forEach((t,i)=>{const d=document.createElement('div');d.className='l'+(P[i]>=0?'':' np');d.innerHTML='<span class="t">'+(i+1)+(P[i]>=0?' · '+fmt(P[i]):' · not timed')+'</span>';d.appendChild(document.createTextNode(t||' '));d.onclick=()=>openSheet(i);box.appendChild(d)});lastScroll=-2}
 const cur=st.line;[...box.children].forEach((d,i)=>{d.classList.toggle('cur',i===cur);d.classList.toggle('next',i===cur+1);d.classList.toggle('sel',i===sel)});
 if(cur!==lastScroll&&cur>=0&&box.children[cur]){lastScroll=cur;const c=box.children[cur];box.scrollTo({top:c.offsetTop-box.clientHeight*0.32,behavior:'smooth'})}
 $('song').textContent=st.song||'Booth';
 const p=$('pill');p.className='pill'+(st.recording?' rec':st.playing?' play':'');
 $('ptext').textContent=(st.recording?'REC':st.playing?'PLAY':'STOP')+(st.bar?'  '+st.bar:'');
 $('rec').classList.toggle('on',!!st.recording);
 $('playIcon').innerHTML=st.playing&&!st.recording?'<path d="M7 5h4v14H7zM13 5h4v14h-4z"/>':'<path d="M8 5v14l11-7z"/>';
 const r=st.redo;$('redoLine').textContent=r>=0&&L[r]?'“'+L[r]+'”':'';
 if(dragging!=='level'&&st.level!==undefined){$('level').value=st.level;$('levelV').textContent=(+st.level).toFixed(1)+' dB'}
 if(dragging!=='voice'&&st.voice!==undefined){$('voice').value=st.voice;$('voiceV').textContent=(+st.voice).toFixed(1)+' dB'}
}
async function poll(){try{const r=await fetch(base+'/state',{cache:'no-store'});if(!r.ok)throw 0;st=await r.json();fails=0;$('off').style.display='none';render()}catch(e){if(++fails>2)$('off').style.display='block'}}
setInterval(poll,300);poll();
function openSheet(i){sel=i;$('sNum').textContent=(i+1);$('sText').textContent=st.lines[i];$('sheet').classList.add('show');render()}
function closeSheet(){sel=-1;$('sheet').classList.remove('show');render()}
$('sCancel').onclick=closeSheet;$('sheet').onclick=e=>{if(e.target.id==='sheet')closeSheet()};
$('sPunch').onclick=()=>{const i=sel;closeSheet();cmd({c:'punch',line:i})};
$('sPlay').onclick=()=>{const i=sel;closeSheet();cmd({c:'jump',line:i})};
$('rec').onclick=()=>cmd({c:'record'});$('play').onclick=()=>cmd({c:'play'});$('stop').onclick=()=>cmd({c:'stop'});$('redo').onclick=()=>cmd({c:'redo'});
for(const id of ['level','voice']){const s=$(id);let t=0;
 s.oninput=()=>{dragging=id;$(id+'V').textContent=(+s.value).toFixed(1)+' dB';clearTimeout(t);t=setTimeout(()=>cmd({c:id,db:+s.value}),60)};
 s.onchange=()=>{cmd({c:id,db:+s.value});setTimeout(()=>dragging=null,400)}}
</script></body></html>)HTML";
    }

    //== The window in KORD =====================================================
    namespace
    {
        class BoothPanel : public Component, private Timer
        {
        public:
            explicit BoothPanel (AppContext& c) : ctx (c)
            {
                for (auto* b : { &toggle, &copy, &newLink })
                    addAndMakeVisible (b);
                toggle.onClick = [this]
                {
                    auto& b = BoothRemote::get();
                    if (b.isOn()) b.stop();
                    else
                    {
                        String error;
                        if (! b.start (error)) ctx.showMessage ("Booth remote: " + error);
                    }
                    refresh();
                };
                newLink.onClick = [this]
                {
                    auto& b = BoothRemote::get();
                    String error;
                    b.stop();
                    if (! b.start (error)) ctx.showMessage ("Booth remote: " + error);
                    else ctx.showMessage ("New booth link: the old one stopped working.");
                    refresh();
                };
                copy.onClick = [this]
                {
                    SystemClipboard::copyTextToClipboard (BoothRemote::get().link());
                    ctx.showMessage ("Booth link copied.");
                };
                if (! BoothRemote::get().isOn())
                {
                    String error;
                    if (! BoothRemote::get().start (error)) ctx.showMessage ("Booth remote: " + error);
                }
                refresh();
                startTimer (500);
                setSize (460, 640);
            }

            void refresh()
            {
                auto& b = BoothRemote::get();
                auto l = b.link();
                if (l != shownLink)
                {
                    shownLink = l;
                    qr = l.isNotEmpty() ? makeQrCode (l) : Image();
                }
                toggle.setButtonText (b.isOn() ? "Stop the booth remote" : "Start the booth remote");
                copy.setEnabled (b.isOn());
                newLink.setEnabled (b.isOn());
                connected = b.phoneConnected();
                repaint();
            }

            void timerCallback() override { refresh(); }

            void resized() override
            {
                auto r = getLocalBounds().reduced (22);
                auto bottom = r.removeFromBottom (34);
                toggle.setBounds (bottom.removeFromLeft (200));
                newLink.setBounds (bottom.removeFromRight (110));
                bottom.removeFromRight (8);
                copy.setBounds (bottom.removeFromRight (100));
            }

            void paint (Graphics& g) override
            {
                g.fillAll (theme::bg);
                auto r = getLocalBounds().reduced (22);
                g.setColour (theme::text);
                g.setFont (theme::ui (20.0f, true));
                g.drawText ("Booth remote", r.removeFromTop (28), Justification::left);
                g.setColour (theme::dim);
                g.setFont (theme::ui (13.0f));
                g.drawFittedText ("The artist scans this with their phone camera (same Wi-Fi as this Mac). They get the lyrics, "
                                  "record and stop, redo this line, punch-in on any line, and their own headphone level.",
                                  r.removeFromTop (54), Justification::topLeft, 3);
                r.removeFromTop (8);

                auto& b = BoothRemote::get();
                auto box = r.removeFromTop (300).withSizeKeepingCentre (300, 300);
                g.setColour (Colours::white);
                g.fillRoundedRectangle (box.toFloat(), 14.0f);
                if (b.isOn() && qr.isValid())
                {
                    g.setImageResamplingQuality (Graphics::lowResamplingQuality);
                    g.drawImage (qr, box.reduced (18).toFloat(), RectanglePlacement::centred);
                }
                else
                {
                    g.setColour (Colours::grey);
                    g.setFont (theme::ui (14.0f));
                    g.drawText ("Booth remote is off", box, Justification::centred);
                }
                r.removeFromTop (14);

                g.setFont (theme::ui (12.0f));
                g.setColour (theme::text);
                g.drawText (b.isOn() ? shownLink : String(), r.removeFromTop (18), Justification::centred);
                r.removeFromTop (10);

                auto status = r.removeFromTop (26);
                auto dot = status.withSizeKeepingCentre (230, 26).removeFromLeft (14).withSizeKeepingCentre (10, 10);
                auto col = ! b.isOn() ? theme::dim : connected ? theme::good : theme::warn;
                g.setColour (col);
                g.fillEllipse (dot.toFloat());
                g.setFont (theme::ui (14.0f, true));
                g.drawText (! b.isOn() ? "Off" : connected ? "Phone connected" : "Waiting for the phone...",
                            status.withSizeKeepingCentre (230, 26).withTrimmedLeft (22), Justification::left);

                g.setColour (theme::dim);
                g.setFont (theme::ui (12.0f));
                auto note = r.removeFromTop (60);
                if (ListenServer::lanAddress().isEmpty())
                    g.drawFittedText ("This Mac isn't on a network, so only this Mac can open the link. Connect to the same Wi-Fi as the phone.",
                                      note, Justification::centredTop, 3);
                else
                    g.drawFittedText ("Lines need a time to punch in: pin them in Lyrics (press T as each line starts). "
                                      "\"Music\" on the phone sets what plays in the headphones only; bounces are never affected.",
                                      note, Justification::centredTop, 3);
            }

        private:
            AppContext& ctx;
            TextButton toggle, copy { "Copy link" }, newLink { "New link" };
            Image qr;
            String shownLink;
            bool connected = false;
        };
    }

    void showBoothRemote (AppContext& ctx, std::unique_ptr<DocumentWindow>& holder)
    {
        struct Window : public FittedWindow
        {
            explicit Window (AppContext& c) : FittedWindow ("Booth remote", theme::bg, DocumentWindow::closeButton)
            {
                setUsingNativeTitleBar (true);
                setContentOwned (new BoothPanel (c), true);
                setResizable (false, false);
                fitToScreen ({ 460, 640 }, { 460, 640 });
            }
            void closeButtonPressed() override { setVisible (false); }   // the remote keeps running
        };
        if (holder == nullptr) holder = std::make_unique<Window> (ctx);
        holder->setVisible (true);
        holder->toFront (true);
    }
}
