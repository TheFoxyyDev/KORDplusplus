#include "KordRegistry.h"
#include "KordUI.h"
#include "KordViews.h"
#include "SignatureViews2.h"
#include "KordHelpers.h"
#include "PitchTrack.h"
#include <juce_audio_formats/juce_audio_formats.h>

// KORD's voice tools: Autotune and Vocoder; and the convolution reverb, Konvolver.
namespace kord
{
    using namespace juce;
    using Presets = Array<std::pair<String, std::function<void (KordProcessor&)>>>;

    namespace
    {
        void addPreset (Presets& list, const char* name, std::function<void (KordProcessor&)> f)   { list.add ({ String (name), std::move (f) }); }
        const StringArray keyNames { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        String noteName (int midi)   { return keyNames[((midi % 12) + 12) % 12] + String (midi / 12 - 1); }
        float hzToMidi (float hz)    { return 69.0f + 12.0f * std::log2 (hz / 440.0f); }
    }

    //==========================================================================
    // KRD - Autotune: real-time pitch correction to a key and scale.
    class Autotune final : public KordProcessor, private Timer
    {
    public:
        Autotune() : KordProcessor ("KRD - Autotune", { false, true, true })
        {
            for (auto& h : histIn) h.store (0.0f);
            for (auto& h : histOut) h.store (0.0f);
        }
        ~Autotune() override   { stopTimer(); }
        String tagline() const override   { return "Pitch correction in key"; }
        Colour accent() const override    { return Colour (0xffff6bd1); }
        AudioProcessorEditor* createEditor() override;
        float reading (const String& name) const override   { return name == "in" ? lastIn.load() : lastOut.load(); }

        static constexpr int histSize = 300;
        std::array<std::atomic<float>, histSize> histIn, histOut;   // MIDI note, 0 = unvoiced
        std::atomic<int> histHead { 0 };
        std::atomic<float> lastIn { 0 }, lastOut { 0 };

        // Which of the 12 notes it may pull to: the scale's, unless you switched a note on or off yourself.
        enum NoteChoice { asScale = 0, noteOn = 1, noteOff = 2 };
        static String noteId (int pc)    { return "note" + String (pc); }
        int noteChoice (int pc) const    { return roundToInt (value (noteId (pc).toRawUTF8())); }
        bool inScale (int pc) const
        {
            return pitchrt::scaleMask (roundToInt (value ("scale")))[(pc - roundToInt (value ("key")) + 12) % 12] != 0;
        }
        bool noteAllowed (int pc) const
        {
            auto c = noteChoice (pc);
            return c == asScale ? inScale (pc) : c == noteOn;
        }

        Presets factoryPresets() override
        {
            Presets l;
            addPreset (l, "Natural (slow, 60%)", [] (KordProcessor& p) { dyn::put (p, "speed", 80); dyn::put (p, "amount", 60); dyn::put (p, "humanize", 30); });
            addPreset (l, "Pop tight", [] (KordProcessor& p) { dyn::put (p, "speed", 25); dyn::put (p, "amount", 100); });
            addPreset (l, "Hard tune (the effect)", [] (KordProcessor& p) { dyn::put (p, "speed", 0); dyn::put (p, "amount", 100); dyn::put (p, "humanize", 0); });
            return l;
        }

    protected:
        void addParameters (Layout& l) override
        {
            dyn::addChoice (l, "key", "Key", keyNames, 0);
            dyn::addChoice (l, "scale", "Scale", { "Chromatic", "Major", "Minor", "Harm. minor", "Maj. penta", "Min. penta" }, 2);
            dyn::addFloat (l, "speed", "Retune speed", 0, 400, 20, "ms", 60.0f, 1.0f);
            dyn::addFloat (l, "amount", "Amount", 0, 100, 100, "%");
            dyn::addFloat (l, "humanize", "Humanize", 0, 100, 0, "%");
            dyn::addFloat (l, "transpose", "Transpose", -12, 12, 0, "st", 0.0f, 1.0f);
            dyn::addChoice (l, "mode", "Mode", { "Best quality", "Low latency (record)" }, 0);
            dyn::addFloat (l, "runs", "Loosen quick runs", 0, 100, 0, "%");
            dyn::addFloat (l, "held", "Loosen long notes", 0, 100, 0, "%");
            dyn::addFloat (l, "vibrato", "Vibrato", -100, 100, 0, "%");
            dyn::addFloat (l, "formant", "Throat", -12, 12, 0, "st", 0.0f, 0.1f);
            for (int pc = 0; pc < 12; ++pc)
                l.add (std::make_unique<AudioParameterChoice> (ParameterID { noteId (pc), 1 }, "Note " + keyNames[pc], StringArray { "Scale", "On", "Off" }, 0));
        }
        void prepare (double rate, int, int ch) override
        {
            yin.prepare (rate, minHz, maxHz);
            outYin.prepare (rate, minHz, maxHz);
            chans = jmax (1, jmin (2, ch));
            // Look up pitch at the centre of YIN's analysis window, not its newest sample.
            psola.prepare (rate, chans, (float) (rate / minHz), (int) (rate / minHz * 0.75));
            fastPsola.prepare (rate, chans, (float) (rate / minHz), 0, true);
            lowLatency = roundToInt (value ("mode")) == 1;
            wantLowLatency.store (lowLatency);
            setLatencySamples ((lowLatency ? fastPsola : psola).latency());
            startTimerHz (5);
            for (int pc = 0; pc < 12; ++pc) noteValue[(size_t) pc] = params().getRawParameterValue (noteId (pc));
            corrNote = corrVib = wantNote = wantVib = vibNow = vibExtra = vibFade = centre = 0;
            smoothC = 1.0f; voicedRun = 0; unvoicedRun = 99; detected = 0; period = 0;
            target = -1; heldFor = 0; sampleCount = 0; outMidi = 0;
            for (auto& m : recent) m = 0;
        }
        void process (AudioBuffer<float>& b, int n) override
        {
            auto key = roundToInt (value ("key")), scale = roundToInt (value ("scale"));
            auto speedMs = value ("speed");
            auto runs = value ("runs") * 0.01f, held = value ("held") * 0.01f, vibrato = value ("vibrato") * 0.01f;
            auto formant = std::pow (2.0f, value ("formant") / 12.0f);
            psola.setFormant (formant);
            fastPsola.setFormant (formant);
            auto extraC = dyn::coef (4.0, sr);
            auto amount = value ("amount") * 0.01f;
            auto humanize = value ("humanize") * 0.01f;
            auto transpose = value ("transpose");
            auto histEvery = (int) (sr / 30.0);
            for (int i = 0; i < n; ++i)
            {
                float frame[2] = { b.getSample (0, i), b.getSample (chans > 1 ? 1 : 0, i) };
                if (yin.push (0.5f * (frame[0] + frame[chans > 1 ? 1 : 0])))
                    newEstimate (key, scale, amount, humanize, speedMs, runs, held);
                if (wantLowLatency.load() != lowLatency) lowLatency = wantLowLatency.load();
                corrNote += smoothC * (wantNote - corrNote);
                corrVib  += smoothC * (wantVib - corrVib);
                // Vibrato: left flattens what's left of yours, right brings your own back (at the far right, 1.5x).
                auto left = vibNow + corrVib;
                auto wantExtra = vibFade * (vibrato < 0 ? vibrato * left : vibrato * (1.5f * vibNow - left));
                vibExtra += extraC * (wantExtra - vibExtra);
                auto ratio = std::pow (2.0f, (corrNote + corrVib + vibExtra + transpose) / 12.0f);
                (lowLatency ? fastPsola : psola).process (frame, chans, ratio, period);
                for (int c = 0; c < chans; ++c) b.setSample (c, i, frame[c]);

                // Measure what actually comes out, for the pink line.
                if (outYin.push (0.5f * (frame[0] + frame[chans > 1 ? 1 : 0])))
                    outMidi = outYin.hz > 0 ? hzToMidi (outYin.hz) : 0.0f;

                if (++sampleCount >= histEvery)
                {
                    sampleCount = 0;
                    auto h = histHead.load();
                    histIn[(size_t) h].store (detected);
                    histOut[(size_t) h].store (outMidi);
                    histHead.store ((h + 1) % histSize);
                    lastIn.store (detected);
                    lastOut.store (outMidi);
                }
            }
        }

    private:
        static constexpr float minHz = 70.0f, maxHz = 1000.0f;
        pitchrt::Yin yin, outYin;
        pitchrt::Psola psola, fastPsola;
        bool lowLatency = false;
        std::atomic<bool> wantLowLatency { false };

