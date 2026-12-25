// Mixchive Pitch: a Melodyne / FL Newtone-style manual pitch editor for one clip.
// Notes are blobs on a piano roll; the rows of the song's key are highlighted ("ghost notes").
// Drag notes to new pitches, and use the note panel on the right for Pitch, Centre,
// Variation and Volume. Edits are rendered offline (PitchEngine) into a new file that
// the clip then plays; the original recording is never changed.

#include "FitWindow.h"
#include "PitchEditor.h"
#include "PitchEngine.h"

namespace mixchive
{
    using namespace juce;

    static const Identifier pitchTreeId ("MIXCHIVE_PITCH"), noteId ("NOTE");

    namespace
    {
        bool inScale (int midi, int root, bool minor)
        {
            static const int majorSteps[] = { 0, 2, 4, 5, 7, 9, 11 }, minorSteps[] = { 0, 2, 3, 5, 7, 8, 10 };
            auto pc = ((midi - root) % 12 + 12) % 12;
            for (auto s : minor ? minorSteps : majorSteps)
                if (s == pc) return true;
            return false;
        }

        bool isBlackKey (int midi)
        {
            auto pc = ((midi % 12) + 12) % 12;
            return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
        }

        //======================================================================
        class PitchEditorComponent : public Component, private Timer
        {
        public:
            PitchEditorComponent (AppContext& c, te::Clip& clipToEdit) : ctx (c), clip (&clipToEdit)
            {
                auto* wave = dynamic_cast<te::WaveAudioClip*> (clip.get());
                auto saved = clip->state.getChildWithName (pitchTreeId);
                source = saved.isValid() ? File (saved["source"].toString()) : wave->getOriginalFile();

                // Key of the song: the highlighted ghost rows and the "snap to key" scale
                static const char* names[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
                for (int i = 0; i < 12; ++i) keyRoot.addItem (names[i], i + 1);
                scale.addItem ("Major", 1);
                scale.addItem ("Minor", 2);
                scale.addItem ("Chromatic", 3);
                keyRoot.setSelectedId (jmax (0, ctx.session.getKeyRoot()) + 1, dontSendNotification);
                scale.setSelectedId (ctx.session.getKeyRoot() < 0 ? 3 : (ctx.session.isMinorKey() ? 2 : 1), dontSendNotification);
                keyRoot.setTooltip ("Key of the song (also used by the rest of KORD)");
                scale.setTooltip ("Scale: its notes are highlighted, and notes snap to it");
                keyRoot.onChange = scale.onChange = [this]
                {
                    if (scale.getSelectedId() == 3) ctx.session.setKey (-1, false);
                    else ctx.session.setKey (keyRoot.getSelectedId() - 1, scale.getSelectedId() == 2);
                    repaint();
                };

                snapMode.addItem ("Snap to scale", 1);
                snapMode.addItem ("Snap to semitones", 2);
                snapMode.addItem ("Free", 3);
                snapMode.setSelectedId (1, dontSendNotification);
                snapMode.setTooltip ("Where dragged notes land. Hold Option while dragging for free movement.");

                correctAll.setTooltip ("Centre 100% and Variation 30% on every note: a natural, in-tune starting point");
                correctAll.onClick = [this]
                {
                    ctx.session.beginAction ("Correct all notes");
                    for (auto& n : notes) { n.centre = 1.0f; n.variation = 0.3f; }
                    changed();
                };
                resetAll.onClick = [this]
                {
                    ctx.session.beginAction ("Reset pitch edits");
                    for (auto& n : notes) n = resetNote (n);
                    changed();
                };
                playButton.onClick = [this] { ctx.session.togglePlay(); };
                zoomIn.onClick  = [this] { zoomTime (0.6, 0.5); };
                zoomOut.onClick = [this] { zoomTime (1.0 / 0.6, 0.5); };
                fitButton.onClick = [this] { fitView(); };
                zoomIn.setTooltip ("Zoom in (Cmd+scroll). Option+scroll zooms the pitch range.");
                zoomOut.setTooltip ("Zoom out (Cmd+scroll)");

                // Note panel (FL "advanced"): applies to the selected notes, or all notes if none are selected
                auto setup = [this] (Slider& s, Label& l, const String& name, double lo, double hi, double step, const String& suffix, const String& tip)
                {
                    l.setText (name, dontSendNotification);
                    l.setFont (theme::ui (12.0f, true));
                    s.setSliderStyle (Slider::LinearHorizontal);
                    s.setTextBoxStyle (Slider::TextBoxRight, false, 64, 20);
                    theme::dragOnly (s);
                    s.setRange (lo, hi, step);
                    s.setTextValueSuffix (suffix);
                    s.setTooltip (tip);
                    s.setDoubleClickReturnValue (true, 0.0);
                    s.onDragStart = [this, &s]
                    {
                        ctx.session.beginAction ("Edit notes");
                        panelStartValue = s.getValue();
                        panelStart = notes;
                    };
                    addAndMakeVisible (l);
                    addAndMakeVisible (s);
                };
                setup (pitchSlider, pitchLabel, "Pitch", -12.0, 12.0, 0.01, " st", "Move the notes up or down (relative)");
                setup (centreSlider, centreLabel, "Centre", 0.0, 100.0, 1.0, "%", "Pull each note's average onto the exact pitch");
                setup (variationSlider, variationLabel, "Variation", -100.0, 100.0, 1.0, "%", "Positive: flatten drift and vibrato. Negative: exaggerate them.");
                setup (glideSlider, glideLabel, "Glide", 0.0, 100.0, 1.0, "%", "Slide in from the previous note (up to 150 ms). Needs the notes to touch.");
                setup (volumeSlider, volumeLabel, "Volume", -24.0, 12.0, 0.1, " dB", "Note volume");

                pitchSlider.onValueChange = [this]
                {
                    auto delta = (float) (pitchSlider.getValue() - panelStartValue);
                    applyToTargets ([&] (pitch::Note& n, const pitch::Note& before) { n.shift = before.shift + delta; });
                };
                centreSlider.onValueChange = [this]
                { applyToTargets ([&] (pitch::Note& n, const pitch::Note&) { n.centre = (float) centreSlider.getValue() / 100.0f; }); };
                glideSlider.onValueChange = [this]
                { applyToTargets ([&] (pitch::Note& n, const pitch::Note&) { n.glide = (float) glideSlider.getValue() / 100.0f; }); };
                variationSlider.onValueChange = [this]
                { applyToTargets ([&] (pitch::Note& n, const pitch::Note&) { n.variation = (float) variationSlider.getValue() / 100.0f; }); };
                volumeSlider.onValueChange = [this]
                { applyToTargets ([&] (pitch::Note& n, const pitch::Note&) { n.gainDb = (float) volumeSlider.getValue(); }); };

                resetNotes.onClick = [this]
                {
                    ctx.session.beginAction ("Reset notes");
                    panelStart = notes;
                    applyToTargets ([] (pitch::Note& n, const pitch::Note&) { n = resetNote (n); });
                    refreshPanel();
                };
                snapNotes.onClick = [this]
                {
                    ctx.session.beginAction ("Snap notes");
                    panelStart = notes;
                    applyToTargets ([this] (pitch::Note& n, const pitch::Note&) { n.shift = snapTarget (n.pitch + n.shift, false) - n.pitch; n.centre = 1.0f; });
                    refreshPanel();
                };

                for (auto* comp : std::initializer_list<Component*> { &keyRoot, &scale, &snapMode, &correctAll, &resetAll, &playButton,
                                                                     &zoomOut, &zoomIn, &fitButton, &status, &panelTitle, &resetNotes, &snapNotes })
                    addAndMakeVisible (comp);
                status.setColour (Label::textColourId, theme::dim);
                panelTitle.setFont (theme::ui (13.0f, true));
                setWantsKeyboardFocus (true);
                setSize (1240, 700);
                refreshPanel();
                startAnalysis();
                startTimerHz (20);
            }

            ~PitchEditorComponent() override
            {
                stopTimer();
                alive->store (false);
            }

            static pitch::Note resetNote (pitch::Note n)   { n.shift = 0; n.centre = 0; n.variation = 0; n.gainDb = 0; n.glide = 0; return n; }

            //== Analysis ======================================================
            void startAnalysis()
            {
                status.setText ("Analysing " + source.getFileName() + "...", dontSendNotification);
                auto a = alive;
                auto file = source;
                Thread::launch ([this, a, file]
                {
                    AudioFormatManager fm;
                    fm.registerBasicFormats();
                    std::unique_ptr<AudioFormatReader> reader (fm.createReaderFor (file));
                    if (reader == nullptr) return;

                    auto buffer = std::make_shared<AudioBuffer<float>> ((int) jmin (2u, reader->numChannels), (int) reader->lengthInSamples);
                    reader->read (buffer.get(), 0, buffer->getNumSamples(), 0, true, buffer->getNumChannels() > 1);
                    auto analysis = std::make_shared<pitch::Analysis> (pitch::analyse (*buffer, reader->sampleRate));
                    auto found = pitch::segment (*analysis);

                    MessageManager::callAsync ([this, a, buffer, analysis, found]
                    {
                        if (! a->load()) return;
                        audio = buffer;
                        an = analysis;
                        notes = found;
                        loadSavedEdits();
                        fitView();
                        status.setText (String ((int) notes.size()) + " notes. Drag notes, or use the panel on the right. Option-click splits a note, "
                                        "S splits at the playhead, M merges the selected notes. Cmd+scroll zooms.", dontSendNotification);
                        repaint();
                    });
                });
            }

            void loadSavedEdits()
            {
                auto saved = clip->state.getChildWithName (pitchTreeId);
                if (! saved.isValid()) return;

                std::vector<pitch::Note> restored;
                for (auto child : saved)
                {
                    pitch::Note n;
                    n.startFrame = child["s"]; n.endFrame = child["e"]; n.pitch = child["p"];
                    n.shift = child["shift"]; n.centre = child["centre"]; n.variation = child["variation"]; n.gainDb = child["gain"]; n.glide = child["glide"];
                    restored.push_back (n);
                }
                if (! restored.empty())
                    notes = restored;
            }

            //== Editing =======================================================
            std::vector<int> targets() const
            {
                if (! selected.empty()) return selected;
                std::vector<int> all;
                for (size_t i = 0; i < notes.size(); ++i) all.push_back ((int) i);
                return all;
            }

            template <typename Fn> void applyToTargets (Fn fn)
            {
                if (panelStart.size() != notes.size()) panelStart = notes;
                for (auto i : targets())
                    fn (notes[(size_t) i], panelStart[(size_t) i]);
                changed();
            }

            void refreshPanel()
            {
                auto t = targets();
                panelTitle.setText (selected.empty() ? "All notes (" + String ((int) notes.size()) + ")"
                                                     : String ((int) selected.size()) + " note" + (selected.size() == 1 ? "" : "s") + " selected",
                                    dontSendNotification);
                if (t.empty()) return;
                auto& n = notes[(size_t) t.front()];
                pitchSlider.setValue (n.shift, dontSendNotification);
                centreSlider.setValue (n.centre * 100.0, dontSendNotification);
                variationSlider.setValue (n.variation * 100.0, dontSendNotification);
                volumeSlider.setValue (n.gainDb, dontSendNotification);
                glideSlider.setValue (n.glide * 100.0, dontSendNotification);
                panelStart = notes;
            }

            float snapTarget (float wanted, bool free) const
            {
                auto mode = snapMode.getSelectedId();
                if (free || mode == 3) return wanted;

                auto nearest = (int) std::round (wanted);
                auto root = ctx.session.getKeyRoot();
                if (mode == 1 && root >= 0)
                {
                    auto minor = ctx.session.isMinorKey();
                    for (int d = 0; d < 7; ++d)
                    {
                        if (inScale (nearest + d, root, minor) && std::abs ((nearest + d) - wanted) <= 1.0f) return (float) (nearest + d);
                        if (inScale (nearest - d, root, minor) && std::abs ((nearest - d) - wanted) <= 1.0f) return (float) (nearest - d);
                    }
                }
                return (float) nearest;
            }

            int stepFrom (float pitchNow, int direction) const
            {
                auto start = (int) std::round (pitchNow) + direction;
                if (snapMode.getSelectedId() == 1 && ctx.session.getKeyRoot() >= 0)
                    while (! inScale (start, ctx.session.getKeyRoot(), ctx.session.isMinorKey()))
                        start += direction;
                return start;
            }

            void changed()
            {
                renderPending = true;
                renderDueMs = Time::getMillisecondCounter() + 300;
                repaint();
            }

            //== Rendering =====================================================
            void timerCallback() override
            {
                if (renderPending && ! rendering && Time::getMillisecondCounter() >= renderDueMs && audio != nullptr)
                    render();

                auto ph = playheadX();
                if (ph != lastPlayheadX) { repaint (rollArea().getUnion (waveArea())); lastPlayheadX = ph; }
            }

            void render()
            {
                renderPending = false;
                rendering = true;
                status.setText ("Rendering...", dontSendNotification);

                auto a = alive;
                auto buffer = audio;
                auto analysis = an;
                auto edits = notes;
                auto folder = ctx.session.audioFilesFolder();
                folder.createDirectory();
                auto dest = folder.getNonexistentChildFile (source.getFileNameWithoutExtension() + "_tuned", ".wav");
                auto untouched = std::none_of (edits.begin(), edits.end(), [] (const pitch::Note& n) { return n.isEdited(); });

                Thread::launch ([this, a, buffer, analysis, edits, dest, untouched]
                {
                    bool ok = true;
                    std::shared_ptr<AudioBuffer<float>> result;
                    if (! untouched)
                    {
                        result = std::make_shared<AudioBuffer<float>> (pitch::render (*buffer, *analysis, pitch::targetCurve (*analysis, edits)));
                        pitch::applyNoteGains (*result, *analysis, edits);

                        WavAudioFormat wav;
                        auto temp = dest.getSiblingFile (dest.getFileNameWithoutExtension() + ".writing");
                        {
                            std::unique_ptr<OutputStream> os (temp.createOutputStream().release());
                            std::unique_ptr<AudioFormatWriter> w (os != nullptr ? wav.createWriterFor (os.get(), analysis->sampleRate,
                                                                  (unsigned int) result->getNumChannels(), 24, {}, 0) : nullptr);
                            ok = w != nullptr;
                            if (ok) { os.release(); ok = w->writeFromAudioSampleBuffer (*result, 0, result->getNumSamples()); }
                        }   // writer closed and file complete here
                        ok = ok && temp.moveFileTo (dest);   // appears under its real name only once finished
                    }

                    MessageManager::callAsync ([this, a, dest, ok, untouched, edits, result]
                    {
                        if (! a->load()) return;
                        rendering = false;
                        if (! ok) { status.setText ("Couldn't write the tuned audio.", dontSendNotification); return; }
                        rendered = untouched ? nullptr : result;
                        apply (untouched ? source : dest, edits);
                        status.setText (untouched ? "Back to the original recording." : "Tuned. Cmd+Z in the session undoes it.", dontSendNotification);
                        repaint (waveArea());
                    });
                });
            }

            void apply (const File& file, const std::vector<pitch::Note>& edits)
            {
                auto* wave = dynamic_cast<te::WaveAudioClip*> (clip.get());
                if (wave == nullptr) return;
                auto& um = clip->edit.getUndoManager();

                wave->getSourceFileReference().setToDirectFileReference (file, false);

                auto old = clip->state.getChildWithName (pitchTreeId);
                if (old.isValid()) clip->state.removeChild (old, &um);

                ValueTree tree (pitchTreeId);
                tree.setProperty ("source", source.getFullPathName(), nullptr);
                for (auto& n : edits)
                {
                    ValueTree v (noteId);
                    v.setProperty ("s", n.startFrame, nullptr); v.setProperty ("e", n.endFrame, nullptr);
                    v.setProperty ("p", n.pitch, nullptr); v.setProperty ("shift", n.shift, nullptr);
                    v.setProperty ("centre", n.centre, nullptr); v.setProperty ("variation", n.variation, nullptr);
                    v.setProperty ("gain", n.gainDb, nullptr);
                    v.setProperty ("glide", n.glide, nullptr);
                    tree.appendChild (v, nullptr);
                }
                clip->state.appendChild (tree, &um);
                ctx.session.notifyChanged();
            }

            //== View: zoom and scroll ===========================================
            static constexpr int keyboardW = 52, toolbarH = 44, waveH = 80, panelW = 250;

            Rectangle<int> rollArea() const   { return getLocalBounds().withTrimmedTop (toolbarH).withTrimmedRight (panelW).withTrimmedBottom (waveH); }
            Rectangle<int> waveArea() const   { return getLocalBounds().withTrimmedTop (toolbarH).withTrimmedRight (panelW).removeFromBottom (waveH).withTrimmedLeft (keyboardW); }
            Rectangle<int> panelArea() const  { return getLocalBounds().withTrimmedTop (toolbarH).removeFromRight (panelW); }
            Rectangle<int> lanes() const      { return rollArea().withTrimmedLeft (keyboardW); }

            Range<double> clipRange() const
            {
                auto pos = clip->getPosition();
                return { pos.getOffset().inSeconds(), pos.getOffset().inSeconds() + pos.getLength().inSeconds() };
            }

            void fitView()
            {
                viewTime = clipRange();
                float lo = 60, hi = 60;
                bool any = false;
                for (auto& n : notes)
                {
                    auto t = n.targetCentre();
                    lo = any ? jmin (lo, jmin (n.pitch, t)) : jmin (n.pitch, t);
                    hi = any ? jmax (hi, jmax (n.pitch, t)) : jmax (n.pitch, t);
                    any = true;
                }
                viewPitch = { std::floor (lo) - 5.0f, std::ceil (hi) + 5.0f };
                repaint();
            }

            void zoomTime (double factor, double anchorProportion)
            {
                auto anchor = viewTime.getStart() + viewTime.getLength() * anchorProportion;
                auto len = jlimit (0.2, jmax (0.5, clipRange().getLength() * 1.2), viewTime.getLength() * factor);
                viewTime = Range<double> (anchor - len * anchorProportion, anchor - len * anchorProportion + len);
                repaint();
            }

            void zoomPitch (float factor, float anchorMidi)
            {
                auto len = jlimit (6.0f, 72.0f, viewPitch.getLength() * factor);
                auto prop = (anchorMidi - viewPitch.getStart()) / viewPitch.getLength();
                viewPitch = Range<float> (anchorMidi - len * prop, anchorMidi - len * prop + len);
                repaint();
            }

            float yFor (float midi) const
            {
                auto c = rollArea();
                return (float) c.getBottom() - (midi - viewPitch.getStart()) / viewPitch.getLength() * (float) c.getHeight();
            }

            float midiForY (float y) const
            {
                auto c = rollArea();
                return viewPitch.getStart() + ((float) c.getBottom() - y) / (float) c.getHeight() * viewPitch.getLength();
            }

            float rowHeight() const   { return (float) rollArea().getHeight() / viewPitch.getLength(); }

            float xFor (double sourceSeconds) const
            {
                auto c = lanes();
                return (float) c.getX() + (float) ((sourceSeconds - viewTime.getStart()) / jmax (0.001, viewTime.getLength()) * c.getWidth());
            }

            double secondsForX (float x) const
            {
                auto c = lanes();
                return viewTime.getStart() + (x - (float) c.getX()) / (float) jmax (1, c.getWidth()) * viewTime.getLength();
            }

            Rectangle<float> blobFor (const pitch::Note& n) const
            {
                auto x1 = xFor (an->frameTime (n.startFrame)), x2 = xFor (an->frameTime (n.endFrame));
                // A louder note gets a slightly taller blob
                auto h = jmax (6.0f, rowHeight() * jlimit (0.45f, 1.0f, 0.8f + n.gainDb / 60.0f));
                return { x1, yFor (n.targetCentre()) - h * 0.5f, jmax (3.0f, x2 - x1), h };
            }

            int playheadX() const
            {
                auto pos = clip->getPosition();
                auto t = ctx.session.getEdit().getTransport().getPosition().inSeconds() - pos.getStart().inSeconds() + pos.getOffset().inSeconds();
                return (int) xFor (t);
            }

            void mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w) override
            {
                if (an == nullptr) return;
                auto dy = w.deltaY, dx = w.deltaX;

                if (e.mods.isCommandDown())
                    zoomTime (dy > 0 ? 0.85 : 1.0 / 0.85, jlimit (0.0, 1.0, (e.position.x - (float) lanes().getX()) / (double) jmax (1, lanes().getWidth())));
                else if (e.mods.isAltDown())
                    zoomPitch (dy > 0 ? 0.85f : 1.0f / 0.85f, midiForY (e.position.y));
                else if (e.mods.isShiftDown() || std::abs (dx) > std::abs (dy))
                {
                    auto move = -(e.mods.isShiftDown() ? dy : dx) * viewTime.getLength() * 0.5;
                    viewTime = viewTime.movedToStartAt (viewTime.getStart() + move);
                    repaint();
                }
                else
                {
                    viewPitch = viewPitch.movedToStartAt (viewPitch.getStart() + dy * viewPitch.getLength() * 0.3f);
                    repaint();
                }
            }

