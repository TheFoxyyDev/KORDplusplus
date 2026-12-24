#include "InputLevelCheck.h"

namespace mixchive::levelcheck
{
    using namespace juce;

    // Targets for recording vocals at 24-bit: loudest peaks around -10 dBFS, leaving room for the
    // unexpected shout; the body of the singing around -18 to -24. 24-bit has so little noise that
    // recording "hot" gains nothing and risks clipping, which can't be undone.
    Verdict judge (float peakDb, float typicalDb)
    {
        Verdict v;
        auto turn = [] (float db)
        {
            auto amount = std::abs (db);
            return amount < 3.0f ? String ("a touch") : amount < 8.0f ? String ("about 1/8 of a turn") : amount < 15.0f ? String ("about a quarter turn")
                                                                                                                          : String ("about half a turn");
        };

        if (peakDb < -60.0f)
        {
            v.level = Verdict::Level::noSignal;
            v.headline = "No signal";
            v.advice = "Nothing came in. Check the mic cable, that this track's input is the one the mic is plugged into (In: on the REC track), "
                       "and turn on 48V phantom power on the Scarlett if it's a condenser mic.";
        }
        else if (peakDb < -30.0f)
        {
            v.level = Verdict::Level::veryQuiet;
            v.headline = "Far too quiet";
            v.advice = "Peaks only reached " + String (peakDb, 1) + " dBFS. Turn the Gain knob up " + turn (-10.0f - peakDb)
                       + ". If it's already high: is 48V on for a condenser mic, and is the INST button off?";
        }
        else if (peakDb < -16.0f)
        {
            v.level = Verdict::Level::quiet;
            v.headline = "A bit quiet";
            v.advice = "Peaks reached " + String (peakDb, 1) + " dBFS. Turn the Gain knob up " + turn (-10.0f - peakDb)
                       + " so your loudest notes land around -10 dBFS (the ring around the knob just touching amber on the loudest words).";
        }
        else if (peakDb < -5.0f)
        {
            v.level = Verdict::Level::good;
            v.headline = "Good level";
            v.advice = "Peaks at " + String (peakDb, 1) + " dBFS, singing mostly around " + String (typicalDb, 0)
                       + " dBFS: room for a louder take, plenty above the noise. Leave the knob where it is.";
        }
        else if (peakDb < -0.5f)
        {
            v.level = Verdict::Level::hot;
            v.headline = "Hot";
            v.advice = "Peaks reached " + String (peakDb, 1) + " dBFS: fine if that was really your loudest, but one louder ad-lib will clip. "
                       "Turn the Gain knob down " + turn (peakDb + 10.0f) + ".";
        }
        else
        {
            v.level = Verdict::Level::clipping;
            v.headline = "Clipping";
            v.advice = "You hit 0 dBFS: that distortion is recorded into the take and can't be fixed in the mix. Turn the Gain knob down "
                       + turn (peakDb + 10.0f) + " (the ring around it should never go red), and step back a little on the loud parts.";
        }
        return v;
    }

    //==========================================================================
    namespace
    {
        class CheckPanel : public Component, private Timer
        {
        public:
            CheckPanel (AppContext& c, te::AudioTrack& t, te::LevelMeasurer& m) : ctx (c), track (&t), measurer (&m)
            {
                measurer->addClient (client);
                title.setText ("Input level check: " + t.getName() + " (" + ctx.session.getInputFor (t) + ")", dontSendNotification);
                title.setFont (theme::ui (16.0f, true));
                instructions.setText ("Put your headphones on, press Start, then sing the loudest part of the song for 8 seconds, "
                                      "as loud as you'll really sing it.", dontSendNotification);
                instructions.setFont (theme::ui (13.0f));
                instructions.setColour (Label::textColourId, theme::dim);
                instructions.setJustificationType (Justification::topLeft);
                result.setFont (theme::ui (13.5f));
                result.setJustificationType (Justification::topLeft);
                start.onClick = [this] { begin(); };
                for (auto* comp : std::initializer_list<Component*> { &title, &instructions, &result, &start })
                    addAndMakeVisible (comp);
                setSize (560, 330);
                startTimerHz (30);
            }

            ~CheckPanel() override
            {
                if (auto* at = dynamic_cast<te::AudioTrack*> (track.get()); at != nullptr && ctx.session.inputMeterFor (*at) == measurer)
                    measurer->removeClient (client);
            }

            void begin()
            {
                samples.clear();
                peak = -100.0f;
                running = true;
                startedAt = Time::getMillisecondCounter();
                start.setEnabled (false);
                result.setText ({}, dontSendNotification);
                headline = {};
            }

            void timerCallback() override
            {
                // The input can change under us (another device chosen): follow it.
                if (auto* at = dynamic_cast<te::AudioTrack*> (track.get()))
                {
                    auto* m = ctx.session.inputMeterFor (*at);
                    if (m != measurer)
                    {
                        measurer = m;   // the old one went away with its device
                        if (measurer != nullptr) measurer->addClient (client);
                    }
                }
                if (measurer == nullptr) return;

                float now = -100.0f;
                for (int ch = 0; ch < 2; ++ch)
                    now = jmax (now, client.getAndClearAudioLevel (ch).dB);
                live = jmax (now, live - 1.5f);

                if (running)
                {
                    peak = jmax (peak, now);
                    if (now > -60.0f) samples.push_back (now);
                    auto elapsed = (Time::getMillisecondCounter() - startedAt) / 1000.0;
                    if (elapsed >= 8.0)
                        finish();
                }
                repaint();
            }