        // Switching mode changes the delay: tell the host from the message thread.
        void timerCallback() override
        {
            auto want = roundToInt (value ("mode")) == 1;
            if (want != wantLowLatency.load())
            {
                wantLowLatency.store (want);
                setLatencySamples ((want ? fastPsola : psola).latency());
            }
        }
        int chans = 1, heldFor = 0, voicedRun = 0, unvoicedRun = 99, sampleCount = 0;
        float detected = 0, period = 0, target = -1, outMidi = 0, smoothC = 1.0f;
        // The correction in two parts: from the middle of the sung note to the right note, and the vibrato around it.
        // Together they're exactly "distance to the note"; apart, the vibrato can be treated on its own.
        float corrNote = 0, wantNote = 0, corrVib = 0, wantVib = 0;
        float centre = 0, vibNow = 0, vibFade = 0, vibExtra = 0;
        float recent[3] {};
        std::array<std::atomic<float>*, 12> noteValue {};
        static constexpr float estimateMs = 8.0f;   // Yin's hop

        void newEstimate (int key, int scale, float amount, float humanize, float speedMs, float runs, float held)
        {
            if (! (yin.hz > 0 && yin.confidence > 0.5f))
            {
                // Unvoiced (S, T, breaths) or silence: no shifting at all.
                period = 0; detected = 0;
                for (auto& m : recent) m = 0;
                // The detector also loses the pitch for a moment where one note jumps to the next. Only a real
                // gap (an S, a breath) ends the word.
                if (++unvoicedRun < 4) return;
                corrNote = corrVib = wantNote = wantVib = vibNow = vibFade = vibExtra = 0;
                voicedRun = 0;
                target = -1;
                return;
            }
            unvoicedRun = 0;
            auto midi = hzToMidi (yin.hz);
            // Median of the last three estimates: one wrong octave jump doesn't move the note.
            recent[0] = recent[1]; recent[1] = recent[2]; recent[2] = midi;
            if (recent[0] > 0 && recent[1] > 0)
            {
                auto lo = jmin (recent[0], recent[1], recent[2]), hi = jmax (recent[0], recent[1], recent[2]);
                midi = recent[0] + recent[1] + recent[2] - lo - hi;
            }
            detected = midi;
            period = (float) (sr / (440.0 * std::pow (2.0, (midi - 69.0) / 12.0)));

            // Pick the note, with a little stickiness so a voice between two notes doesn't flip.
            bool allowed[12];
            for (int pc = 0; pc < 12; ++pc)
            {
                auto choice = noteValue[(size_t) pc] != nullptr ? roundToInt (noteValue[(size_t) pc]->load (std::memory_order_relaxed)) : (int) asScale;
                allowed[pc] = choice == asScale ? pitchrt::scaleMask (scale)[(pc - key + 12) % 12] != 0 : choice == noteOn;
            }
            auto candidate = pitchrt::nearestAllowed (midi, allowed);
            const bool nothingAllowed = std::none_of (std::begin (allowed), std::end (allowed), [] (bool b) { return b; });
            const bool targetGone = target >= 0 && ! nothingAllowed && ! allowed[(roundToInt (target) % 12 + 12) % 12];
            if (target < 0 || nothingAllowed || targetGone || std::abs (midi - target) > std::abs (midi - candidate) + 0.2f
                || (std::abs (midi - target) > 1.0f && candidate != target))
            {
                if (candidate != target && ! nothingAllowed)
                {
                    heldFor = 0;
                    centre = midi;
                    corrNote += corrVib; corrVib = 0;   // the same total, so nothing jumps
                }
                target = candidate;
            }
            ++heldFor;
            ++voicedRun;

            // The middle of the note, without the vibrato: quick to find at first, then steady.
            const auto heldMs = (float) heldFor * estimateMs;
            vibFade = jlimit (0.0f, 1.0f, (heldMs - 80.0f) / 120.0f);
            centre += (0.5f + vibFade * (0.065f - 0.5f)) * (midi - centre);
            vibNow = jlimit (-1.0f, 1.0f, midi - centre);

            // Quick notes and long notes can each be held more loosely than the retune speed says.
            auto ms = speedMs + runs * 200.0f * (1.0f - jlimit (0.0f, 1.0f, (heldMs - 80.0f) / 170.0f))
                              + held * 300.0f * jlimit (0.0f, 1.0f, (heldMs - 120.0f) / 280.0f);
            smoothC = ms < 1.0f ? 1.0f : dyn::coef (ms, sr);

            // Humanize: on a held note, let the correction relax a little so it doesn't sound frozen.
            auto relax = jlimit (0.0f, 1.0f, (float) heldFor / 60.0f) * humanize * 0.5f;
            auto pull = amount * (1.0f - relax);
            wantNote = (target - centre) * pull;
            wantVib  = (centre - midi) * pull;

            // The start of a word (after an S, a breath or silence) begins on the note instead of sliding to it.
            if (voicedRun <= 4) { corrNote = wantNote; corrVib = wantVib; }
        }
    };

    // The pitch graph: piano-roll lanes (notes in the scale are lighter), what you sang (grey)
    // and what comes out (pink), scrolling.
    // Click a piano key to switch that note on or off.
    class AutotuneView final : public Component, public ui::Tickable, public SettableTooltipClient
    {
    public:
        explicit AutotuneView (Autotune& p) : proc (p)
        {
            setTooltip ("Click a piano key to switch that note on or off (in every octave). Right-click the piano to follow the scale again.");
        }

        void mouseMove (const MouseEvent& e) override
        {
            auto n = noteAt (e.position);
            if (n != hoverNote) { hoverNote = n; repaint(); }
            setMouseCursor (n >= 0 ? MouseCursor::PointingHandCursor : MouseCursor::NormalCursor);
        }
        void mouseExit (const MouseEvent&) override   { hoverNote = -1; repaint(); }
        void mouseDown (const MouseEvent& e) override
        {
            auto n = noteAt (e.position);
            if (n < 0) return;
            if (e.mods.isPopupMenu())
            {
                PopupMenu m;
                m.addItem (1, "Follow the scale again (all notes)");
                m.showMenuAsync (PopupMenu::Options(), [safe = SafePointer<AutotuneView> (this)] (int r)
                {
                    if (safe == nullptr || r != 1) return;
                    for (int pc = 0; pc < 12; ++pc) safe->setNote (pc, Autotune::asScale);
                });
                return;
            }
            auto pc = n % 12;
            auto want = ! proc.noteAllowed (pc);
            setNote (pc, want == proc.inScale (pc) ? Autotune::asScale : want ? Autotune::noteOn : Autotune::noteOff);
        }

