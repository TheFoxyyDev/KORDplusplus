#include "MasterMeters.h"
#include "MasterGuard.h"

namespace mixchive
{
    using namespace juce;

    namespace
    {
        Colour lufsColour (float lufs, float target)
        {
            if (lufs <= -60.0f) return theme::dim;
            if (lufs > target + 3.0f) return theme::warn;
            return theme::good;
        }

        // Short-term loudness over the last minute, with the platform's target as a line.
        class LoudnessGraph : public Component
        {
        public:
            void setData (const float* v, int n, float targetLufs, const String& targetName)
            {
                values.assign (v, v + n);
                target = targetLufs;
                name = targetName;
                repaint();
            }

            void paint (Graphics& g) override
            {
                auto r = getLocalBounds().toFloat();
                g.setColour (theme::bg);
                g.fillRoundedRectangle (r, 6.0f);
                g.setColour (theme::line);
                g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.0f);

                auto plot = r.reduced (8.0f, 8.0f).withTrimmedLeft (26.0f);
                auto yOf = [&] (float lufs) { return jmap (jlimit (-36.0f, 0.0f, lufs), -36.0f, 0.0f, plot.getBottom(), plot.getY()); };

                g.setFont (theme::mono (10.0f));
                for (float db = -30.0f; db <= 0.0f; db += 6.0f)
                {
                    auto y = yOf (db);
                    g.setColour (theme::line.withAlpha (0.6f));
                    g.drawHorizontalLine ((int) y, plot.getX(), plot.getRight());
                    g.setColour (theme::dim);
                    g.drawText (String ((int) db), Rectangle<float> (r.getX() + 2.0f, y - 6.0f, 26.0f, 12.0f), Justification::centredLeft);
                }

                auto ty = yOf (target);
                g.setColour (theme::accent.withAlpha (0.8f));
                g.drawDashedLine ({ plot.getX(), ty, plot.getRight(), ty }, std::array<float, 2> { 4.0f, 4.0f }.data(), 2, 1.2f);
                g.setFont (theme::ui (10.5f, true));
                g.drawText (name + " " + String ((int) target), plot.withHeight (14.0f).withY (ty - 15.0f), Justification::centredRight);

                if (values.size() > 1)
                {
                    Path p;
                    auto dx = plot.getWidth() / (float) (Meter::historySize - 1);
                    auto x0 = plot.getRight() - dx * (float) (values.size() - 1);
                    bool started = false;
                    for (size_t i = 0; i < values.size(); ++i)
                    {
                        if (values[i] <= -60.0f) { started = false; continue; }
                        auto pt = Point<float> (x0 + dx * (float) i, yOf (values[i]));
                        if (! started) { p.startNewSubPath (pt); started = true; }
                        else p.lineTo (pt);
                    }
                    g.setColour (theme::good);
                    g.strokePath (p, PathStrokeType (1.6f, PathStrokeType::curved, PathStrokeType::rounded));
                }
                else
                {
                    g.setColour (theme::dim);
                    g.setFont (theme::ui (12.0f));
                    g.drawText ("Press play: loudness over the last minute shows here.", plot, Justification::centred);
                }
            }

        private:
            using Meter = loudness::Meter;
            std::vector<float> values;
            float target = -14.0f;
            String name;
        };

        class Readout : public Component
        {
        public:
            Readout (const String& t, bool large = false) : title (t), big (large) {}
            void set (const String& v, Colour c, const String& unitText = "LUFS")
            {
                if (v == value && c == colour && unit == unitText) return;
                value = v; colour = c; unit = unitText;
                repaint();
            }
            void paint (Graphics& g) override
            {
                auto r = getLocalBounds();
                g.setColour (theme::dim);
                g.setFont (theme::ui (10.5f, true));
                g.drawText (title.toUpperCase(), r.removeFromTop (14), Justification::centredLeft);
                g.setColour (colour);
                g.setFont (theme::mono (big ? 34.0f : 22.0f));
                auto valueArea = r.removeFromTop (big ? 40 : 28);
                g.drawText (value, valueArea, Justification::centredLeft);
                g.setColour (theme::dim);
                g.setFont (theme::ui (11.0f));
                g.drawText (unit, r, Justification::topLeft);
            }
        private:
            String title, value, unit;
            Colour colour = theme::text;
            bool big;
        };