            void finish()
            {
                running = false;
                start.setEnabled (true);
                start.setButtonText ("Check again");

                float typical = -100.0f;
                if (! samples.empty())
                {
                    // The body of the singing: the median of the louder half (ignores breaths and gaps).
                    std::sort (samples.begin(), samples.end());
                    std::vector<float> upper (samples.begin() + (long) samples.size() / 2, samples.end());
                    typical = upper[upper.size() / 2];
                }
                auto v = judge (peak, typical);
                headline = v.headline;
                headlineColour = v.level == Verdict::Level::good ? theme::good
                               : v.level == Verdict::Level::hot || v.level == Verdict::Level::quiet ? theme::warn : theme::bad;
                result.setText (v.advice, dontSendNotification);
                ctx.showMessage ("Input level: " + v.headline + " (peak " + String (peak, 1) + " dBFS)");
            }

            void paint (Graphics& g) override
            {
                g.fillAll (theme::panel);
                auto meterArea = meterBounds.toFloat();

                // Scale -60..0 dBFS with the target zone (-16..-5) in green.
                auto xOf = [&] (float db) { return jmap (jlimit (-60.0f, 0.0f, db), -60.0f, 0.0f, meterArea.getX(), meterArea.getRight()); };
                g.setColour (theme::bg);
                g.fillRoundedRectangle (meterArea, 4.0f);
                g.setColour (theme::good.withAlpha (0.18f));
                g.fillRect (Rectangle<float>::leftTopRightBottom (xOf (-16.0f), meterArea.getY(), xOf (-5.0f), meterArea.getBottom()));
                g.setColour (theme::bad.withAlpha (0.18f));
                g.fillRect (Rectangle<float>::leftTopRightBottom (xOf (-0.5f), meterArea.getY(), meterArea.getRight(), meterArea.getBottom()));

                auto colour = live > -0.5f ? theme::bad : live > -5.0f ? theme::warn : live > -16.0f ? theme::good : theme::accent;
                g.setColour (colour);
                g.fillRoundedRectangle (meterArea.withRight (xOf (live)).reduced (0.0f, 4.0f), 3.0f);
                if (peak > -100.0f)
                {
                    g.setColour (theme::text);
                    g.fillRect (Rectangle<float> (xOf (peak) - 1.0f, meterArea.getY(), 2.0f, meterArea.getHeight()));
                }

                g.setFont (theme::mono (10.0f));
                g.setColour (theme::dim);
                for (int db = -60; db <= 0; db += 6)
                    g.drawText (String (db), Rectangle<float> (xOf ((float) db) - 15.0f, meterArea.getBottom() + 2.0f, 30.0f, 12.0f), Justification::centred);
                g.drawText ("target", Rectangle<float> (xOf (-16.0f), meterArea.getY() - 14.0f, xOf (-5.0f) - xOf (-16.0f), 12.0f), Justification::centred);

                if (running)
                {
                    auto left = 8.0 - (Time::getMillisecondCounter() - startedAt) / 1000.0;
                    g.setColour (theme::accent);
                    g.setFont (theme::ui (15.0f, true));
                    g.drawText ("Sing now...  " + String (jmax (0.0, left), 0) + " s", headlineArea, Justification::centredLeft);
                }
                else if (headline.isNotEmpty())
                {
                    g.setColour (headlineColour);
                    g.setFont (theme::ui (18.0f, true));
                    g.drawText (headline + "   peak " + String (peak, 1) + " dBFS", headlineArea, Justification::centredLeft);
                }
            }

            void resized() override
            {
                auto r = getLocalBounds().reduced (20, 16);
                title.setBounds (r.removeFromTop (26));
                instructions.setBounds (r.removeFromTop (40));
                r.removeFromTop (18);
                meterBounds = r.removeFromTop (30);
                r.removeFromTop (20);
                headlineArea = r.removeFromTop (28);
                auto bottom = r.removeFromBottom (32);
                start.setBounds (bottom.removeFromRight (130));
                result.setBounds (r);
            }

        private:
            AppContext& ctx;
            te::Track::Ptr track;
            te::LevelMeasurer* measurer;
            te::LevelMeasurer::Client client;
            Label title, instructions, result;
            TextButton start { "Start" };
            Rectangle<int> meterBounds, headlineArea;
            std::vector<float> samples;
            float peak = -100.0f, live = -100.0f;
            bool running = false;
            uint32 startedAt = 0;
            String headline;
            Colour headlineColour = theme::text;
        };
    }

    void show (AppContext& ctx)
    {
        te::AudioTrack* track = nullptr;
        if (auto* sel = dynamic_cast<te::AudioTrack*> (ctx.session.getSelected()); sel != nullptr && ctx.session.isArmed (*sel)
              && ctx.session.inputMeterFor (*sel) != nullptr)
            track = sel;
        if (track == nullptr)
            if (auto* rec = ctx.session.getRecTrack(); rec != nullptr && ctx.session.inputMeterFor (*rec) != nullptr)
                track = rec;

        if (track == nullptr)
        {
            ctx.showMessage ("Choose an input first: click \"In\" on the REC track and pick the input your mic is plugged into.");
            return;
        }

        DialogWindow::LaunchOptions o;
        o.dialogTitle = "Input level check";
        o.dialogBackgroundColour = theme::panel;
        o.content.setOwned (new CheckPanel (ctx, *track, *ctx.session.inputMeterFor (*track)));
        o.useNativeTitleBar = true;
        o.resizable = false;
        o.launchAsync();
    }
}