            void magnify (const MouseEvent& e, float scale)   // trackpad pinch
            {
                zoomTime (1.0 / scale, jlimit (0.0, 1.0, (e.position.x - (float) lanes().getX()) / (double) jmax (1, lanes().getWidth())));
            }

            void mouseMagnify (const MouseEvent& e, float scale) override   { magnify (e, scale); }

            //== Painting ======================================================
            void paint (Graphics& g) override
            {
                g.fillAll (theme::bg);
                g.setColour (theme::panel);
                g.fillRect (getLocalBounds().removeFromTop (toolbarH));
                g.fillRect (panelArea());
                g.setColour (theme::line);
                g.drawVerticalLine (panelArea().getX(), (float) toolbarH, (float) getHeight());

                if (an == nullptr) return;

                auto c = rollArea();
                auto root = ctx.session.getKeyRoot();
                auto minor = ctx.session.isMinorKey();
                auto colour = clip->getTrack() != nullptr ? clip->getTrack()->getColour() : theme::accent;

                g.saveState();
                g.reduceClipRegion (c);

                // Piano rows. The song's scale is shown as ghost rows; the root note stands out.
                for (int m = (int) std::floor (viewPitch.getStart()); m <= (int) std::ceil (viewPitch.getEnd()); ++m)
                {
                    auto y = yFor ((float) m + 0.5f);
                    auto row = Rectangle<float> ((float) c.getX(), y, (float) c.getWidth(), rowHeight());
                    auto lane = row.withTrimmedLeft ((float) keyboardW);
                    auto ghost = root >= 0 && inScale (m, root, minor);
                    auto isRoot = root >= 0 && ((m - root) % 12 + 12) % 12 == 0;

                    g.setColour (isBlackKey (m) ? theme::panel.darker (0.18f) : theme::panel);
                    g.fillRect (lane);
                    if (ghost)
                    {
                        g.setColour (theme::accent.withAlpha (isRoot ? 0.20f : 0.09f));
                        g.fillRect (lane);
                        if (rowHeight() >= 10.0f)
                        {
                            g.setColour (theme::accent.withAlpha (0.45f));
                            g.setFont (theme::ui (jmin (10.0f, rowHeight() * 0.75f)));
                            g.drawText (pitch::noteName (m), lane.withWidth (40.0f).translated (4.0f, 0.0f), Justification::centredLeft);
                        }
                    }
                    g.setColour (theme::line.withAlpha (0.45f));
                    g.drawHorizontalLine ((int) row.getBottom(), lane.getX(), lane.getRight());

                    auto key = row.withWidth ((float) keyboardW);
                    g.setColour (isBlackKey (m) ? Colour (0xff1a1d22) : Colour (0xffe8eaed));
                    g.fillRect (key.reduced (0.0f, 0.5f));
                    if (ghost)
                    {
                        g.setColour (theme::accent.withAlpha (isRoot ? 0.8f : 0.5f));
                        g.fillRect (key.removeFromRight (4.0f));
                    }
                    if (m % 12 == 0 || rowHeight() >= 12.0f)
                    {
                        g.setColour (isBlackKey (m) ? Colours::white.withAlpha (0.7f) : Colour (0xff222428));
                        g.setFont (theme::ui (jmin (11.0f, rowHeight() * 0.8f)));
                        g.drawText (pitch::noteName (m), key.reduced (6.0f, 0.0f), Justification::centredRight);
                    }
                }

                g.reduceClipRegion (lanes());

                // Clip edges (the part of the recording the clip plays)
                auto cr = clipRange();
                g.setColour (theme::bg.withAlpha (0.5f));
                g.fillRect (Rectangle<float> ((float) lanes().getX(), (float) c.getY(), xFor (cr.getStart()) - (float) lanes().getX(), (float) c.getHeight()));
                g.fillRect (Rectangle<float> (xFor (cr.getEnd()), (float) c.getY(), (float) lanes().getRight() - xFor (cr.getEnd()), (float) c.getHeight()));

                // Pitch as sung (dim) and after editing (bright)
                auto target = pitch::targetCurve (*an, notes);
                Path sung, edited;
                bool sungOpen = false, editedOpen = false;
                auto f0 = an->frameAt (jmax (0.0, viewTime.getStart())), f1 = an->frameAt (viewTime.getEnd()) + 1;
                for (int f = f0; f < jmin (f1, an->numFrames()); ++f)
                {
                    auto x = xFor (an->frameTime (f));
                    auto m = an->midi[(size_t) f];
                    if (m <= 0) { sungOpen = editedOpen = false; continue; }

                    auto ys = yFor (m);
                    if (! sungOpen) { sung.startNewSubPath (x, ys); sungOpen = true; } else sung.lineTo (x, ys);
                    auto yt = yFor (target[(size_t) f] > 0 ? target[(size_t) f] : m);
                    if (! editedOpen) { edited.startNewSubPath (x, yt); editedOpen = true; } else edited.lineTo (x, yt);
                }
                g.setColour (theme::dim.withAlpha (0.6f));
                g.strokePath (sung, PathStrokeType (1.0f));

                for (size_t i = 0; i < notes.size(); ++i)
                {
                    auto& n = notes[i];
                    auto r = blobFor (n);
                    if (r.getRight() < (float) c.getX() || r.getX() > (float) c.getRight()) continue;
                    auto isSel = std::find (selected.begin(), selected.end(), (int) i) != selected.end();

                    g.setColour (colour.withAlpha (n.isEdited() ? 0.78f : 0.48f));
                    g.fillRoundedRectangle (r, jmin (6.0f, r.getHeight() * 0.5f));
                    g.setColour (isSel ? theme::text : colour.brighter (0.3f));
                    g.drawRoundedRectangle (r, jmin (6.0f, r.getHeight() * 0.5f), isSel ? 2.0f : 1.0f);

                    if (r.getWidth() > 38.0f && r.getHeight() >= 9.0f)
                    {
                        g.setColour (Colours::white);
                        g.setFont (theme::ui (jmin (11.0f, r.getHeight() - 1.0f), true));
                        auto label = pitch::noteName ((int) std::round (n.targetCentre()));
                        auto cents = roundToInt ((n.targetCentre() - std::round (n.targetCentre())) * 100.0f);
                        if (cents != 0) label << (cents > 0 ? " +" : " ") << cents;
                        if (std::abs (n.gainDb) > 0.05f) label << "  " << (n.gainDb > 0 ? "+" : "") << String (n.gainDb, 1) << " dB";
                        g.drawText (label, r.reduced (5.0f, 0.0f), Justification::centredLeft, false);
                    }
                }

                g.setColour (theme::text.withAlpha (0.9f));
                g.strokePath (edited, PathStrokeType (1.4f));

                if (band)
                {
                    g.setColour (theme::accent.withAlpha (0.12f));
                    g.fillRect (*band);
                    g.setColour (theme::accent);
                    g.drawRect (*band, 1);
                }

                g.setColour (theme::playhead);
                g.fillRect ((float) playheadX() - 0.5f, (float) c.getY(), 1.5f, (float) c.getHeight());
                g.restoreState();

                paintWave (g, colour);

                if (notes.empty())
                {
                    g.setColour (theme::dim);
                    g.setFont (theme::ui (14.0f));
                    g.drawText ("No sung notes found in this clip.", lanes(), Justification::centred);
                }
            }

