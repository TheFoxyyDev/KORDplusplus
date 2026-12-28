#include "Views.h"

// The Bounce window: what to bounce, the file name, and one or more file types from the same render.
namespace mixchive
{
    using namespace juce;

    namespace
    {
        using F = SessionController::BounceOptions::Format;

        struct BouncePanel : public Component
        {
            BouncePanel (SessionController& s, PropertiesFile& st, std::function<void (const String&)> msg)
                : session (s), settings (st), showMessage (std::move (msg))
            {
                auto tick = [this] (ToggleButton& b, const String& text, const char* key, bool on)
                {
                    b.setButtonText (text);
                    b.setToggleState (settings.getBoolValue (key, on), dontSendNotification);
                    addAndMakeVisible (b);
                };
                tick (mix, "Full mix, through the master chain", "bounceMix", true);
                tick (stemsMixed, "Stems, mixed: every track with its plugins, fader and pan", "bounceStemsMixed", false);
                tick (stemsDry, "Stems, dry: every track's raw audio, no plugins", "bounceStemsDry", false);
                tick (busStems, "Bus stems: Instrumental, Lead Vocals, Doubles, Adlibs...", "bounceBusStems", false);

                // Only the part selected on the ruler (right-drag across the bar numbers)
                selection = session.getEdit().getTransport().getLoopRange();
                auto hasPart = selection.getLength().inSeconds() > 0.01;
                String part = "Only the selected part  (right-drag across the bar numbers to select one)";
                if (hasPart)
                {
                    auto& ts = session.getEdit().tempoSequence;
                    auto bar = [&ts] (te::TimePosition t) { return ts.toBarsAndBeats (t).bars + 1; };
                    auto endBar = bar (selection.getEnd() - te::TimeDuration::fromSeconds (0.001));
                    part = "Only the selected part: bar " + String (bar (selection.getStart()))
                           + (endBar > bar (selection.getStart()) ? " to " + String (endBar) : String())
                           + "  (" + String (selection.getLength().inSeconds(), 1) + " s)";
                }
                tick (partOnly, part, "bouncePartOnly", false);
                if (! hasPart) partOnly.setToggleState (false, dontSendNotification);
                partOnly.setEnabled (hasPart);
                tick (ringOut, "Let reverb and delay ring out 3 s after it", "bounceRingOut", false);
                tick (reveal, "Show the folder when it's done", "bounceReveal", true);

                // File types. Before there were ticks there was one format: start from that.
                auto old = settings.getIntValue ("bounceFormat", 1);
                auto hasLame = SessionController::lameExecutable().existsAsFile();
                tick (wav, "WAV", "bounceWav", old <= 2);
                tick (mp3, "MP3", "bounceMp3", old == 3 || old == 4);
               #if JUCE_MAC
                tick (m4a, "M4A (AAC, 256 kbps)", "bounceM4a", old == 5);
               #else
                tick (m4a, "M4A (AAC, 192 kbps)", "bounceM4a", old == 5);
               #endif
                if (! hasLame) { mp3.setToggleState (false, dontSendNotification); mp3.setEnabled (false); mp3.setTooltip ("This build of KORD has no MP3 encoder"); }

                wavDepth.addItem ("16-bit", 1);
                wavDepth.addItem ("24-bit", 2);
                wavDepth.addItem ("32-bit float", 3);
                wavDepth.setSelectedId (settings.getIntValue ("bounceWavDepth", old == 2 ? 3 : 2), dontSendNotification);
                mp3Rate.addItem ("320 kbps", 1);
                mp3Rate.addItem ("192 kbps", 2);
                mp3Rate.setSelectedId (settings.getIntValue ("bounceMp3Rate", old == 4 ? 2 : 1), dontSendNotification);
                rate.addItem ("Same as the session", 1);
                rate.addItem ("44.1 kHz (CD, most streaming)", 2);
                rate.addItem ("48 kHz (video)", 3);
                rate.addItem ("96 kHz", 4);
                rate.setSelectedId (settings.getIntValue ("bounceRate", 1), dontSendNotification);
                for (auto* c : { &wavDepth, &mp3Rate, &rate }) addAndMakeVisible (c);

                name.setFont (theme::ui (14.0f));
                name.setSelectAllWhenFocused (true);
                name.setTooltip ("The mix's file name, and the start of the folder's. Empty it to get the usual name back.");
                name.onTextChange = [this] { edited = name.getText().trim().isNotEmpty() && name.getText() != usualName(); repaint(); };
                name.onFocusLost = [this] { if (! edited) name.setText (usualName(), dontSendNotification); repaint(); };
                addAndMakeVisible (name);

                status.setColour (Label::textColourId, theme::dim);
                status.setFont (theme::ui (12.0f));
                addAndMakeVisible (status);
                go.setColour (TextButton::buttonColourId, theme::accent.darker (0.25f));
                go.onClick = [this] { run(); };
                addAndMakeVisible (go);

                for (auto* b : { &mix, &partOnly, &wav, &mp3, &m4a })
                    b->onClick = [this] { update(); };
                name.setText (usualName(), dontSendNotification);
                update();
                setSize (600, 640);
            }