        class Section : public Component
        {
        public:
            explicit Section (const String& t) : title (t) {}
            void paint (Graphics& g) override
            {
                auto r = getLocalBounds().toFloat().reduced (0.5f);
                g.setColour (theme::panel);
                g.fillRoundedRectangle (r, 8.0f);
                g.setColour (theme::line);
                g.drawRoundedRectangle (r, 8.0f, 1.0f);
                g.setColour (theme::dim);
                g.setFont (theme::ui (11.0f, true));
                g.drawText (title.toUpperCase(), getLocalBounds().reduced (14, 10).removeFromTop (14), Justification::centredLeft);
            }
            Rectangle<int> content() const   { return getLocalBounds().reduced (14, 10).withTrimmedTop (22); }
        private:
            String title;
        };
    }

    //==========================================================================
    struct MasterMeters::Impl : public Component, private Timer
    {
        explicit Impl (AppContext& c) : ctx (c)
        {
            for (auto* s : { &loudnessSection, &limiterSection, &referenceSection, &exportSection })
                addAndMakeVisible (s);

            for (auto* rd : { &shortTerm, &momentary, &integrated, &truePeak, &clips })
                loudnessSection.addAndMakeVisible (rd);
            loudnessSection.addAndMakeVisible (graph);
            loudnessSection.addAndMakeVisible (resetButton);
            resetButton.setTooltip ("Start measuring again (integrated loudness, true peak and clips)");
            resetButton.onClick = [this] { if (auto* g = guard()) g->resetMeters(); };

            // Safety limiter
            limiterToggle.setButtonText ("Safety limiter");
            limiterToggle.setTooltip ("A true-peak brickwall limiter after the master fader: nothing you hear or bounce can clip.");
            limiterToggle.onClick = [this]
            {
                if (auto* g = guard())
                {
                    ctx.session.beginAction (limiterToggle.getToggleState() ? "Safety limiter on" : "Safety limiter off");
                    g->limiterOn = limiterToggle.getToggleState();
                }
            };
            for (auto db : { -0.1f, -0.3f, -0.5f, -1.0f, -2.0f })
                ceiling.addItem ("Ceiling " + String (db, 1) + " dBTP", roundToInt (-db * 10.0f) + 1);
            ceiling.onChange = [this]
            {
                if (auto* g = guard())
                    g->ceilingDb = -(float) (ceiling.getSelectedId() - 1) / 10.0f;
            };
            limiterInfo.setFont (theme::ui (12.0f));
            limiterInfo.setColour (Label::textColourId, theme::dim);
            limiterInfo.setJustificationType (Justification::topLeft);
            for (auto* comp : std::initializer_list<Component*> { &limiterToggle, &ceiling, &limiterInfo })
                limiterSection.addAndMakeVisible (comp);

            // Reference A/B
            loadReference.setButtonText ("Load reference...");
            loadReference.setTooltip ("A finished song you like the sound of. Compare your mix against it at the same loudness.");
            loadReference.onClick = [this] { chooseReference(); };
            mixButton.setButtonText ("MIX");
            refButton.setButtonText ("REFERENCE");
            for (auto* b : { &mixButton, &refButton })
            {
                b->setClickingTogglesState (false);
                b->setColour (TextButton::buttonOnColourId, theme::accent);
            }
            mixButton.setConnectedEdges (Button::ConnectedOnRight);
            refButton.setConnectedEdges (Button::ConnectedOnLeft);
            mixButton.onClick = [this] { listen (false); };
            refButton.onClick = [this] { listen (true); };
            matchLoudness.setButtonText ("Match loudness");
            matchLoudness.setTooltip ("Play the reference at your mix's loudness, so you compare the sound, not the volume");
            matchLoudness.onClick = [this] { if (auto* g = guard()) g->matchReferenceLoudness = matchLoudness.getToggleState(); };
            removeReference.setButtonText ("Remove");
            removeReference.onClick = [this]
            {
                if (auto* g = guard())
                {
                    listen (false);
                    g->setReference ({});
                    g->referencePath = String();
                }
            };
            referenceInfo.setFont (theme::ui (12.0f));
            referenceInfo.setColour (Label::textColourId, theme::dim);
            referenceInfo.setJustificationType (Justification::topLeft);
            for (auto* comp : std::initializer_list<Component*> { &loadReference, &mixButton, &refButton, &matchLoudness, &removeReference, &referenceInfo })
                referenceSection.addAndMakeVisible (comp);

            // Export
            for (int i = 0; i < (int) loudness::platforms().size(); ++i)
            {
                auto& p = loudness::platforms()[(size_t) i];
                platform.addItem (String (p.name) + "  (" + String ((int) p.targetLufs) + " LUFS, " + String (p.maxTruePeakDb, 0) + " dBTP)", i + 1);
            }
            platform.setSelectedId (1, dontSendNotification);
            platform.onChange = [this] { report.setText ({}, dontSendNotification); };
            exportButton.setButtonText ("Export master");
            exportButton.setTooltip ("Bounce the mix (24-bit WAV) and check it against the platform: loudness, true peak, clips");
            exportButton.onClick = [this] { exportFor (loudness::platforms()[(size_t) jmax (0, platform.getSelectedId() - 1)]); };
            checkButton.setButtonText ("Check a file...");
            checkButton.setTooltip ("Measure any finished master (yours or someone else's)");
            checkButton.onClick = [this] { checkFile(); };
            report.setFont (theme::ui (12.5f));
            report.setJustificationType (Justification::topLeft);
            for (auto* comp : std::initializer_list<Component*> { &platform, &exportButton, &checkButton, &report })
                exportSection.addAndMakeVisible (comp);

            if (auto* g = guard())
            {
                limiterToggle.setToggleState (g->limiterOn.get(), dontSendNotification);
                ceiling.setSelectedId (roundToInt (-g->ceilingDb.get() * 10.0f) + 1, dontSendNotification);
                matchLoudness.setToggleState (g->matchReferenceLoudness.get(), dontSendNotification);
                if (g->getReference() == nullptr && g->referencePath.get().isNotEmpty())
                    startLoading (File (g->referencePath.get()));
            }
            startTimerHz (15);
            timerCallback();
        }

        ~Impl() override
        {
            listen (false);   // never leave you listening to the reference on another page
        }

        MasterGuardPlugin* guard()   { return ctx.session.masterGuard(); }

        const loudness::Platform& currentPlatform() const
        {
            return loudness::platforms()[(size_t) jlimit (0, (int) loudness::platforms().size() - 1, platform.getSelectedId() - 1)];
        }

        void listen (bool toReference)
        {
            if (auto* g = guard())
            {
                if (toReference && g->getReference() == nullptr)
                {
                    ctx.showMessage ("Load a reference song first.");
                    toReference = false;
                }
                g->setListeningToReference (toReference);
            }
            mixButton.setToggleState (! toReference, dontSendNotification);
            refButton.setToggleState (toReference, dontSendNotification);
        }

        void chooseReference()
        {
            chooser = std::make_unique<FileChooser> ("Choose a reference song", File::getSpecialLocation (File::userMusicDirectory),
                                                     "*.wav;*.aif;*.aiff;*.mp3;*.m4a;*.flac");
            chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [this] (const FileChooser& fc)
            {
                if (fc.getResult().existsAsFile())
                    startLoading (fc.getResult());
            });
        }

        void startLoading (const File& file)
        {
            referenceInfo.setText ("Loading " + file.getFileName() + "...", dontSendNotification);
            auto rate = ctx.session.sampleRate();
            Thread::launch ([safe = Component::SafePointer<Impl> (this), file, rate]
            {
                String error;
                auto ref = mixchive::loadReference (file, rate, error);
                MessageManager::callAsync ([safe, ref, error, file]
                {
                    if (safe == nullptr) return;
                    if (ref == nullptr)
                    {
                        safe->referenceInfo.setText (error, dontSendNotification);
                        return;
                    }
                    if (auto* g = safe->guard())
                    {
                        g->setReference (ref);
                        g->referencePath = file.getFullPathName();
                    }
                });
            });
        }

        void exportFor (const loudness::Platform& p)
        {
            listen (false);
            report.setText ("Bouncing the master...", dontSendNotification);
            report.repaint();
            SessionController::BounceOptions o;
            o.mix = true;
            o.format = SessionController::BounceOptions::Format::wav24;
            auto result = ctx.session.bounce (o, [this] (const String& m) { report.setText (m, dontSendNotification); });
            if (result.files.isEmpty())
            {
                report.setText (result.problems.joinIntoString ("\n"), dontSendNotification);
                report.setColour (Label::textColourId, theme::bad);
                return;
            }

            File file (result.files[0]);
            auto named = file.getSiblingFile (file.getFileNameWithoutExtension() + " (" + String (p.name) + ")" + file.getFileExtension());
            if (file.moveFileTo (named)) file = named;
            showReport (p, loudness::analyseFile (file), file);
        }

        void checkFile()
        {
            chooser = std::make_unique<FileChooser> ("Check a master", File::getSpecialLocation (File::userMusicDirectory),
                                                     "*.wav;*.aif;*.aiff;*.mp3;*.m4a;*.flac");
            chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [this] (const FileChooser& fc)
            {
                if (fc.getResult().existsAsFile())
                    showReport (currentPlatform(), loudness::analyseFile (fc.getResult()), {});
            });
        }

        void showReport (const loudness::Platform& p, const loudness::FileReport& r, const File& exported)
        {
            String text;
            if (r.ok)
                text << "Integrated " << loudness::format (r.integratedLufs) << " LUFS   True peak " << String (r.truePeakDb, 1)
                     << " dBTP   Loudest 3 s " << loudness::format (r.maxShortTermLufs) << " LUFS\n";
            text << loudness::adviceFor (p, r);
            if (exported.existsAsFile())
            {
                text << "\nSaved: " << exported.getFileName();
                exported.revealToUser();
            }
            report.setText (text, dontSendNotification);
            auto bad = ! r.ok || r.truePeakDb > p.maxTruePeakDb || r.clips > 0;
            report.setColour (Label::textColourId, bad ? theme::warn : theme::text);
            ctx.showMessage (r.ok ? "Master: " + loudness::format (r.integratedLufs) + " LUFS, " + String (r.truePeakDb, 1) + " dBTP" : r.error);
        }

        void timerCallback() override
        {
            auto* g = guard();
            if (g == nullptr) return;
            auto& m = g->meter();
            auto& p = currentPlatform();

            auto st = m.shortTerm(), mo = m.momentary(), in = m.integrated(), tp = m.truePeakDb();
            shortTerm.set (loudness::format (st), lufsColour (st, p.targetLufs));
            momentary.set (loudness::format (mo), lufsColour (mo, p.targetLufs));
            integrated.set (loudness::format (in), lufsColour (in, p.targetLufs), "LUFS   target " + String ((int) p.targetLufs));
            truePeak.set (tp <= -99.0f ? String ("-inf") : String (tp, 1), tp > p.maxTruePeakDb ? theme::bad : tp > p.maxTruePeakDb - 1.0f ? theme::warn : theme::good, "dBTP max");
            auto c = m.clipCount();
            clips.set (String (c), c > 0 ? theme::bad : theme::good, c == 0 ? "clips" : c == 1 ? "clip!" : "clips!");

            float hist[loudness::Meter::historySize];
            auto n = m.getHistory (hist, loudness::Meter::historySize);
            graph.setData (hist, n, p.targetLufs, p.name);

            auto gr = g->limiterReductionDb();
            limiterToggle.setToggleState (g->limiterOn.get(), dontSendNotification);
            if (! g->limiterOn.get())
                limiterInfo.setText (c > 0 ? "Off. Your master has clipped " + String (c) + " time" + (c == 1 ? "" : "s")
                                             + ": switch this on, or pull the master fader down."
                                           : "Off. Switch it on before you export: it stops any peak above the ceiling.",
                                     dontSendNotification);
            else
                limiterInfo.setText ("Gain reduction " + String (gr, 1) + " dB. Caught " + String (g->oversCaught()) + " over"
                                     + (g->oversCaught() == 1 ? "" : "s") + " so far. It's a safety net: if it works hard all the time, "
                                     "turn the master down a little.", dontSendNotification);
            limiterInfo.setColour (Label::textColourId, ! g->limiterOn.get() && c > 0 ? theme::bad : theme::dim);

            auto ref = g->getReference();
            if (ref != nullptr)
            {
                auto refLufs = ref->report.integratedLufs;
                float gain = 0.0f;
                if (g->matchReferenceLoudness.get() && in > -60.0f && refLufs > -60.0f)
                    gain = in - refLufs;
                g->setReferenceGainDb (gain);
                referenceInfo.setText (ref->file.getFileNameWithoutExtension() + "\n" + loudness::format (refLufs) + " LUFS, "
                                       + String (ref->report.truePeakDb, 1) + " dBTP"
                                       + (std::abs (gain) > 0.05f ? ", played " + String (gain, 1) + " dB to match your mix" :
                                          g->matchReferenceLoudness.get() && in <= -60.0f ? ". Play your mix for a few seconds to match levels." : String()),
                                       dontSendNotification);
            }
            else if (! referenceInfo.getText().startsWith ("Loading") && ! referenceInfo.getText().startsWith ("Couldn't"))
            {
                referenceInfo.setText ("No reference loaded.", dontSendNotification);
            }
            refButton.setEnabled (ref != nullptr);
            removeReference.setVisible (ref != nullptr);
            matchLoudness.setVisible (ref != nullptr);
        }

        void paint (Graphics& g) override { g.fillAll (theme::bg); }

        void resized() override
        {
            auto r = getLocalBounds();
            auto topH = jmin (300, r.getHeight() / 2);
            loudnessSection.setBounds (r.removeFromTop (topH));
            r.removeFromTop (10);

            {
                auto c = loudnessSection.content();
                auto readouts = c.removeFromTop (74);
                shortTerm.setBounds (readouts.removeFromLeft (150));
                auto w = readouts.getWidth() / 4;
                for (auto* rd : { &momentary, &integrated, &truePeak })
                    rd->setBounds (readouts.removeFromLeft (w));
                resetButton.setBounds (readouts.removeFromRight (64).removeFromTop (26).withY (readouts.getY() + 16));
                clips.setBounds (readouts);
                c.removeFromTop (6);
                graph.setBounds (c);
            }

            auto rowH = jmax (150, (r.getHeight() - 20) / 3);
            auto lower = r;
            auto left = lower.removeFromLeft (lower.getWidth() / 2 - 5);
            lower.removeFromLeft (10);
            limiterSection.setBounds (left.removeFromTop (jmin (rowH, left.getHeight() / 2 - 5)));
            left.removeFromTop (10);
            referenceSection.setBounds (left);
            exportSection.setBounds (lower);

            {
                auto c = limiterSection.content();
                auto row = c.removeFromTop (28);
                limiterToggle.setBounds (row.removeFromLeft (150));
                ceiling.setBounds (row.removeFromRight (jmin (180, row.getWidth())));
                c.removeFromTop (6);
                limiterInfo.setBounds (c);
            }
            {
                auto c = referenceSection.content();
                auto row = c.removeFromTop (28);
                loadReference.setBounds (row.removeFromLeft (140));
                row.removeFromLeft (8);
                removeReference.setBounds (row.removeFromRight (70));
                c.removeFromTop (8);
                auto ab = c.removeFromTop (34);
                mixButton.setBounds (ab.removeFromLeft (90));
                refButton.setBounds (ab.removeFromLeft (120));
                ab.removeFromLeft (12);
                matchLoudness.setBounds (ab);
                c.removeFromTop (6);
                referenceInfo.setBounds (c);
            }
            {
                auto c = exportSection.content();
                platform.setBounds (c.removeFromTop (28));
                c.removeFromTop (8);
                auto row = c.removeFromTop (30);
                exportButton.setBounds (row.removeFromLeft (150));
                row.removeFromLeft (8);
                checkButton.setBounds (row.removeFromLeft (130));
                c.removeFromTop (8);
                report.setBounds (c);
            }
        }

        AppContext& ctx;
        Section loudnessSection { "Loudness" }, limiterSection { "Clip guard" }, referenceSection { "Reference A/B" }, exportSection { "Export for streaming" };
        Readout shortTerm { "Short-term (3 s)", true }, momentary { "Momentary" }, integrated { "Integrated" }, truePeak { "True peak" }, clips { "Clips" };
        LoudnessGraph graph;
        TextButton resetButton { "Reset" }, loadReference, mixButton, refButton, removeReference, exportButton, checkButton;
        ToggleButton limiterToggle, matchLoudness;
        ComboBox ceiling, platform;
        Label limiterInfo, referenceInfo, report;
        std::unique_ptr<FileChooser> chooser;
    };

    MasterMeters::MasterMeters (AppContext& c) : impl (std::make_unique<Impl> (c))
    {
        addAndMakeVisible (*impl);
    }

    MasterMeters::~MasterMeters() = default;
    void MasterMeters::resized()   { impl->setBounds (getLocalBounds()); }
}