            // Waveform strip: the edited audio once rendered, otherwise the original.
            void paintWave (Graphics& g, Colour colour)
            {
                auto w = waveArea();
                g.setColour (theme::bg);
                g.fillRect (w);
                g.setColour (theme::line);
                g.drawHorizontalLine (w.getY(), (float) w.getX() - keyboardW, (float) w.getRight());

                auto buf = rendered != nullptr ? rendered : audio;
                if (buf == nullptr || an == nullptr) return;

                auto sr = an->sampleRate;
                auto mid = (float) w.getCentreY();
                auto half = (float) w.getHeight() * 0.45f;
                g.setColour (colour.interpolatedWith (Colours::white, 0.35f).withAlpha (0.85f));

                for (int x = w.getX(); x < w.getRight(); ++x)
                {
                    auto s0 = (int) (secondsForX ((float) x) * sr), s1 = (int) (secondsForX ((float) x + 1.0f) * sr);
                    s0 = jlimit (0, buf->getNumSamples(), s0);
                    s1 = jlimit (s0, buf->getNumSamples(), jmax (s1, s0 + 1));
                    if (s1 <= s0) continue;
                    auto range = buf->findMinMax (0, s0, s1 - s0);
                    g.drawVerticalLine (x, mid - range.getEnd() * half, mid - range.getStart() * half + 1.0f);
                }

                g.setColour (theme::playhead);
                g.fillRect ((float) playheadX() - 0.5f, (float) w.getY(), 1.5f, (float) w.getHeight());
                g.setColour (theme::dim);
                g.setFont (theme::ui (10.0f, true));
                g.drawText (rendered != nullptr ? "EDITED  (click to play from here)" : "ORIGINAL  (click to play from here)", w.reduced (6, 4), Justification::topLeft);
            }