            String usualName() const
            {
                return File::createLegalFileName (session.bounceName (partOnly.getToggleState() ? selection : te::TimeRange()) + " - Mix");
            }

            void update()
            {
                ringOut.setEnabled (partOnly.getToggleState());
                name.setEnabled (mix.getToggleState());
                wavDepth.setEnabled (wav.getToggleState());
                mp3Rate.setEnabled (mp3.getToggleState());
                if (! edited) name.setText (usualName(), dontSendNotification);
                repaint();
            }

            void run()
            {
                SessionController::BounceOptions o;
                o.mix = mix.getToggleState();
                o.stemsMixed = stemsMixed.getToggleState();
                o.stemsDry = stemsDry.getToggleState();
                o.busStems = busStems.getToggleState();
                Array<F> formats;
                const F depths[] = { F::wav16, F::wav24, F::wav32 };
                if (wav.getToggleState()) formats.add (depths[jlimit (1, 3, wavDepth.getSelectedId()) - 1]);
                if (mp3.getToggleState()) formats.add (mp3Rate.getSelectedId() == 2 ? F::mp3_192 : F::mp3_320);
                if (m4a.getToggleState()) formats.add (F::aac256);
                const double rates[] = { 0.0, 44100.0, 48000.0, 96000.0 };
                o.sampleRate = rates[jlimit (1, 4, rate.getSelectedId()) - 1];
                if (edited) o.name = name.getText();
                if (partOnly.getToggleState())
                {
                    o.range = selection;
                    o.ringOut = ringOut.getToggleState();
                }

                for (auto& [key, b] : std::initializer_list<std::pair<const char*, ToggleButton*>> {
                         { "bounceMix", &mix }, { "bounceStemsMixed", &stemsMixed }, { "bounceStemsDry", &stemsDry }, { "bounceBusStems", &busStems },
                         { "bounceRingOut", &ringOut }, { "bounceReveal", &reveal }, { "bounceWav", &wav }, { "bounceM4a", &m4a } })
                    settings.setValue (key, b->getToggleState());
                if (partOnly.isEnabled()) settings.setValue ("bouncePartOnly", partOnly.getToggleState());
                if (mp3.isEnabled())      settings.setValue ("bounceMp3", mp3.getToggleState());
                settings.setValue ("bounceWavDepth", wavDepth.getSelectedId());
                settings.setValue ("bounceMp3Rate", mp3Rate.getSelectedId());
                settings.setValue ("bounceRate", rate.getSelectedId());

                if (! (o.mix || o.stemsMixed || o.stemsDry || o.busStems)) { say ("Tick at least one thing to bounce."); return; }
                if (formats.isEmpty())                                     { say ("Tick at least one file type."); return; }
                o.format = formats.removeAndReturn (0);
                o.also = formats;

                go.setEnabled (false);
                auto result = session.bounce (o, [this] (const String& m) { say (m); });
                go.setEnabled (true);

                if (result.files.isEmpty()) { say (result.problems.joinIntoString ("\n")); return; }
                auto files = String (result.files.size()) + (result.files.size() == 1 ? " file" : " files");
                say ("Bounced " + files + ".");
                showMessage ("Bounced " + files + " to " + result.folder.getFileName()
                             + (result.problems.isEmpty() ? String() : ". Problems: " + result.problems.joinIntoString ("; ")));
                if (reveal.getToggleState()) result.folder.revealToUser();
                if (auto* dw = findParentComponentOfClass<DialogWindow>())
                    dw->exitModalState (1);
            }