        void tick() override
        {
            // Follow the voice: centre the view on the recent notes.
            float sum = 0; int cnt = 0;
            for (auto& h : proc.histIn) if (auto v = h.load(); v > 0) { sum += v; ++cnt; }
            if (cnt > 0) centre += 0.1f * (sum / (float) cnt - centre);
            auto in = proc.lastIn.load();
            auto cents = in > 0 ? (in - std::round (in)) * 100.0f : 0.0f;
            centsShown += 0.3f * (cents - centsShown);
            repaint();
        }
        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            ui::drawCard (g, full, 10.0f);
            auto a = full.reduced (1.0f);
            auto keys = a.removeFromLeft (64.0f);
            auto lo = lowest(), hi = lo + 18.0f;
            auto toY = [&] (float midi) { return jmap (midi, lo - 0.5f, hi + 0.5f, a.getBottom(), a.getY()); };
            auto key = roundToInt (proc.value ("key"));
            bool allowed[12];
            int choice[12];
            for (int pc = 0; pc < 12; ++pc) { allowed[pc] = proc.noteAllowed (pc); choice[pc] = proc.noteChoice (pc); }
            auto pcOf = [] (int m) { return (m % 12 + 12) % 12; };
            auto accent = proc.accent();
            for (int m = (int) lo; m <= (int) hi; ++m)
            {
                auto inScale = allowed[pcOf (m)];
                auto lane = Rectangle<float> (a.getX(), toY ((float) m + 0.5f), a.getWidth(), toY ((float) m - 0.5f) - toY ((float) m + 0.5f));
                g.setColour (inScale ? Colours::white.withAlpha (0.045f) : Colours::black.withAlpha (0.25f));
                g.fillRect (lane);
                g.setColour (ui::line().withAlpha (0.5f));
                g.drawHorizontalLine ((int) lane.getBottom(), a.getX(), a.getRight());
            }
            // A piano on the left: in-scale keys marked, the note coming out lit
            auto outNote = proc.lastOut.load() > 0 ? roundToInt (proc.lastOut.load()) : -1;
            g.saveState();
            g.reduceClipRegion (keys.toNearestInt());
            for (int m = (int) lo - 1; m <= (int) hi + 1; ++m)
            {
                if (ui::isBlackKey (m)) continue;
                auto y0 = toY ((float) m + 0.5f + (ui::isBlackKey (m + 1) ? 0.5f : 0.0f)), y1 = toY ((float) m - 0.5f - (ui::isBlackKey (m - 1) ? 0.5f : 0.0f));
                auto k = Rectangle<float> (keys.getX() + 2.0f, y0, keys.getWidth() - 4.0f, y1 - y0).reduced (0.0f, 0.5f);
                g.setColour (m == outNote ? accent : allowed[pcOf (m)] ? Colour (0xffd4d6db) : Colour (0xff7d8087));
                g.fillRoundedRectangle (k, 2.0f);
                g.setColour (Colour (0xff4b4e55));
                g.setFont (ui::font (9.5f, m % 12 == key));
                if (m % 12 == 0 || m % 12 == key)
                    g.drawText (noteName (m), Rectangle<float> (k.getX(), toY ((float) m + 0.5f), k.getWidth() - 5.0f, toY ((float) m - 0.5f) - toY ((float) m + 0.5f)), Justification::right);
            }
            for (int m = (int) lo - 1; m <= (int) hi + 1; ++m)
            {
                if (! ui::isBlackKey (m)) continue;
                auto k = Rectangle<float> (keys.getX() + 2.0f, toY ((float) m + 0.5f), keys.getWidth() * 0.58f, toY ((float) m - 0.5f) - toY ((float) m + 0.5f));
                g.setColour (m == outNote ? accent.darker (0.2f) : Colour (0xff17181b));
                g.fillRoundedRectangle (k, 2.0f);
                g.setColour (Colours::black.withAlpha (0.6f));
                g.drawRoundedRectangle (k, 2.0f, 0.8f);
            }
            for (int m = (int) lo - 1; m <= (int) hi + 1; ++m)
            {
                auto y = toY ((float) m + 0.5f), h = toY ((float) m - 0.5f) - y;
                if (m == hoverNote)
                {
                    g.setColour (accent.withAlpha (0.35f));
                    g.fillRect (keys.getX() + 2.0f, y, keys.getWidth() - 4.0f, h);
                }
                if (allowed[pcOf (m)])
                {
                    g.setColour (accent.withAlpha (0.9f));
                    g.fillRect (keys.getRight() - 3.0f, y + 1.0f, 3.0f, h - 2.0f);
                }
                // Notes you switched yourself: a cross for off, a dot for on
                auto mark = Point<float> (keys.getX() + 10.0f, y + h * 0.5f);
                if (choice[pcOf (m)] == Autotune::noteOff)
                {
                    g.setColour (Colour (0xffff5a5a));
                    g.drawLine (mark.x - 4.0f, mark.y - 4.0f, mark.x + 4.0f, mark.y + 4.0f, 2.0f);
                    g.drawLine (mark.x - 4.0f, mark.y + 4.0f, mark.x + 4.0f, mark.y - 4.0f, 2.0f);
                }
                else if (choice[pcOf (m)] == Autotune::noteOn)
                {
                    g.setColour (accent);
                    g.fillEllipse (Rectangle<float> (8.0f, 8.0f).withCentre (mark));
                }
            }
            g.restoreState();
            auto draw = [&] (std::array<std::atomic<float>, Autotune::histSize>& h, Colour c, float thick)
            {
                Path p;
                bool on = false;
                auto head = proc.histHead.load();
                for (int i = 0; i < Autotune::histSize; ++i)
                {
                    auto v = h[(size_t) ((head + i) % Autotune::histSize)].load();
                    auto x = a.getX() + a.getWidth() * (float) i / (float) (Autotune::histSize - 1);
                    if (v <= 0 || v < lo - 1 || v > hi + 1) { on = false; continue; }
                    if (! on) { p.startNewSubPath (x, toY (v)); on = true; } else p.lineTo (x, toY (v));
                }
                g.setColour (c);
                g.strokePath (p, PathStrokeType (thick, PathStrokeType::curved, PathStrokeType::rounded));
            };
            draw (proc.histIn, ui::dim().withAlpha (0.8f), 1.4f);
            g.setColour (accent.withAlpha (0.25f));
            draw (proc.histOut, accent.withAlpha (0.3f), 6.0f);
            draw (proc.histOut, accent, 2.2f);

            auto in = proc.lastIn.load(), out = proc.lastOut.load();
            // A tuner in the corner: how far off the sung note is, in cents
            auto tuner = Rectangle<float> (full.getRight() - 200.0f, full.getY() + 10.0f, 186.0f, 104.0f);
            g.setColour (Colours::black.withAlpha (0.65f));
            g.fillRoundedRectangle (tuner, 8.0f);
            g.setColour (ui::line());
            g.drawRoundedRectangle (tuner, 8.0f, 1.0f);
            auto tArea = tuner.reduced (10.0f, 6.0f);
            auto readout = tArea.removeFromBottom (18.0f);
            ui::drawNeedleGauge (g, tArea, in > 0 ? centsShown : 0.0f, -50.0f, 50.0f,
                                 { { -50.0f, -15.0f, Colour (0xffffb84d).withAlpha (0.8f) }, { -15.0f, 15.0f, accent }, { 15.0f, 50.0f, Colour (0xffffb84d).withAlpha (0.8f) } },
                                 "-50", "+50", "0");
            g.setColour (in > 0 ? ui::text() : ui::dim());
            g.setFont (ui::mono (11.5f));
            auto label = in > 0 ? noteName (roundToInt (in)) + String (in - std::round (in) >= 0 ? " +" : " ") + String (roundToInt ((in - std::round (in)) * 100.0f)) + " ct  >  " + noteName (roundToInt (out))
                                : String ("NO PITCH");
            g.drawText (label, readout, Justification::centred);
            g.setColour (ui::dim());
            g.setFont (ui::font (10.0f, true));
            g.drawText ("GREY: WHAT YOU SANG    PINK: WHAT COMES OUT    CLICK A KEY TO SWITCH A NOTE ON OR OFF", full.reduced (8.0f, 8.0f).withTrimmedLeft (72.0f).removeFromTop (14.0f), Justification::topLeft);
        }
    private:
        Autotune& proc;
        float centre = 60.0f, centsShown = 0.0f;
        int hoverNote = -1;

        float lowest() const   { return std::floor (centre - 9.0f); }

        void setNote (int pc, int choice)
        {
            if (auto* p = proc.param (Autotune::noteId (pc).toRawUTF8()))
            {
                p->beginChangeGesture();
                p->setValueNotifyingHost (p->convertTo0to1 ((float) choice));
                p->endChangeGesture();
            }
            repaint();
        }

        // The piano key under the mouse as a MIDI note, -1 beside the piano. Black keys lie on top.
        int noteAt (Point<float> pos) const
        {
            auto a = getLocalBounds().toFloat().reduced (1.0f);
            auto keys = a.removeFromLeft (64.0f);
            if (! keys.contains (pos)) return -1;
            auto exact = jmap (pos.y, keys.getBottom(), keys.getY(), lowest() - 0.5f, lowest() + 18.5f);
            auto m = roundToInt (exact);
            if (ui::isBlackKey (m) && pos.x > keys.getX() + 2.0f + keys.getWidth() * 0.58f)
                m += exact >= (float) m ? 1 : -1;      // beside a black key: the white key it lies on
            return m;
        }
    };