            void resized() override
            {
                auto r = getLocalBounds().removeFromTop (toolbarH).reduced (10, 8);
                keyRoot.setBounds (r.removeFromLeft (64));
                r.removeFromLeft (4);
                scale.setBounds (r.removeFromLeft (104));
                r.removeFromLeft (10);
                snapMode.setBounds (r.removeFromLeft (150));
                r.removeFromLeft (12);
                correctAll.setBounds (r.removeFromLeft (96));
                r.removeFromLeft (6);
                resetAll.setBounds (r.removeFromLeft (76));
                r.removeFromLeft (6);
                playButton.setBounds (r.removeFromLeft (56));
                r.removeFromLeft (12);
                zoomOut.setBounds (r.removeFromLeft (28));
                r.removeFromLeft (4);
                zoomIn.setBounds (r.removeFromLeft (28));
                r.removeFromLeft (4);
                fitButton.setBounds (r.removeFromLeft (40));
                r.removeFromLeft (12);
                status.setBounds (r);

                auto p = panelArea().reduced (14, 12);
                panelTitle.setBounds (p.removeFromTop (22));
                p.removeFromTop (10);
                for (auto [label, slider] : { std::pair<Label*, Slider*> { &pitchLabel, &pitchSlider }, { &centreLabel, &centreSlider },
                                              { &variationLabel, &variationSlider }, { &glideLabel, &glideSlider }, { &volumeLabel, &volumeSlider } })
                {
                    label->setBounds (p.removeFromTop (18));
                    slider->setBounds (p.removeFromTop (26));
                    p.removeFromTop (10);
                }
                p.removeFromTop (6);
                auto buttons = p.removeFromTop (28);
                snapNotes.setBounds (buttons.removeFromLeft (buttons.getWidth() / 2 - 3));
                buttons.removeFromLeft (6);
                resetNotes.setBounds (buttons);
            }