            void say (const String& m) { status.setText (m, dontSendNotification); }

            void paint (Graphics& g) override
            {
                g.fillAll (theme::panel);
                for (auto& [title, area] : cards)
                {
                    auto r = area.toFloat();
                    g.setGradientFill (ColourGradient (theme::raised.brighter (0.03f), 0, r.getY(), theme::panel.darker (0.08f), 0, r.getBottom(), false));
                    g.fillRoundedRectangle (r, 8.0f);
                    g.setColour (theme::line.brighter (0.1f));
                    g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, 1.0f);
                    g.setColour (theme::dim);
                    g.setFont (theme::ui (10.5f, true));
                    g.drawText (title, area.reduced (14, 9).removeFromTop (14), Justification::centredLeft);
                }
                g.setColour (theme::dim);
                g.setFont (theme::ui (12.0f));
                g.drawText ("Sample rate", rateLabel, Justification::centredLeft);
                g.setFont (theme::ui (11.5f));
                g.drawFittedText ("A new dated folder in \"Bounces\" next to your session. Stems are named after their tracks and are all equally long, so they line up anywhere.",
                                  noteArea, Justification::topLeft, 2, 1.0f);
            }

            void resized() override
            {
                auto r = getLocalBounds().reduced (16);
                cards.clear();
                auto card = [&] (const char* title, int inner)
                {
                    auto a = r.removeFromTop (inner + 42);
                    r.removeFromTop (10);
                    cards.push_back ({ title, a });
                    return a.reduced (14, 0).withTrimmedTop (30).withTrimmedBottom (12);
                };
                name.setBounds (card ("FILE NAME", 28));

                auto a = card ("WHAT", 4 * 26);
                for (auto* b : { &mix, &stemsMixed, &stemsDry, &busStems }) b->setBounds (a.removeFromTop (26));

                a = card ("FILE TYPES  (tick as many as you want)", 3 * 30 + 34);
                auto row = a.removeFromTop (30);
                wav.setBounds (row.removeFromLeft (190));
                wavDepth.setBounds (row.removeFromLeft (150).reduced (0, 2));
                row = a.removeFromTop (30);
                mp3.setBounds (row.removeFromLeft (190));
                mp3Rate.setBounds (row.removeFromLeft (150).reduced (0, 2));
                m4a.setBounds (a.removeFromTop (30));
                a.removeFromTop (6);
                rateLabel = a.removeFromLeft (190).withTrimmedLeft (4);
                rate.setBounds (a.removeFromLeft (250).withHeight (26));

                a = card ("OPTIONS", 3 * 26);
                partOnly.setBounds (a.removeFromTop (26));
                ringOut.setBounds (a.removeFromTop (26).withTrimmedLeft (24));
                reveal.setBounds (a.removeFromTop (26));

                auto bottom = r.removeFromBottom (34);
                go.setBounds (bottom.removeFromRight (130));
                status.setBounds (bottom.withTrimmedRight (10));
                noteArea = r.withTrimmedLeft (4).withHeight (32);
            }

            SessionController& session;
            PropertiesFile& settings;
            std::function<void (const String&)> showMessage;
            std::vector<std::pair<String, Rectangle<int>>> cards;
            Rectangle<int> rateLabel, noteArea;
            TextEditor name;
            bool edited = false;
            ToggleButton mix, stemsMixed, stemsDry, busStems, partOnly, ringOut, reveal, wav, mp3, m4a;
            ComboBox wavDepth, mp3Rate, rate;
            te::TimeRange selection;
            Label status;
            TextButton go { "Bounce" };
        };
    }

    std::unique_ptr<Component> makeBouncePanel (SessionController& s, PropertiesFile& settings, std::function<void (const String&)> showMessage)
    {
        return std::make_unique<BouncePanel> (s, settings, std::move (showMessage));
    }
}