    AudioProcessorEditor* Autotune::createEditor()
    {
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::make_unique<AutotuneView> (*this), {
            { "Key", { { K::segments, "key", "Key", false, "The song's key (KORD shows it in the counter)" }, { K::segments, "scale", "Scale" } }, 2.8f },
            { "Correction", { { K::bigKnob, "speed", "Retune speed", false, "0 ms: the hard, robotic effect. 40-80 ms: natural." },
                              { K::knob, "amount", "Amount" }, { K::knob, "humanize", "Humanize", false, "Lets long notes breathe a little" },
                              { K::knob, "transpose", "Transpose", true } }, 2.2f },
            { "Feel", { { K::knob, "runs", "Loosen runs", false, "Quick notes: 0 tunes them as fast as Retune speed, higher leaves them more natural" },
                        { K::knob, "held", "Loosen long", false, "Long notes: 0 tunes them as fast as Retune speed, higher lets them move more" },
                        { K::knob, "vibrato", "Vibrato", true, "Left: flatter. Middle: Retune speed decides. Right: keeps your own vibrato, at the far right a bit stronger" },
                        { K::knob, "formant", "Throat", true, "Left: a deeper voice. Right: a smaller one. The notes stay the same" } }, 1.9f },
            { "Mode", { { K::segments, "mode", "Mode", false, "Best quality: 36 ms delay, for mixing. Low latency: about 15 ms, for recording through it (a little thinner)." } }, 1.75f },
        }, 1600, 680, 170);
    }

    //==========================================================================
    // KRD - Vocoder: the voice shapes a synth (robot follows your pitch, chord, or whisper).
    class Vocoder final : public KordProcessor
    {
    public:
        static constexpr int bands = 20;
        Vocoder() : KordProcessor ("KRD - Vocoder", { false, true, true }) { for (auto& e : shownEnv) e.store (0); }
        String tagline() const override   { return "Robot voice, chords and whispers"; }
        Colour accent() const override    { return Colour (0xff59f2c0); }
        AudioProcessorEditor* createEditor() override;
        std::array<std::atomic<float>, bands> shownEnv;

        Presets factoryPresets() override
        {
            Presets l;
            addPreset (l, "Robot (follows you)", [] (KordProcessor& p) { dyn::put (p, "carrier", 0); dyn::put (p, "formant", 0); dyn::put (p, "mix", 100); });
            addPreset (l, "Choir chord (minor)", [] (KordProcessor& p) { dyn::put (p, "carrier", 1); dyn::put (p, "chord", 1); dyn::put (p, "mix", 70); });
            addPreset (l, "Whisper", [] (KordProcessor& p) { dyn::put (p, "carrier", 2); dyn::put (p, "clarity", 40); });
            addPreset (l, "Deep robot (-5 formant)", [] (KordProcessor& p) { dyn::put (p, "carrier", 0); dyn::put (p, "formant", -5); dyn::put (p, "octave", -1); });
            return l;
        }

    protected:
        void addParameters (Layout& l) override
        {
            dyn::addChoice (l, "carrier", "Synth", { "Robot", "Chord", "Whisper" }, 0);
            dyn::addChoice (l, "root", "Chord root", keyNames, 9);
            dyn::addChoice (l, "chord", "Chord", { "Major", "Minor", "Minor 7", "Sus", "Power" }, 1);
            dyn::addChoice (l, "octave", "Octave", { "-1", "0", "+1" }, 1);
            dyn::addFloat (l, "formant", "Formant", -12, 12, 0, "st", 0.0f, 0.1f);
            dyn::addFloat (l, "release", "Release", 5, 300, 40, "ms", 40.0f);
            dyn::addFloat (l, "clarity", "Clarity", 0, 100, 25, "%");
        }
        void prepare (double rate, int, int) override
        {
            yin.prepare (rate, 70.0f, 900.0f);
            lastFormant = 999;
            for (int k = 0; k < bands; ++k) { env[k] = 0; for (auto& f : mod[k]) f.reset(); for (auto& f : car[k]) f.reset(); }
            makeModBands();
            hiss.c = dsp::make (Shape::lowCut, 5000.0, 0, 0.707, rate);
            hiss.reset();
            for (auto& ph : osc) ph = 0;
            robotHz = 110.0f;
            rnd.setSeed (7);
        }
        void process (AudioBuffer<float>& b, int n) override
        {
            auto mode = roundToInt (value ("carrier"));
            auto formant = value ("formant");
            if (std::abs (formant - lastFormant) > 0.01f) makeCarBands (formant);
            auto relC = dyn::coef (value ("release"), sr), attC = dyn::coef (3.0, sr);
            auto clarity = value ("clarity") * 0.01f;
            auto octave = (float) (roundToInt (value ("octave")) - 1);
            // Chord voices (MIDI notes)
            static const int chords[][4] = { { 0, 4, 7, 12 }, { 0, 3, 7, 12 }, { 0, 3, 7, 10 }, { 0, 5, 7, 12 }, { 0, 7, 12, 19 } };
            auto root = 48 + roundToInt (value ("root")) + (int) octave * 12;
            auto* ch = chords[jlimit (0, 4, roundToInt (value ("chord")))];
            float inc[4];
            for (int v = 0; v < 4; ++v) inc[v] = (float) (440.0 * std::pow (2.0, (root + ch[v] - 69) / 12.0) / sr);
            float maxEnv[bands] = {};
            auto chans = jmin (2, b.getNumChannels());
            for (int i = 0; i < n; ++i)
            {
                auto voice = 0.5f * (b.getSample (0, i) + b.getSample (chans > 1 ? 1 : 0, i));
                if (mode == 0 && yin.push (voice) && yin.hz > 0 && yin.confidence > 0.5f)
                    robotHz = 440.0f * std::pow (2.0f, (std::round (hzToMidi (yin.hz)) - 69.0f + octave * 12.0f) / 12.0f);   // snapped to the semitone

                // The synth: band-limited-ish saws (a little smoothing keeps them from fizzing).
                float carrier = 0;
                if (mode == 0)
                {
                    osc[0] += robotHz / (float) sr; osc[0] -= std::floor (osc[0]);
                    carrier = 2.0f * osc[0] - 1.0f;
                }
                else if (mode == 1)
                {
                    for (int v = 0; v < 4; ++v) { osc[v] += inc[v]; osc[v] -= std::floor (osc[v]); carrier += (2.0f * osc[v] - 1.0f) * 0.45f; }
                }
                else
                    carrier = rnd.nextFloat() * 2.0f - 1.0f;

                float out = 0;
                for (int k = 0; k < bands; ++k)
                {
                    auto m = mod[k][1].process (mod[k][0].process (voice));
                    auto a = std::abs (m);
                    env[k] += (a > env[k] ? attC : relC) * (a - env[k]);
                    maxEnv[k] = jmax (maxEnv[k], env[k]);
                    out += car[k][1].process (car[k][0].process (carrier)) * env[k];
                }
                out *= 6.0f;
                out += hiss.process (voice) * clarity * 1.5f;   // the voice's own S and T, so the words stay clear
                for (int c = 0; c < chans; ++c) b.setSample (c, i, out);
            }
            for (int k = 0; k < bands; ++k) shownEnv[(size_t) k].store (maxEnv[k]);
        }
    private:
        pitchrt::Yin yin;
        dsp::Biquad mod[bands][2], car[bands][2], hiss;
        float env[bands] {}, osc[4] {}, robotHz = 110.0f, lastFormant = 999;
        Random rnd;

        static float centreHz (int k)   { return 120.0f * std::pow (8000.0f / 120.0f, (float) k / (float) (bands - 1)); }
        static double bandQ()           { auto ratio = std::pow (8000.0 / 120.0, 1.0 / (bands - 1)); return std::sqrt (ratio) / (ratio - 1.0) * 1.2; }
        void makeModBands()
        {
            for (int k = 0; k < bands; ++k)
                for (auto& f : mod[k]) f.c = dsp::make (Shape::bandPass, centreHz (k), 0, bandQ(), sr);
        }
        void makeCarBands (float formant)
        {
            lastFormant = formant;
            auto shift = std::pow (2.0f, formant / 12.0f);
            for (int k = 0; k < bands; ++k)
                for (auto& f : car[k]) f.c = dsp::make (Shape::bandPass, jlimit (40.0f, (float) sr * 0.45f, centreHz (k) * shift), 0, bandQ(), sr);
        }
    };

    class VocoderView final : public Component, public ui::Tickable
    {
    public:
        explicit VocoderView (Vocoder& p) : proc (p) {}
        void tick() override
        {
            for (int k = 0; k < Vocoder::bands; ++k)
            {
                auto db = Decibels::gainToDecibels (proc.shownEnv[(size_t) k].load(), -70.0f);
                auto v = jlimit (0.0f, 1.0f, (db + 60.0f) / 54.0f);
                level[k] = v > level[k] ? v : level[k] * 0.88f;
                peak[k] = level[k] >= peak[k] ? level[k] : jmax (0.0f, peak[k] - 0.012f);
            }
            repaint();
        }
        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            ui::drawCard (g, full, 10.0f);
            auto a = full.reduced (24.0f, 30.0f);
            auto keyStrip = a.removeFromBottom (40.0f);
            a.removeFromBottom (22.0f);
            auto accent = proc.accent();
            auto w = a.getWidth() / (float) Vocoder::bands;
            const int segs = 20;
            for (int k = 0; k < Vocoder::bands; ++k)
            {
                auto col = Rectangle<float> (a.getX() + w * (float) k, a.getY(), w, a.getHeight()).reduced (3.0f, 0.0f);
                g.setColour (Colours::black.withAlpha (0.35f));
                g.fillRoundedRectangle (col, 3.0f);
                auto segH = col.getHeight() / (float) segs;
                auto lit = (int) std::round (level[k] * (float) segs);
                for (int sIdx = 0; sIdx < segs; ++sIdx)
                {
                    auto seg = Rectangle<float> (col.getX(), col.getBottom() - segH * (float) (sIdx + 1), col.getWidth(), segH).reduced (1.5f, 1.2f);
                    auto c = accent.interpolatedWith (Colour (0xffeafff6), jmax (0.0f, (float) sIdx / (float) segs - 0.55f) * 1.6f);
                    g.setColour (sIdx < lit ? c : c.withAlpha (0.07f));
                    g.fillRoundedRectangle (seg, 1.5f);
                }
                auto pk = (int) std::round (peak[k] * (float) segs);
                if (pk > 0)
                {
                    g.setColour (Colours::white.withAlpha (0.85f));
                    g.fillRoundedRectangle (Rectangle<float> (col.getX(), col.getBottom() - segH * (float) pk, col.getWidth(), 2.5f).reduced (1.5f, 0.0f), 1.0f);
                }
            }
            // The notes the synth plays: two octaves, lit where the chord sits
            auto carrier = roundToInt (proc.value ("carrier"));
            static const int chords[][4] = { { 0, 4, 7, 12 }, { 0, 3, 7, 12 }, { 0, 3, 7, 10 }, { 0, 5, 7, 12 }, { 0, 7, 12, 19 } };
            auto root = roundToInt (proc.value ("root"));
            auto* ch = chords[jlimit (0, 4, roundToInt (proc.value ("chord")))];
            auto lit = [&] (int n) { if (carrier != 1) return false; for (int i = 0; i < 4; ++i) if (root + ch[i] == n) return true; return false; };
            auto kb = keyStrip.withWidth (jmin (keyStrip.getWidth() * 0.55f, 420.0f));
            auto whiteW = kb.getWidth() / 14.0f;
            int wi = 0;
            for (int n = 0; n < 24; ++n)
                if (! ui::isBlackKey (n))
                {
                    auto k = Rectangle<float> (kb.getX() + whiteW * (float) wi++, kb.getY(), whiteW, kb.getHeight()).reduced (0.8f, 0.0f);
                    g.setColour (lit (n) ? accent : Colour (0xffd4d6db));
                    g.fillRoundedRectangle (k, 2.0f);
                }
            wi = 0;
            for (int n = 0; n < 24; ++n)
            {
                if (! ui::isBlackKey (n)) { ++wi; continue; }
                auto k = Rectangle<float> (kb.getX() + whiteW * (float) wi - whiteW * 0.3f, kb.getY(), whiteW * 0.6f, kb.getHeight() * 0.6f);
                g.setColour (lit (n) ? accent.darker (0.2f) : Colour (0xff17181b));
                g.fillRoundedRectangle (k, 2.0f);
            }
            auto info = keyStrip.withLeft (kb.getRight() + 18.0f);
            g.setColour (ui::text());
            g.setFont (ui::font (13.0f, true));
            const char* what[] = { "ROBOT: follows the note you sing", "CHORD: ", "WHISPER: breath and noise, no notes" };
            auto line = String (what[jlimit (0, 2, carrier)]);
            if (carrier == 1) line += proc.param ("root")->getCurrentValueAsText() + " " + proc.param ("chord")->getCurrentValueAsText().toLowerCase();
            g.drawText (line, info.removeFromTop (20.0f), Justification::left);
            g.setColour (ui::dim());
            g.setFont (ui::font (11.0f));
            g.drawText ("Octave " + proc.param ("octave")->getCurrentValueAsText(), info, Justification::topLeft);
            g.setColour (ui::dim());
            g.setFont (ui::font (10.0f, true));
            g.drawText ("120 HZ", a.withY (a.getBottom() + 4.0f).withHeight (14.0f), Justification::left);
            g.drawText ("8 KHZ", a.withY (a.getBottom() + 4.0f).withHeight (14.0f), Justification::right);
            g.drawText ("YOUR VOICE SHAPING THE SYNTH, BAND BY BAND", full.reduced (18.0f, 8.0f).removeFromTop (14.0f), Justification::topLeft);
        }
    private:
        Vocoder& proc;
        float level[Vocoder::bands] {}, peak[Vocoder::bands] {};
    };

    AudioProcessorEditor* Vocoder::createEditor()
    {
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::make_unique<VocoderView> (*this), {
            { "Synth", { { K::segments, "carrier", "Synth", false, "Robot: follows the note you sing. Chord: plays the chord below. Whisper: noise." },
                         { K::segments, "octave", "Octave" } }, 2.0f },
            { "Chord", { { K::segments, "root", "Root" }, { K::segments, "chord", "Chord" } }, 3.0f },
            { "Voice", { { K::knob, "formant", "Formant", true, "Lower: bigger, deeper. Higher: smaller, chipmunk." }, { K::knob, "release", "Release" },
                         { K::knob, "clarity", "Clarity", false, "Lets your S and T through, so the words stay clear" } }, 2.0f },
        }, 1300, 660, 170);
    }

    //==========================================================================
    // KRD - Konvolver: convolution reverb with built-in spaces, or your own impulse response.
    class Konvolver final : public KordProcessor, private Timer
    {
    public:
        Konvolver() : KordProcessor ("KRD - Konvolver", { false, true, true, 25.0f }) {}
        ~Konvolver() override   { stopTimer(); }
        String tagline() const override   { return "Real spaces from impulse responses"; }
        Colour accent() const override    { return Colour (0xffa58cff); }
        AudioProcessorEditor* createEditor() override;
        double tailSeconds() const override   { return 6.0; }

        static const StringArray& spaceNames()
        {
            static const StringArray n { "Vocal booth", "Studio room", "Plate", "Wood hall", "Big hall", "Cathedral", "Your own file" };
            return n;
        }
        String customPath()   { return params().state.getProperty ("irPath").toString(); }
        void setCustomFile (const File& f)
        {
            params().state.setProperty ("irPath", f.getFullPathName(), nullptr);
            if (auto* p = param ("space")) p->setValueNotifyingHost (p->convertTo0to1 (6.0f));
            loadNow();
        }
        // The loaded IR (for the display), envelope in dB per 10 ms.
        std::vector<float> irEnvelope;
        String irName;

        Presets factoryPresets() override
        {
            Presets l;
            addPreset (l, "Vocal: plate", [] (KordProcessor& p) { dyn::put (p, "space", 2); dyn::put (p, "predelay", 25); dyn::put (p, "lowcut", 250); dyn::put (p, "mix", 20); });
            addPreset (l, "Room glue", [] (KordProcessor& p) { dyn::put (p, "space", 1); dyn::put (p, "predelay", 0); dyn::put (p, "mix", 15); });
            addPreset (l, "Adlibs: cathedral", [] (KordProcessor& p) { dyn::put (p, "space", 5); dyn::put (p, "predelay", 40); dyn::put (p, "lowcut", 300); dyn::put (p, "mix", 25); });
            return l;
        }

    protected:
        void addParameters (Layout& l) override
        {
            dyn::addChoice (l, "space", "Space", spaceNames(), 2);
            dyn::addFloat (l, "length", "Length", 25, 200, 100, "%");
            dyn::addFloat (l, "predelay", "Pre-delay", 0, 200, 15, "ms", 40.0f);
            dyn::addFloat (l, "lowcut", "Low cut", 20, 1000, 150, "Hz", 200.0f, 1.0f);
            dyn::addFloat (l, "highcut", "High cut", 1000, 20000, 14000, "Hz", 6000.0f, 1.0f);
        }
        void prepare (double rate, int block, int ch) override
        {
            juce::dsp::ProcessSpec spec { rate, (uint32) block, (uint32) jmax (2, ch) };
            conv.prepare (spec);
            for (auto& d : pre) d.assign ((size_t) nextPowerOfTwo ((int) (rate * 0.25) + 4), 0.0f);
            w = 0;
            for (auto& f : eq) f.reset();
            eqLo = eqHi = 0;
            loadNow();
            startTimerHz (4);
        }
        void process (AudioBuffer<float>& b, int n) override
        {
            auto chans = jmin (2, b.getNumChannels());
            auto preS = (int) (value ("predelay") * 0.001f * (float) sr);
            auto mask = (int) pre[0].size() - 1;
            for (int i = 0; i < n; ++i)
            {
                for (int c = 0; c < chans; ++c)
                {
                    pre[c][(size_t) w] = b.getSample (c, i);
                    b.setSample (c, i, pre[c][(size_t) ((w - preS) & mask)]);
                }
                w = (w + 1) & mask;
            }
            AudioBuffer<float> view (b.getArrayOfWritePointers(), chans, n);
            juce::dsp::AudioBlock<float> block (view);
            conv.process (juce::dsp::ProcessContextReplacing<float> (block));

            auto lo = value ("lowcut"), hi = value ("highcut");
            if (std::abs (lo - eqLo) > 0.5f || std::abs (hi - eqHi) > 0.5f)
            {
                eqLo = lo; eqHi = hi;
                for (int c = 0; c < 2; ++c) { eq[c * 2].c = dsp::make (Shape::lowCut, lo, 0, 0.707, sr); eq[c * 2 + 1].c = dsp::make (Shape::highCut, hi, 0, 0.707, sr); }
            }
            for (int c = 0; c < chans; ++c)
            {
                auto* d = b.getWritePointer (c);
                // JUCE normalises the IR to a low level (about -18 dB for noise in); +12 dB puts the wet near the dry.
                for (int i = 0; i < n; ++i) d[i] = 4.0f * eq[c * 2 + 1].process (eq[c * 2].process (d[i]));
            }
        }

    private:
        juce::dsp::Convolution conv;
        std::vector<float> pre[2];
        int w = 0;
        dsp::Biquad eq[4];
        float eqLo = 0, eqHi = 0;
        int loadedSpace = -1;
        float loadedLength = -1;
        String loadedPath;

        void timerCallback() override
        {
            if (roundToInt (value ("space")) != loadedSpace || std::abs (value ("length") - loadedLength) > 0.5f
                 || (loadedSpace == 6 && customPath() != loadedPath))
                loadNow();
        }

        // Builds one of the built-in spaces: early reflections, then decaying noise that darkens over time.
        AudioBuffer<float> makeSpace (int space, float lengthScale) const
        {
            struct Def { float seconds, early, darken, density; };
            const Def defs[] = { { 0.35f, 0.012f, 3.0f, 0.6f }, { 0.8f, 0.02f, 2.0f, 0.8f }, { 1.8f, 0.0f, 0.8f, 1.0f },
                                 { 2.2f, 0.03f, 1.6f, 0.9f }, { 3.5f, 0.045f, 1.2f, 1.0f }, { 6.0f, 0.06f, 0.9f, 1.0f } };
            auto d = defs[jlimit (0, 5, space)];
            auto rt60 = d.seconds * lengthScale;
            auto len = (int) (sr * jmin (8.0f, rt60 * 1.1f));
            AudioBuffer<float> ir (2, len);
            ir.clear();
            Random r (1234 + space);
            for (int c = 0; c < 2; ++c)
            {
                auto* x = ir.getWritePointer (c);
                float lp = 0;
                for (int i = 0; i < len; ++i)
                {
                    auto t = (float) i / (float) sr;
                    auto decay = std::pow (10.0f, -3.0f * t / rt60);
                    auto attack = jmin (1.0f, t / 0.004f);
                    auto n = (r.nextFloat() * 2.0f - 1.0f) * (r.nextFloat() < d.density ? 1.0f : 0.2f);
                    // Darker as it goes on: the low-pass closes with time.
                    auto cutoff = jlimit (0.02f, 0.95f, 0.9f * std::exp (-t * d.darken));
                    lp += cutoff * (n - lp);
                    x[i] = lp * decay * attack;
                }
                // Early reflections: a few clear taps (different per side).
                if (d.early > 0)
                    for (int k = 1; k <= 6; ++k)
                    {
                        auto at = (int) (sr * d.early * (0.5f + 0.37f * (float) k + 0.11f * (float) c));
                        if (at < len) x[at] += 0.5f / (float) k * (k % 2 ? 1.0f : -1.0f);
                    }
            }
            return ir;
        }

        void loadNow()
        {
            if (sr <= 0) return;
            auto space = roundToInt (value ("space"));
            auto length = value ("length");
            AudioBuffer<float> ir;
            String name = spaceNames()[space];
            if (space == 6)
            {
                File f (customPath());
                AudioFormatManager fm;
                fm.registerBasicFormats();
                if (std::unique_ptr<AudioFormatReader> rd { f.existsAsFile() ? fm.createReaderFor (f) : nullptr })
                {
                    auto len = (int) std::min<int64> (rd->lengthInSamples, (int64) (rd->sampleRate * 10.0));
                    ir.setSize ((int) jlimit (1u, 2u, rd->numChannels), len);
                    rd->read (&ir, 0, len, 0, true, true);
                    // Length: shorten by fading out early (longer than the file isn't possible).
                    auto keep = (int) ((float) len * jmin (1.0f, length / 100.0f));
                    for (int c = 0; c < ir.getNumChannels(); ++c)
                        for (int i = 0; i < len; ++i)
                            ir.setSample (c, i, ir.getSample (c, i) * (i < keep ? 1.0f : 0.0f) * jlimit (0.0f, 1.0f, (float) (keep - i) / (0.05f * (float) keep)));
                    name = f.getFileNameWithoutExtension();
                    conv.loadImpulseResponse (std::move (ir), rd->sampleRate, juce::dsp::Convolution::Stereo::yes,
                                              juce::dsp::Convolution::Trim::yes, juce::dsp::Convolution::Normalise::yes);
                    ir = AudioBuffer<float>();
                }
                else
                    name = "No file chosen";
            }
            else
            {
                ir = makeSpace (space, length / 100.0f);
                envelopeOf (ir);
                conv.loadImpulseResponse (std::move (ir), sr, juce::dsp::Convolution::Stereo::yes,
                                          juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::yes);
            }
            irName = name;
            loadedSpace = space; loadedLength = length; loadedPath = customPath();
        }

        void envelopeOf (const AudioBuffer<float>& ir)
        {
            std::vector<float> e;
            auto step = jmax (1, (int) (sr * 0.01));
            for (int i = 0; i < ir.getNumSamples(); i += step)
            {
                float m = 0;
                for (int k = i; k < jmin (ir.getNumSamples(), i + step); ++k) m = jmax (m, std::abs (ir.getSample (0, k)));
                e.push_back (Decibels::gainToDecibels (m, -80.0f));
            }
            irEnvelope = std::move (e);
        }
    };

    class KonvolverView final : public Component, public ui::Tickable
    {
    public:
        explicit KonvolverView (Konvolver& p) : proc (p)
        {
            choose.onClick = [this]
            {
                chooser = std::make_unique<FileChooser> ("Choose an impulse response (WAV or AIFF)", File(), "*.wav;*.aif;*.aiff");
                chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [this] (const FileChooser& fc)
                {
                    if (fc.getResult().existsAsFile()) proc.setCustomFile (fc.getResult());
                });
            };
            choose.setTooltip ("Use your own impulse response: a recording of a real room, plate or hardware unit");
            addAndMakeVisible (choose);
        }
        void tick() override   { repaint(); }
        void resized() override   { choose.setBounds (getWidth() - 200, 12, 184, 26); }
        // A small picture of each space.
        static void drawSpace (Graphics& g, Rectangle<float> r, int space, Colour accent)
        {
            auto wall = Colour (0xff2a2d33), edge = Colour (0xff5d616a), floor = Colour (0xff1b1d21);
            auto c = r.getCentre();
            switch (space)
            {
                case 0:   // Vocal booth: a small foam box with a mic
                {
                    auto box = r.withSizeKeepingCentre (r.getHeight() * 0.9f, r.getHeight() * 0.8f);
                    g.setColour (wall); g.fillRoundedRectangle (box, 6.0f);
                    g.setColour (Colour (0xff3a3e46));
                    for (float y = box.getY() + 8.0f; y < box.getBottom() - 8.0f; y += 12.0f)
                        for (float x = box.getX() + 8.0f; x < box.getRight() - 8.0f; x += 12.0f)
                        {
                            Path wedge; wedge.addTriangle (x, y + 10.0f, x + 5.0f, y, x + 10.0f, y + 10.0f);
                            g.fillPath (wedge);
                        }
                    g.setColour (edge); g.drawRoundedRectangle (box, 6.0f, 2.0f);
                    g.setColour (Colour (0xffc8cbd1));
                    g.drawLine (c.x, c.y - 4.0f, c.x, box.getBottom() - 6.0f, 2.5f);
                    g.drawLine (c.x - 16.0f, box.getBottom() - 6.0f, c.x + 16.0f, box.getBottom() - 6.0f, 2.5f);
                    g.setColour (accent); g.fillRoundedRectangle (Rectangle<float> (14.0f, 26.0f).withCentre ({ c.x, c.y - 18.0f }), 7.0f);
                    break;
                }
                case 1:   // Studio room: diffusers on the back wall and a desk
                {
                    auto room = r.reduced (r.getWidth() * 0.06f, r.getHeight() * 0.1f);
                    g.setColour (wall); g.fillRect (room);
                    auto back = room.reduced (room.getWidth() * 0.18f, room.getHeight() * 0.16f).translated (0.0f, -room.getHeight() * 0.08f);
                    g.setColour (floor); g.fillRect (room.withTop (back.getBottom()));
                    g.setColour (edge);
                    g.drawLine (room.getX(), room.getY(), back.getX(), back.getY()); g.drawLine (room.getRight(), room.getY(), back.getRight(), back.getY());
                    g.drawLine (room.getX(), room.getBottom(), back.getX(), back.getBottom()); g.drawLine (room.getRight(), room.getBottom(), back.getRight(), back.getBottom());
                    g.drawRect (back, 1.0f);
                    Random rng (7);
                    auto slotW = back.getWidth() / 14.0f;
                    for (int i = 0; i < 14; ++i)
                    {
                        auto h = back.getHeight() * (0.3f + 0.5f * rng.nextFloat());
                        g.setColour (Colour (0xff6b5a46).withMultipliedBrightness (0.8f + 0.4f * rng.nextFloat()));
                        g.fillRect (Rectangle<float> (back.getX() + slotW * (float) i + 1.0f, back.getCentreY() - h * 0.5f, slotW - 2.0f, h));
                    }
                    auto desk = Rectangle<float> (back.getWidth() * 0.7f, room.getHeight() * 0.16f).withCentre ({ c.x, room.getBottom() - room.getHeight() * 0.12f });
                    g.setColour (Colour (0xff3c4048)); g.fillRoundedRectangle (desk, 3.0f);
                    g.setColour (accent.withAlpha (0.8f));
                    for (int i = 0; i < 12; ++i) g.fillRect (desk.getX() + 6.0f + (desk.getWidth() - 12.0f) * (float) i / 12.0f, desk.getY() + 4.0f, 3.0f, desk.getHeight() * 0.4f);
                    break;
                }
                case 2:   // Plate: a metal sheet hanging on springs in a frame
                {
                    auto frame = r.reduced (r.getWidth() * 0.08f, r.getHeight() * 0.08f);
                    g.setColour (edge); g.drawRoundedRectangle (frame, 4.0f, 3.0f);
                    auto plate = frame.reduced (frame.getWidth() * 0.12f, frame.getHeight() * 0.16f);
                    g.setGradientFill (ColourGradient (Colour (0xffd9dce2), plate.getX(), plate.getY(), Colour (0xff6c7079), plate.getRight(), plate.getBottom(), false));
                    g.fillRect (plate);
                    g.setGradientFill (ColourGradient (Colours::white.withAlpha (0.5f), plate.getX(), plate.getY(), Colours::transparentWhite, plate.getCentreX(), plate.getCentreY(), false));
                    g.fillRect (plate);
                    g.setColour (accent);
                    for (auto corner : { plate.getTopLeft(), plate.getTopRight(), plate.getBottomLeft(), plate.getBottomRight() })
                    {
                        auto to = Point<float> (corner.x < c.x ? frame.getX() : frame.getRight(), corner.y < c.y ? frame.getY() : frame.getBottom());
                        Path spring; spring.startNewSubPath (corner);
                        for (int i = 1; i <= 8; ++i)
                        {
                            auto p = corner + (to - corner) * ((float) i / 8.0f);
                            auto n = Point<float> (-(to - corner).y, (to - corner).x) / jmax (1.0f, corner.getDistanceFrom (to)) * 4.0f;
                            spring.lineTo (i == 8 ? p : p + (i % 2 == 0 ? n : -n));
                        }
                        g.strokePath (spring, PathStrokeType (1.4f));
                    }
                    break;
                }
                case 3:   // Wood hall: slatted walls and rows of seats
                case 4:   // Big hall: balconies and ceiling reflectors
                {
                    auto hall = r.reduced (r.getWidth() * 0.04f, r.getHeight() * 0.06f);
                    auto stage = Rectangle<float> (hall.getWidth() * (space == 3 ? 0.42f : 0.34f), hall.getHeight() * 0.22f).withCentre ({ c.x, hall.getY() + hall.getHeight() * 0.34f });
                    g.setColour (space == 3 ? Colour (0xff4a3a2a) : wall);
                    Path shell;
                    shell.startNewSubPath (hall.getX(), hall.getBottom());
                    shell.lineTo (stage.getX(), stage.getY());
                    shell.lineTo (stage.getRight(), stage.getY());
                    shell.lineTo (hall.getRight(), hall.getBottom());
                    shell.closeSubPath();
                    g.fillPath (shell);
                    if (space == 3)
                    {
                        g.setColour (Colour (0xff8a6a48));
                        for (int i = 0; i < 9; ++i)
                        {
                            auto u = (float) i / 8.0f;
                            g.drawLine (jmap (u, hall.getX(), stage.getX()), jmap (u, hall.getBottom(), stage.getY()), jmap (u, hall.getX(), stage.getX()), jmap (u, hall.getBottom(), stage.getY()) - 26.0f * (1.0f - u * 0.6f), 2.0f);
                            g.drawLine (jmap (u, hall.getRight(), stage.getRight()), jmap (u, hall.getBottom(), stage.getY()), jmap (u, hall.getRight(), stage.getRight()), jmap (u, hall.getBottom(), stage.getY()) - 26.0f * (1.0f - u * 0.6f), 2.0f);
                        }
                    }
                    else
                    {
                        g.setColour (edge);
                        for (int i = 0; i < 3; ++i)
                        {
                            Path balcony;
                            auto y = hall.getY() + hall.getHeight() * (0.5f + 0.14f * (float) i);
                            balcony.startNewSubPath (hall.getX() + 6.0f, y);
                            balcony.quadraticTo (c.x, y + 22.0f, hall.getRight() - 6.0f, y);
                            g.strokePath (balcony, PathStrokeType (1.6f));
                        }
                        g.setColour (Colour (0xff8d929b));
                        for (int i = 0; i < 5; ++i)
                        {
                            auto x = stage.getX() + stage.getWidth() * ((float) i + 0.5f) / 5.0f;
                            g.drawLine (x - 12.0f, hall.getY() + 6.0f + (float) (i % 2) * 4.0f, x + 12.0f, hall.getY() + 12.0f + (float) (i % 2) * 4.0f, 2.0f);
                        }
                    }
                    g.setColour (accent.withAlpha (0.85f));
                    g.fillRect (stage.withTop (stage.getBottom() - 6.0f));
                    g.setColour (Colour (0xff3a3d44));
                    for (int row = 0; row < 4; ++row)
                    {
                        auto y = stage.getBottom() + 14.0f + (float) row * 14.0f;
                        auto halfW = stage.getWidth() * 0.5f + (float) row * 18.0f;
                        for (float x = c.x - halfW; x <= c.x + halfW; x += 9.0f)
                            g.fillRoundedRectangle (x, y, 6.0f, 6.0f, 1.5f);
                    }
                    break;
                }
                case 5:   // Cathedral: pointed arches and a rose window
                {
                    auto base = r.reduced (r.getWidth() * 0.06f, r.getHeight() * 0.06f);
                    for (int i = 0; i < 3; ++i)
                    {
                        auto w = base.getWidth() * (i == 1 ? 0.34f : 0.22f);
                        auto x = i == 0 ? base.getX() + base.getWidth() * 0.06f : i == 1 ? c.x - w * 0.5f : base.getRight() - base.getWidth() * 0.06f - w;
                        auto top = base.getY() + (i == 1 ? 0.0f : base.getHeight() * 0.22f);
                        Path arch;
                        arch.startNewSubPath (x, base.getBottom());
                        arch.lineTo (x, top + w * 0.7f);
                        arch.quadraticTo (x, top + w * 0.1f, x + w * 0.5f, top);
                        arch.quadraticTo (x + w, top + w * 0.1f, x + w, top + w * 0.7f);
                        arch.lineTo (x + w, base.getBottom());
                        g.setColour (i == 1 ? wall.brighter (0.15f) : wall);
                        g.fillPath (arch);
                        g.setColour (edge);
                        g.strokePath (arch, PathStrokeType (1.6f));
                    }
                    auto rose = Rectangle<float> (base.getWidth() * 0.16f, base.getWidth() * 0.16f).withCentre ({ c.x, base.getY() + base.getHeight() * 0.3f });
                    g.setColour (accent.withAlpha (0.85f)); g.fillEllipse (rose);
                    g.setColour (Colour (0xff1b1d21));
                    for (int k = 0; k < 8; ++k)
                    {
                        auto ang = (float) k * MathConstants<float>::pi / 4.0f;
                        g.drawLine (rose.getCentreX(), rose.getCentreY(), rose.getCentreX() + std::cos (ang) * rose.getWidth() * 0.5f, rose.getCentreY() + std::sin (ang) * rose.getWidth() * 0.5f, 1.5f);
                    }
                    g.drawEllipse (rose.reduced (rose.getWidth() * 0.28f), 1.5f);
                    break;
                }
                default:  // Your own file: a waveform
                {
                    Path w;
                    for (int i = 0; i <= 120; ++i)
                    {
                        auto u = (float) i / 120.0f;
                        auto y = c.y + std::sin (u * 60.0f) * std::exp (-u * 3.0f) * r.getHeight() * 0.35f;
                        auto x = r.getX() + r.getWidth() * (0.1f + 0.8f * u);
                        if (i == 0) w.startNewSubPath (x, y); else w.lineTo (x, y);
                    }
                    g.setColour (accent);
                    g.strokePath (w, PathStrokeType (1.6f));
                    break;
                }
            }
        }

        void paint (Graphics& g) override
        {
            auto full = getLocalBounds().toFloat();
            ui::drawCard (g, full, 10.0f);
            auto accent = proc.accent();
            auto art = full.reduced (18.0f, 46.0f).removeFromLeft (full.getWidth() * 0.34f);
            g.setColour (Colours::black.withAlpha (0.3f));
            g.fillRoundedRectangle (art.expanded (6.0f, 4.0f), 8.0f);
            drawSpace (g, art, roundToInt (proc.value ("space")), accent);
            auto a = full.reduced (18.0f, 48.0f).withTrimmedLeft (full.getWidth() * 0.34f + 24.0f);
            g.setColour (ui::text());
            g.setFont (ui::font (15.0f, true));
            g.drawText (proc.irName.isEmpty() ? String ("...") : proc.irName, full.reduced (18.0f, 14.0f).removeFromTop (20.0f), Justification::topLeft);
            auto& e = proc.irEnvelope;
            if (e.size() > 1 && roundToInt (proc.value ("space")) != 6)
            {
                // The pre-delay is the gap before the decay starts
                auto pre = proc.value ("predelay") * 0.001f;
                auto total = (float) e.size() * 0.01f + pre;
                auto startX = a.getX() + a.getWidth() * pre / jmax (0.01f, total);
                g.setColour (ui::dim().withAlpha (0.6f));
                float dashes[] = { 3.0f, 3.0f };
                g.drawDashedLine ({ a.getX(), a.getBottom() - 1.0f, startX, a.getBottom() - 1.0f }, dashes, 2, 1.2f);
                g.setColour (Colours::white);
                g.fillRoundedRectangle (a.getX(), a.getY(), 3.0f, a.getHeight(), 1.5f);
                if (pre > 0.001f)
                {
                    g.setColour (ui::dim());
                    g.setFont (ui::font (9.5f, true));
                    g.drawText (String (roundToInt (pre * 1000.0f)) + " ms", Rectangle<float> (a.getX() + 6.0f, a.getBottom() - 16.0f, 80.0f, 12.0f), Justification::left);
                }
                Path p;
                p.startNewSubPath (startX, a.getBottom());
                for (size_t i = 0; i < e.size(); ++i)
                    p.lineTo (startX + (a.getRight() - startX) * (float) i / (float) (e.size() - 1), jmap (jlimit (-60.0f, 0.0f, e[i]), -60.0f, 0.0f, a.getBottom(), a.getY()));
                p.lineTo (a.getRight(), a.getBottom());
                p.closeSubPath();
                g.setGradientFill (ColourGradient (accent.withAlpha (0.5f), a.getX(), 0.0f, accent.withAlpha (0.05f), a.getRight(), 0.0f, false));
                g.fillPath (p);
                g.setColour (accent);
                g.strokePath (p, PathStrokeType (1.2f));
                g.setColour (ui::dim());
                g.setFont (ui::font (10.0f, true));
                g.drawText (String (total, 1) + " s", a.withY (a.getBottom() + 4.0f).withHeight (14.0f), Justification::right);
            }
            else
            {
                g.setColour (ui::dim());
                g.setFont (ui::font (13.0f));
                g.drawText ("Your own impulse response is loaded. Choose another with the button above.", a, Justification::centred);
            }
        }
    private:
        Konvolver& proc;
        TextButton choose { "Use your own file..." };
        std::unique_ptr<FileChooser> chooser;
    };

    AudioProcessorEditor* Konvolver::createEditor()
    {
        using K = ui::Item::Kind;
        return new ui::GenericEditor (*this, std::make_unique<KonvolverView> (*this), {
            { "Space", { { K::segments, "space", "Space" } }, 2.6f },
            { "Shape", { { K::knob, "length", "Length" }, { K::knob, "predelay", "Pre-delay" } }, 1.3f },
            { "Tone", { { K::knob, "lowcut", "Low cut" }, { K::knob, "highcut", "High cut" } }, 1.3f },
        }, 1240, 640, 170);
    }

    // Offline check of KRD - Autotune on a real vocal file (see --autotune-file).
    String autotuneFileReport (const File& in, const File& out, int key, int scale, float speedMs)
    {
        AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> rd (fm.createReaderFor (in));
        if (rd == nullptr) return "Can't read " + in.getFullPathName();
        auto len = (int) rd->lengthInSamples;
        auto rate = rd->sampleRate;
        AudioBuffer<float> audio (2, len);
        rd->read (&audio, 0, len, 0, true, true);
        if (rd->numChannels == 1) audio.copyFrom (1, 0, audio, 0, 0, len);
        AudioBuffer<float> dry;
        dry.makeCopyOf (audio);

        auto made = createInstance ("autotune");
        auto* atp = dynamic_cast<Autotune*> (made.get());
        if (atp == nullptr) return "KRD - Autotune isn't available";
        auto& at = *atp;
        dyn::put (at, "key", (float) key); dyn::put (at, "scale", (float) scale);
        dyn::put (at, "speed", speedMs); dyn::put (at, "amount", 100); dyn::put (at, "humanize", 0);
        if (SystemStats::getEnvironmentVariable ("KORD_AT_LOWLAT", {}) == "1") dyn::put (at, "mode", 1);
        // KORD_AT_SET: more settings, "vibrato=60 formant=-3"
        for (auto& t : StringArray::fromTokens (SystemStats::getEnvironmentVariable ("KORD_AT_SET", {}), " ", {}))
            dyn::put (at, t.upToFirstOccurrenceOf ("=", false, false).toRawUTF8(), t.fromFirstOccurrenceOf ("=", false, false).getFloatValue());
        at.setPlayConfigDetails (2, 2, rate, 512);
        at.prepareToPlay (rate, 512);
        MidiBuffer midi;
        auto lat = at.getLatencySamples();
        AudioBuffer<float> padded (2, len + lat);
        padded.clear();
        for (int c = 0; c < 2; ++c) padded.copyFrom (c, 0, audio, c, 0, len);
        for (int pos = 0; pos < padded.getNumSamples(); pos += 512)
        {
            auto blk = jmin (512, padded.getNumSamples() - pos);
            AudioBuffer<float> view (padded.getArrayOfWritePointers(), 2, pos, blk);
            at.processBlock (view, midi);
        }
        for (int c = 0; c < 2; ++c) audio.copyFrom (c, 0, padded, c, lat, len);

        // Measure: pitch distance to the nearest scale note, and aperiodicity (1 - YIN confidence).
        struct Stats { int voiced = 0, within10 = 0, within25 = 0; std::vector<float> dev; double aper = 0; };
        auto measure = [&] (const AudioBuffer<float>& buf)
        {
            Stats st;
            pitchrt::Yin y;
            y.prepare (rate, 70.0f, 1000.0f);
            for (int i = 0; i < len; ++i)
                if (y.push (buf.getSample (0, i)) && y.hz > 0 && y.confidence > 0.5f && y.level > 0.01f)
                {
                    auto m = hzToMidi (y.hz);
                    auto cents = std::abs (m - pitchrt::nearestInScale (m, key, scale)) * 100.0f;
                    ++st.voiced;
                    st.dev.push_back (cents);
                    if (cents <= 10) ++st.within10;
                    if (cents <= 25) ++st.within25;
                    st.aper += 1.0 - y.confidence;
                }
            std::sort (st.dev.begin(), st.dev.end());
            return st;
        };
        auto describe = [] (const char* name, Stats& st)
        {
            if (st.voiced == 0) return String (name) + ": no sung notes found\n";
            return String (name) + ": " + String (st.voiced) + " pitched moments, within 10 cents of a scale note: "
                   + String (100.0 * st.within10 / st.voiced, 1) + "%, within 25: " + String (100.0 * st.within25 / st.voiced, 1)
                   + "%, median off by " + String (st.dev[st.dev.size() / 2], 1) + " cents, roughness "
                   + String (st.aper / st.voiced, 3) + "\n";
        };
        auto a = measure (dry), b2 = measure (audio);
        auto report = describe ("Input ", a) + describe ("Output", b2);
        report << "Level: input " << String (Decibels::gainToDecibels (dry.getRMSLevel (0, 0, len)), 1) << " dB RMS, output "
               << String (Decibels::gainToDecibels (audio.getRMSLevel (0, 0, len)), 1) << " dB RMS; latency " << lat << " samples";

        if (out != File())
        {
            out.deleteFile();
            WavAudioFormat wav;
            if (auto os = out.createOutputStream())
                if (std::unique_ptr<AudioFormatWriter> wr { wav.createWriterFor (os.release(), rate, 1, 24, {}, 0) })
                    wr->writeFromAudioSampleBuffer (audio, 0, len);
        }
        return report;
    }

    static Registration atReg ({ "autotune", "KRD - Autotune", "Pitch", [] { return std::make_unique<Autotune>(); } });
    static Registration vocReg ({ "vocoder", "KRD - Vocoder", "Pitch", [] { return std::make_unique<Vocoder>(); } });
    static Registration konvReg ({ "konvolver", "KRD - Konvolver", "Reverb", [] { return std::make_unique<Konvolver>(); } });
}