            //== Mouse and keys ================================================
            int noteAt (Point<float> p) const
            {
                for (size_t i = 0; i < notes.size(); ++i)
                    if (blobFor (notes[i]).expanded (2.0f).contains (p))
                        return (int) i;
                return -1;
            }

            // Click (or drag) in the waveform strip: move playback there
            void movePlayheadTo (float x)
            {
                auto pos = clip->getPosition();
                auto sourceTime = jlimit (clipRange().getStart(), clipRange().getEnd(), secondsForX (x));
                auto editTime = pos.getStart().inSeconds() + (sourceTime - pos.getOffset().inSeconds());
                ctx.session.getEdit().getTransport().setPosition (te::TimePosition::fromSeconds (jmax (0.0, editTime)));
                repaint (rollArea().getUnion (waveArea()));
            }

            void mouseDown (const MouseEvent& e) override
            {
                grabKeyboardFocus();
                scrubbing = an != nullptr && waveArea().contains (e.getPosition());
                if (scrubbing) { movePlayheadTo (e.position.x); return; }
                if (an == nullptr || ! lanes().contains (e.getPosition())) return;

                auto hit = noteAt (e.position);
                dragging = false;
                band.reset();

                if (hit >= 0)
                {
                    auto isSel = std::find (selected.begin(), selected.end(), hit) != selected.end();
                    if (e.mods.isShiftDown())
                    {
                        if (isSel) selected.erase (std::find (selected.begin(), selected.end(), hit));
                        else selected.push_back (hit);
                    }
                    else if (! isSel)
                    {
                        selected = { hit };
                    }

                    dragStartShift.clear();
                    for (auto i : selected) dragStartShift.push_back (notes[(size_t) i].shift);
                    dragAnchor = hit;
                    ctx.session.beginAction ("Edit pitch");
                }
                else
                {
                    if (! e.mods.isShiftDown()) selected.clear();
                    bandStart = e.getPosition();
                }
                refreshPanel();
                repaint();
            }

            void mouseDrag (const MouseEvent& e) override
            {
                if (an == nullptr) return;
                if (scrubbing) { movePlayheadTo (e.position.x); return; }

                if (dragAnchor >= 0 && ! selected.empty())
                {
                    if (std::abs (e.getDistanceFromDragStartY()) < 2 && ! dragging) return;
                    dragging = true;

                    auto& anchor = notes[(size_t) dragAnchor];
                    auto anchorIndex = (size_t) (std::find (selected.begin(), selected.end(), dragAnchor) - selected.begin());
                    auto startCentre = anchor.pitch + dragStartShift[anchorIndex];
                    auto wanted = startCentre - (float) e.getDistanceFromDragStartY() / rowHeight();
                    auto delta = snapTarget (wanted, e.mods.isAltDown()) - startCentre;

                    for (size_t k = 0; k < selected.size(); ++k)
                        notes[(size_t) selected[k]].shift = dragStartShift[k] + delta;
                    repaint();
                    return;
                }

                if (e.getDistanceFromDragStart() > 3)
                {
                    band = Rectangle<int> (bandStart, e.getPosition());
                    selected.clear();
                    for (size_t i = 0; i < notes.size(); ++i)
                        if (blobFor (notes[i]).toNearestInt().intersects (*band))
                            selected.push_back ((int) i);
                    repaint();
                }
            }

            void mouseUp (const MouseEvent& e) override
            {
                if (scrubbing) { scrubbing = false; return; }
                // Option-click on a note (without dragging): split it there.
                if (! dragging && e.mods.isAltDown() && an != nullptr && e.getDistanceFromDragStart() < 3)
                {
                    auto hit = noteAt (e.position);
                    if (hit >= 0)
                    {
                        ctx.session.beginAction ("Split note");
                        if (pitch::splitNote (*an, notes, hit, an->frameAt (secondsForX (e.position.x))))
                        {
                            selected = { hit + 1 };
                            changed();
                        }
                        dragAnchor = -1;
                        refreshPanel();
                        repaint();
                        return;
                    }
                }
                if (dragging) changed();
                dragging = false;
                dragAnchor = -1;
                band.reset();
                refreshPanel();
                repaint();
            }

            void mouseDoubleClick (const MouseEvent& e) override
            {
                auto hit = noteAt (e.position);
                if (hit < 0) return;
                ctx.session.beginAction ("Snap note");
                auto& n = notes[(size_t) hit];
                n.shift = snapTarget (n.pitch + n.shift, false) - n.pitch;
                n.centre = 1.0f;
                refreshPanel();
                changed();
            }

            bool keyPressed (const KeyPress& k) override
            {
                if (k == KeyPress::upKey || k == KeyPress::downKey)
                {
                    if (selected.empty()) return true;
                    ctx.session.beginAction ("Edit pitch");
                    auto dir = k == KeyPress::upKey ? 1 : -1;
                    for (auto i : selected)
                    {
                        auto& n = notes[(size_t) i];
                        n.shift = (float) stepFrom (n.pitch + n.shift, dir) - n.pitch;
                    }
                    refreshPanel();
                    changed();
                    return true;
                }
                if (k == KeyPress ('a', ModifierKeys::commandModifier, 0))
                {
                    selected.clear();
                    for (size_t i = 0; i < notes.size(); ++i) selected.push_back ((int) i);
                    refreshPanel();
                    repaint();
                    return true;
                }
                if (k == KeyPress ('=', ModifierKeys::commandModifier, 0)) { zoomTime (0.6, 0.5); return true; }
                if (k == KeyPress ('-', ModifierKeys::commandModifier, 0)) { zoomTime (1.0 / 0.6, 0.5); return true; }
                if (k == KeyPress::escapeKey) { selected.clear(); refreshPanel(); repaint(); return true; }
                if (k == KeyPress::backspaceKey || k == KeyPress::deleteKey)
                {
                    ctx.session.beginAction ("Reset notes");
                    panelStart = notes;
                    applyToTargets ([] (pitch::Note& n, const pitch::Note&) { n = resetNote (n); });
                    refreshPanel();
                    return true;
                }
                if (k == KeyPress::spaceKey) { ctx.session.togglePlay(); return true; }
                if (k.getTextCharacter() == 'm' || k.getTextCharacter() == 'M')
                {
                    if (selected.size() < 2) return true;
                    ctx.session.beginAction ("Merge notes");
                    auto merged = pitch::mergeNotes (*an, notes, selected);
                    selected = { merged };
                    refreshPanel();
                    changed();
                    return true;
                }
                if ((k.getTextCharacter() == 's' || k.getTextCharacter() == 'S') && an != nullptr)
                {
                    // Split the note under the playhead.
                    auto pos = clip->getPosition();
                    auto t = ctx.session.getEdit().getTransport().getPosition().inSeconds() - pos.getStart().inSeconds() + pos.getOffset().inSeconds();
                    auto f = an->frameAt (t);
                    for (size_t i = 0; i < notes.size(); ++i)
                        if (f > notes[i].startFrame && f < notes[i].endFrame)
                        {
                            ctx.session.beginAction ("Split note");
                            if (pitch::splitNote (*an, notes, (int) i, f)) { selected = { (int) i + 1 }; changed(); }
                            refreshPanel();
                            repaint();
                            break;
                        }
                    return true;
                }
                return false;
            }

            AppContext& ctx;
            te::Clip::Ptr clip;
            File source;
            std::shared_ptr<AudioBuffer<float>> audio, rendered;
            std::shared_ptr<pitch::Analysis> an;
            std::vector<pitch::Note> notes, panelStart;
            std::vector<int> selected;
            std::vector<float> dragStartShift;
            double panelStartValue = 0;
            Range<double> viewTime { 0.0, 1.0 };
            Range<float> viewPitch { 48.0f, 72.0f };
            int dragAnchor = -1, lastPlayheadX = -1;
            bool dragging = false, renderPending = false, rendering = false, scrubbing = false;
            uint32 renderDueMs = 0;
            std::optional<Rectangle<int>> band;
            Point<int> bandStart;
            std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);

            ComboBox keyRoot, scale, snapMode;
            Label status, panelTitle, pitchLabel, centreLabel, variationLabel, volumeLabel, glideLabel;
            Slider pitchSlider, centreSlider, variationSlider, volumeSlider, glideSlider;
            TextButton correctAll { "Correct all" }, resetAll { "Reset all" }, playButton { "Play" },
                       zoomIn { "+" }, zoomOut { "-" }, fitButton { "Fit" }, resetNotes { "Reset" }, snapNotes { "Snap to key" };
        };

        //======================================================================
        struct PitchWindow : public FittedWindow
        {
            PitchWindow (AppContext& ctx, te::Clip& clip)
                : FittedWindow ("Pitch: " + clip.getName(), theme::bg, DocumentWindow::closeButton | DocumentWindow::minimiseButton),
                  clipID (clip.itemID)
            {
                setUsingNativeTitleBar (true);
                setContentOwned (new PitchEditorComponent (ctx, clip), true);
                setResizable (true, false);
                fitToScreen ({ getWidth(), getHeight() }, { 1100, 600 }, { 900, 420 }, { 4000, 2400 });
                setVisible (true);
            }

            void closeButtonPressed() override;
            te::EditItemID clipID;
        };

        OwnedArray<PitchWindow>& windows() { static OwnedArray<PitchWindow> w; return w; }

        void PitchWindow::closeButtonPressed()
        {
            auto* self = this;
            MessageManager::callAsync ([self] { windows().removeObject (self); });
        }
    }

    void openPitchEditor (AppContext& ctx, te::Clip& clip)
    {
        if (dynamic_cast<te::WaveAudioClip*> (&clip) == nullptr)
            return;

        for (auto* w : windows())
            if (w->clipID == clip.itemID)
            {
                w->toFront (true);
                return;
            }

        windows().add (new PitchWindow (ctx, clip));
    }

    void closeAllPitchEditors()
    {
        windows().clear();
    }
}
