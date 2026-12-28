#include "FitWindow.h"
#include "TimeMachine.h"
#include "VersionHistory.h"
#include "Theme.h"

namespace mixchive
{
    using namespace juce;

    namespace
    {
        using Version = SessionController::Version;
        using MixState = SessionController::MixState;

        Colour kindColour (Version::Kind k)
        {
            switch (k)
            {
                case Version::Kind::saved:         return theme::good;
                case Version::Kind::branch:        return theme::accent;
                case Version::Kind::autosave:      return theme::warn;
                case Version::Kind::beforeRestore: return theme::bad.withAlpha (0.8f);
                default:                           return theme::dim;
            }
        }

        String kindLabel (const Version& v)
        {
            switch (v.kind)
            {
                case Version::Kind::saved:         return "SAVED";
                case Version::Kind::snapshot:      return "SNAPSHOT";
                case Version::Kind::beforeRestore: return "BEFORE RESTORE";
                case Version::Kind::autosave:      return "AUTOSAVE";
                case Version::Kind::branch:        return "BRANCH  " + v.branchName.toUpperCase();
            }
            return {};
        }

        //======================================================================
        // Low end of several versions: one line per band, versions left (oldest) to right (newest).
        class LowEndChart : public Component
        {
        public:
            struct Point { String label; SessionController::LowEnd values; };
            std::vector<Point> points;
            String status;

            void paint (Graphics& g) override
            {
                auto r = getLocalBounds().toFloat();
                g.setColour (theme::bg.darker (0.2f));
                g.fillRoundedRectangle (r, 6.0f);
                g.setColour (theme::line);
                g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.0f);

                auto inner = getLocalBounds().reduced (12, 8);
                g.setColour (theme::text);
                g.setFont (theme::ui (12.0f, true));
                g.drawText ("Low end over time", inner.removeFromTop (16), Justification::centredLeft);
                g.setColour (theme::dim);
                g.setFont (theme::ui (11.0f));
                g.drawText (status, inner.removeFromTop (16), Justification::centredLeft, true);

                if (points.size() < 1)
                    return;

                struct Band { const char* name; Colour colour; float SessionController::LowEnd::* member; };
                const Band bands[] = { { "Sub 20-60 Hz", Colour (0xffa77bf3), &SessionController::LowEnd::sub },
                                       { "Bass 60-150 Hz", Colour (0xff59b8ff), &SessionController::LowEnd::bass },
                                       { "Low mids 150-400 Hz", Colour (0xff3fc7a8), &SessionController::LowEnd::lowMid } };

                auto legend = inner.removeFromTop (16);
                for (auto& b : bands)
                {
                    g.setColour (b.colour);
                    g.fillRect (legend.removeFromLeft (10).withSizeKeepingCentre (10, 3));
                    legend.removeFromLeft (4);
                    g.setColour (theme::dim);
                    g.drawText (b.name, legend.removeFromLeft (130), Justification::centredLeft);
                }

                auto plot = inner.withTrimmedLeft (40).withTrimmedBottom (18).toFloat();
                float lo = 0, hi = -200;
                for (auto& p : points)
                    for (auto& b : bands) { lo = std::min (lo == 0 ? 1000.0f : lo, p.values.*b.member); hi = std::max (hi, p.values.*b.member); }
                lo = std::floor (lo / 3.0f) * 3.0f - 3.0f;
                hi = std::ceil (hi / 3.0f) * 3.0f + 3.0f;
                auto yOf = [&] (float db) { return plot.getBottom() - (db - lo) / jmax (1.0f, hi - lo) * plot.getHeight(); };
                auto xOf = [&] (size_t i) { return points.size() == 1 ? plot.getCentreX() : plot.getX() + plot.getWidth() * (float) i / (float) (points.size() - 1); };

                g.setFont (theme::mono (9.5f));
                for (float db = lo; db <= hi; db += 3.0f)
                {
                    g.setColour (theme::line.withAlpha (0.5f));
                    g.drawHorizontalLine ((int) yOf (db), plot.getX(), plot.getRight());
                    g.setColour (theme::dim);
                    g.drawText (String ((int) db), (int) plot.getX() - 40, (int) yOf (db) - 6, 34, 12, Justification::centredRight);
                }

                for (auto& b : bands)
                {
                    Path p;
                    for (size_t i = 0; i < points.size(); ++i)
                    {
                        juce::Point<float> pt (xOf (i), yOf (points[i].values.*b.member));
                        if (i == 0) p.startNewSubPath (pt); else p.lineTo (pt);
                        g.setColour (b.colour);
                        g.fillEllipse (pt.x - 3.0f, pt.y - 3.0f, 6.0f, 6.0f);
                    }
                    g.setColour (b.colour);
                    g.strokePath (p, PathStrokeType (2.0f));
                }

                g.setColour (theme::dim);
                for (size_t i = 0; i < points.size(); ++i)
                    g.drawText (points[i].label, (int) xOf (i) - 45, (int) plot.getBottom() + 3, 90, 14, Justification::centred, true);
            }
        };

        //======================================================================
        // The film strip: every version as a frame showing its mixer (faders, pans, mutes and each
        // plugin as a coloured chip whose colour follows its settings), oldest on the left and NOW on
        // the right. Click or drag across it to scrub; channels that changed since the frame before glow.
        class FilmStrip : public Component
        {
        public:
            static constexpr int frameW = 176, gap = 10, pad = 14;

            struct Frame
            {
                String title, badge, caption;
                Colour badgeColour;
                const MixState* mix = nullptr;
                bool isNow = false;
            };
            std::vector<Frame> frames;            // oldest first, NOW last
            int selected = -1, markA = -1, markB = -1;
            std::function<void (int frame, bool final)> onPick;
            std::function<void (int frame, bool asA)> onMark;

            void setFrames (std::vector<Frame> f)
            {
                frames = std::move (f);
                setSize (jmax (100, pad * 2 + (int) frames.size() * (frameW + gap) - gap), getHeight());
                repaint();
            }
            Rectangle<int> frameBounds (int i) const   { return { pad + i * (frameW + gap), 22, frameW, getHeight() - 44 }; }
            int frameAt (int x) const   { return jlimit (0, jmax (0, (int) frames.size() - 1), (x - pad + gap / 2) / (frameW + gap)); }

            void paint (Graphics& g) override
            {
                auto r = getLocalBounds().toFloat();
                g.setColour (Colour (0xff0b0c0e));
                g.fillRect (r);
                // Sprocket holes
                g.setColour (Colour (0xff1d1f24));
                for (float x = 6.0f; x < r.getWidth(); x += 22.0f)
                {
                    g.fillRoundedRectangle (x, 6.0f, 12.0f, 9.0f, 2.0f);
                    g.fillRoundedRectangle (x, r.getBottom() - 15.0f, 12.0f, 9.0f, 2.0f);
                }
                if (frames.empty())
                {
                    g.setColour (theme::dim);
                    g.setFont (theme::ui (12.0f));
                    g.drawText ("Reading the versions...", getLocalBounds(), Justification::centred);
                    return;
                }
                for (int i = 0; i < (int) frames.size(); ++i)
                    paintFrame (g, i, frameBounds (i).toFloat());
            }

            void mouseDown (const MouseEvent& e) override
            {
                grabKeyboardFocus();
                if (e.mods.isPopupMenu())
                {
                    auto f = frameAt (e.x);
                    PopupMenu m;
                    m.addItem (1, "Compare from here (A)");
                    m.addItem (2, "Compare to here (B)");
                    m.showMenuAsync (PopupMenu::Options(), [safe = SafePointer<FilmStrip> (this), f] (int r)
                    {
                        if (safe != nullptr && r > 0 && safe->onMark) safe->onMark (f, r == 1);
                    });
                    return;
                }
                if (e.mods.isAltDown()) { if (onMark) onMark (frameAt (e.x), true); return; }
                scrubTo (e.x, false);
            }
            void mouseDrag (const MouseEvent& e) override
            {
                if (e.mods.isPopupMenu() || e.mods.isAltDown()) return;
                scrubTo (e.x, false);
                if (auto* vp = findParentComponentOfClass<Viewport>())
                    vp->autoScroll (e.getEventRelativeTo (vp).x, e.getEventRelativeTo (vp).y, 30, 14);
            }
            void mouseUp (const MouseEvent& e) override
            {
                if (e.mods.isPopupMenu() || e.mods.isAltDown()) return;
                if (onPick && selected >= 0) onPick (selected, true);
            }
            bool keyPressed (const KeyPress& k) override
            {
                auto step = k == KeyPress::leftKey ? -1 : k == KeyPress::rightKey ? 1 : 0;
                if (step == 0 || frames.empty()) return false;
                selected = jlimit (0, (int) frames.size() - 1, selected + step);
                reveal (selected);
                repaint();
                if (onPick) onPick (selected, true);
                return true;
            }
            void reveal (int i)
            {
                if (auto* vp = findParentComponentOfClass<Viewport>())
                {
                    auto b = frameBounds (i);
                    auto view = vp->getViewArea();
                    if (b.getX() < view.getX()) vp->setViewPosition (b.getX() - pad, 0);
                    else if (b.getRight() > view.getRight()) vp->setViewPosition (b.getRight() + pad - view.getWidth(), 0);
                }
            }

        private:
            void scrubTo (int x, bool final)
            {
                auto f = frameAt (x);
                if (f == selected) return;
                selected = f;
                repaint();
                if (onPick) onPick (f, final);
            }

            static Colour chipColour (int64 hash)
            {
                auto hue = (float) ((uint64) hash % 360u) / 360.0f;
                return Colour::fromHSV (hue, 0.55f, 0.95f, 1.0f);
            }
            static bool sameChannel (const SessionController::MixChannel& a, const SessionController::MixChannel& b)
            {
                if (std::abs (a.volumeDb - b.volumeDb) > 0.05f || std::abs (a.pan - b.pan) > 0.005f || a.mute != b.mute || a.inserts.size() != b.inserts.size())
                    return false;
                for (size_t i = 0; i < a.inserts.size(); ++i)
                    if (a.inserts[i].hash != b.inserts[i].hash || a.inserts[i].enabled != b.inserts[i].enabled) return false;
                return a.sends == b.sends;
            }

            void paintFrame (Graphics& g, int i, Rectangle<float> r)
            {
                auto& f = frames[(size_t) i];
                auto isSel = i == selected;
                g.setColour (Colour (0xff17191d));
                g.fillRoundedRectangle (r, 6.0f);
                g.setColour (isSel ? theme::accent : f.isNow ? theme::text.withAlpha (0.5f) : Colour (0xff2c2f35));
                g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, isSel ? 2.0f : 1.0f);
                if (isSel)
                {
                    Path tri;
                    tri.addTriangle (r.getCentreX() - 7.0f, 4.0f, r.getCentreX() + 7.0f, 4.0f, r.getCentreX(), 14.0f);
                    g.setColour (theme::accent);
                    g.fillPath (tri);
                }
                auto inner = r.reduced (7.0f, 6.0f);
                auto head = inner.removeFromTop (30.0f);
                auto caption = inner.removeFromBottom (14.0f);
                g.setColour (theme::dim);
                g.setFont (theme::ui (9.5f));
                g.drawText (f.caption, caption, Justification::centredLeft, true);
                inner.removeFromBottom (3.0f);
                g.setColour (theme::text);
                g.setFont (theme::ui (11.5f, true));
                g.drawText (f.title, head.removeFromTop (15.0f), Justification::centredLeft, true);
                g.setColour (f.badgeColour);
                g.setFont (theme::ui (8.5f, true));
                g.drawText (f.badge, head, Justification::centredLeft, true);
                for (auto [mark, label, col] : { std::tuple<int, const char*, Colour> { markA, "A", theme::good }, { markB, "B", theme::warn } })
                    if (mark == i)
                    {
                        auto tag = Rectangle<float> (18.0f, 16.0f).withPosition (r.getRight() - (label[0] == 'A' ? 44.0f : 24.0f), r.getY() + 6.0f);
                        g.setColour (col);
                        g.fillRoundedRectangle (tag, 3.0f);
                        g.setColour (Colours::black);
                        g.setFont (theme::ui (10.0f, true));
                        g.drawText (label, tag, Justification::centred);
                    }

                if (f.mix == nullptr || f.mix->empty())
                {
                    g.setColour (theme::dim);
                    g.setFont (theme::ui (10.0f));
                    g.drawText ("...", inner, Justification::centred);
                    return;
                }
                const MixState* prev = i > 0 ? frames[(size_t) i - 1].mix : nullptr;
                std::vector<const SessionController::MixChannel*> chans;
                const SessionController::MixChannel* master = nullptr;
                for (auto& ch : *f.mix)
                {
                    if (ch.id == "master") master = &ch;
                    else chans.push_back (&ch);
                }

                auto masterArea = inner.removeFromRight (22.0f);
                inner.removeFromRight (4.0f);
                auto n = jmax (1, (int) chans.size());
                auto w = inner.getWidth() / (float) n;
                auto drawStrip = [&] (const SessionController::MixChannel& ch, Rectangle<float> s, bool isMaster)
                {
                    bool changed = false;
                    if (prev != nullptr)
                    {
                        auto it = std::find_if (prev->begin(), prev->end(), [&] (auto& c) { return c.id == ch.id; });
                        changed = it == prev->end() || ! sameChannel (*it, ch);
                    }
                    auto cell = s.reduced (jmin (1.0f, s.getWidth() * 0.1f), 0.0f);
                    g.setColour (changed ? theme::accent.withAlpha (0.22f) : Colour (0xff202328));
                    g.fillRoundedRectangle (cell, 2.0f);
                    if (changed)
                    {
                        g.setColour (theme::accent.withAlpha (0.8f));
                        g.drawRoundedRectangle (cell, 2.0f, 1.0f);
                    }
                    // Plugin chips at the top
                    auto chips = cell.removeFromTop (cell.getHeight() * 0.32f).reduced (1.0f);
                    auto chipH = jmin (5.0f, chips.getHeight() / 6.0f);
                    for (size_t k = 0; k < ch.inserts.size() && k < 6; ++k)
                    {
                        auto c = chipColour (ch.inserts[k].hash);
                        g.setColour (ch.inserts[k].enabled ? c : c.withAlpha (0.25f));
                        g.fillRect (chips.getX(), chips.getY() + (float) k * chipH, chips.getWidth(), jmax (1.0f, chipH - 1.0f));
                    }
                    // Fader
                    auto pan = cell.removeFromBottom (5.0f);
                    auto fader = cell.reduced (0.0f, 2.0f);
                    auto pos = jlimit (0.0f, 1.0f, te::decibelsToVolumeFaderPosition (ch.volumeDb));
                    auto capY = fader.getBottom() - fader.getHeight() * pos;
                    g.setColour (ch.mute ? theme::dim.withAlpha (0.25f) : (isMaster ? theme::text : theme::accent).withAlpha (0.55f));
                    g.fillRect (fader.withTop (capY).withSizeKeepingCentre (jmax (1.0f, fader.getWidth() * 0.35f), fader.getBottom() - capY));
                    g.setColour (ch.mute ? theme::dim : Colours::white);
                    g.fillRect (fader.getX(), capY - 1.0f, fader.getWidth(), 2.0f);
                    if (ch.mute)
                    {
                        g.setColour (theme::bad);
                        g.fillEllipse (Rectangle<float> (4.0f, 4.0f).withCentre ({ fader.getCentreX(), fader.getY() + 4.0f }));
                    }
                    g.setColour (theme::dim.withAlpha (0.6f));
                    g.fillRect (pan.withSizeKeepingCentre (pan.getWidth(), 1.0f));
                    g.setColour (theme::text);
                    g.fillRect (Rectangle<float> (2.0f, 4.0f).withCentre ({ pan.getCentreX() + ch.pan * pan.getWidth() * 0.5f, pan.getCentreY() }));
                };
                for (int k = 0; k < (int) chans.size(); ++k)
                    drawStrip (*chans[(size_t) k], Rectangle<float> (inner.getX() + w * (float) k, inner.getY(), w, inner.getHeight()), false);
                if (master != nullptr)
                    drawStrip (*master, masterArea, true);
            }
        };

        class TimeMachineComponent : public Component, private ListBoxModel, private Thread, private ChangeListener
        {
        public:
            explicit TimeMachineComponent (AppContext& c) : Thread ("Time Machine reader"), ctx (c)
            {
                versionList.setModel (this);
                versionList.setRowHeight (52);
                versionList.setMultipleSelectionEnabled (true);
                versionList.setColour (ListBox::backgroundColourId, theme::panel);
                addAndMakeVisible (versionList);

                channelList.setModel (&channels);
                channelList.setRowHeight (24);
                channelList.setColour (ListBox::backgroundColourId, theme::panel);
                addAndMakeVisible (channelList);

                changes.setMultiLine (true);
                changes.setReadOnly (true);
                changes.setScrollbarsShown (true);
                changes.setFont (theme::ui (12.5f));
                addAndMakeVisible (changes);

                for (auto* b : { &abButton, &restoreChannelsButton, &restoreAllButton, &copyButton, &branchButton,
                                 &lowEndButton, &selChanged, &selAll, &selNone, &stopButton })
                    addAndMakeVisible (b);
                stopButton.setEnabled (false);
                stopButton.setTooltip ("Stop comparing and go back to the mix as it is now.");
                stopButton.onClick = [this] { stopAB(); };

                strip.setWantsKeyboardFocus (true);
                strip.onPick = [this] (int frame, bool) { versionList.selectRow (frameToRow (frame)); };
                strip.onMark = [this] (int frame, bool asA)
                {
                    if (asA) { markARow = frameToRow (frame); strip.markA = frame; strip.repaint(); updateAbText(); }
                    else versionList.selectRow (frameToRow (frame));
                };
                stripView.setViewedComponent (&strip, false);
                stripView.setScrollBarsShown (false, true);
                stripView.setScrollBarThickness (8);
                addAndMakeVisible (stripView);
                addAndMakeVisible (lowEnd);
                abButton.setColour (TextButton::buttonOnColourId, theme::warn);
                abButton.setClickingTogglesState (false);

                abButton.setTooltip ("Switch between A and B on the ticked channels. A is now, unless you right-click (or Option-click) a frame "
                                     "in the film strip and pick it as A; B is the frame you selected.");
                restoreChannelsButton.setTooltip ("Keep that version's mix on the ticked channels only (Cmd+Z undoes it).");
                restoreAllButton.setTooltip ("Go back to the whole session as it was (what's there now is kept as a version first).");
                copyButton.setTooltip ("Open that version as a separate session next to this one.");
                branchButton.setTooltip ("Save the mix as it is now as a named branch you can switch back to.");
                lowEndButton.setTooltip ("Render the selected versions (Cmd-click to pick several) over the loop, or 20 s from the playhead, "
                                         "and compare their sub, bass and low mids.");

                abButton.onClick = [this] { toggleAB(); };
                restoreChannelsButton.onClick = [this] { restoreChannels(); };
                restoreAllButton.onClick = [this] { restoreAll(); };
                copyButton.onClick = [this] { openCopy(); };
                branchButton.onClick = [this] { makeBranch(); };
                lowEndButton.onClick = [this] { startLowEnd(); };
                selChanged.onClick = [this] { channels.selectChanged(); channelList.repaint(); };
                selAll.onClick = [this] { channels.setAll (true); channelList.repaint(); };
                selNone.onClick = [this] { channels.setAll (false); channelList.repaint(); };

                lowEnd.status = "Pick versions on the left (Cmd-click for several) and press Compare low end.";
                ctx.session.addChangeListener (this);
                reload();
                setSize (1200, 940);
            }

            ~TimeMachineComponent() override
            {
                ctx.session.removeChangeListener (this);
                stopThread (4000);
                cancelLowEnd = true;
            }

            void endAudition()
            {
                if (! auditioning) return;
                String error;
                ctx.session.applyMix (checkpointFile(), auditionChannels, error);
                auditioning = false;
                ctx.showMessage ("Back to the current mix.");
            }

            void stopAB()
            {
                endAudition();
                updateAbText();
                repaint();
            }

            void paint (Graphics& g) override
            {
                g.fillAll (theme::bg);
                auto header = getLocalBounds().removeFromTop (54);
                g.setColour (theme::panel);
                g.fillRect (header);
                g.setColour (theme::line);
                g.drawHorizontalLine (53, 0.0f, (float) getWidth());
                g.setColour (theme::text);
                g.setFont (theme::ui (17.0f, true));
                g.drawText ("Mix Time Machine", 18, 8, 400, 22, Justification::centredLeft);
                g.setColour (theme::dim);
                g.setFont (theme::ui (11.5f));
                g.drawText ("Every save, a snapshot every 10 minutes of work, and your branches. Old ones are thinned "
                            "(hourly for a week, then daily), never just dropped.", 18, 30, getWidth() - 40, 16, Justification::centredLeft, true);

                g.setColour (theme::dim);
                g.setFont (theme::ui (10.0f, true));
                g.drawText ("VERSIONS", versionList.getX(), versionList.getY() - 18, 200, 14, Justification::centredLeft);
                g.drawText ("FILM STRIP  -  drag across it to scrub, arrow keys to step, right-click a frame to compare from there (A)",
                            stripView.getX(), stripView.getY() - 18, stripView.getWidth(), 14, Justification::centredLeft, true);
                g.drawText (selectedTitle(), changes.getX(), changes.getY() - 18, changes.getWidth(), 14, Justification::centredLeft, true);
                g.drawText ("CHANNELS TO HEAR / RESTORE", channelList.getX(), channelList.getY() - 18, 300, 14, Justification::centredLeft);

                if (auditioning)
                {
                    auto banner = getLocalBounds().removeFromTop (54).removeFromRight (360).reduced (12, 12);
                    g.setColour (theme::warn.withAlpha (0.2f));
                    g.fillRoundedRectangle (banner.toFloat(), 5.0f);
                    g.setColour (theme::warn);
                    g.drawRoundedRectangle (banner.toFloat(), 5.0f, 1.0f);
                    g.setFont (theme::ui (12.0f, true));
                    g.drawText (hearingB ? "You're hearing B: " + rowName (versionList.getSelectedRow())
                                         : "You're hearing A: " + rowName (markARow), banner, Justification::centred, true);
                }
            }

            void resized() override
            {
                auto r = getLocalBounds().withTrimmedTop (54).reduced (14, 10);
                r.removeFromTop (20);
                stripView.setBounds (r.removeFromTop (196));
                strip.setSize (jmax (strip.getWidth(), 100), stripView.getHeight() - 10);
                r.removeFromTop (14);
                auto left = r.removeFromLeft (400);
                left.removeFromTop (20);
                versionList.setBounds (left);
                r.removeFromLeft (14);

                auto bottom = r.removeFromBottom (200);
                lowEnd.setBounds (bottom.withTrimmedTop (10));

                r.removeFromTop (20);
                auto buttons = r.removeFromBottom (34);
                auto bw = (buttons.getWidth() - 6 * 6) / 7;
                for (auto* b : { &abButton, &stopButton, &restoreChannelsButton, &restoreAllButton, &copyButton, &branchButton, &lowEndButton })
                {
                    b->setBounds (buttons.removeFromLeft (bw));
                    buttons.removeFromLeft (6);
                }
                r.removeFromBottom (8);

                auto chans = r.removeFromRight (260);
                auto sel = chans.removeFromBottom (26);
                selChanged.setBounds (sel.removeFromLeft (100));
                sel.removeFromLeft (4);
                selAll.setBounds (sel.removeFromLeft (60));
                sel.removeFromLeft (4);
                selNone.setBounds (sel.removeFromLeft (60));
                chans.removeFromBottom (6);
                channelList.setBounds (chans);
                r.removeFromRight (12);
                changes.setBounds (r);
            }

        private:
            //== Version list ====================================================
            int getNumRows() override { return versions.size() + 1; }   // row 0: now

            void paintListBoxItem (int row, Graphics& g, int w, int h, bool selected) override
            {
                auto r = Rectangle<int> (0, 0, w, h).reduced (6, 3);
                g.setColour (selected ? theme::accent.withAlpha (0.18f) : theme::raised.withAlpha (row % 2 ? 0.5f : 0.8f));
                g.fillRoundedRectangle (r.toFloat(), 5.0f);
                if (selected)
                {
                    g.setColour (theme::accent);
                    g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 5.0f, 1.0f);
                }
                r.reduce (10, 4);

                // Timeline dot and line
                auto dotX = r.getX() + 4;
                g.setColour (theme::line);
                g.drawVerticalLine (dotX, 0.0f, (float) h);
                auto colour = row == 0 ? theme::text : kindColour (versions[row - 1].kind);
                g.setColour (colour);
                g.fillEllipse ((float) dotX - 4.0f, (float) r.getY() + 4.0f, 8.0f, 8.0f);
                r.removeFromLeft (18);

                auto top = r.removeFromTop (16);
                g.setFont (theme::ui (12.5f, true));
                g.setColour (theme::text);
                if (row == 0)
                {
                    g.drawText ("Now", top, Justification::centredLeft);
                    g.setColour (theme::dim);
                    g.setFont (theme::ui (11.0f));
                    g.drawText ("The mix as it is", r, Justification::topLeft, true);
                    return;
                }

                auto v = versions[row - 1];
                g.drawText (describeAge (v.time, Time::getCurrentTime()), top.removeFromLeft (150), Justification::centredLeft, true);
                g.setColour (colour);
                g.setFont (theme::ui (9.0f, true));
                g.drawText (kindLabel (v), top, Justification::centredRight, true);

                g.setColour (theme::dim);
                g.setFont (theme::ui (11.0f));
                auto summary = summaries.count (v.file.getFullPathName()) ? summaries[v.file.getFullPathName()] : String ("Reading...");
                g.drawText (summary, r, Justification::topLeft, true);
            }

            void selectedRowsChanged (int) override
            {
                auto row = versionList.getSelectedRow();
                strip.selected = strip.markB = row >= 0 ? rowToFrame (row) : -1;
                if (row >= 0) strip.reveal (strip.selected);
                strip.repaint();
                if (auditioning && hearingB && row >= 0)
                {
                    String error;   // B follows the frame you scrub to
                    ctx.session.applyMix (fileOfRow (row), auditionChannels, error);
                    if (error.isNotEmpty()) ctx.showMessage (error);
                }
                showSelected();
                updateAbText();
                repaint();
            }

            //== Film strip ======================================================
            int frameToRow (int frame) const   { return frame >= versions.size() ? 0 : versions.size() - frame; }
            int rowToFrame (int row) const     { return row <= 0 ? versions.size() : versions.size() - row; }
            File fileOfRow (int row) const     { return row <= 0 ? checkpointFile() : versions[row - 1].file; }
            String rowName (int row) const
            {
                if (row <= 0) return "now";
                return describeAge (versions[row - 1].time, Time::getCurrentTime());
            }
            void rebuildFrames()
            {
                std::vector<FilmStrip::Frame> frames;
                auto now = Time::getCurrentTime();
                for (int i = versions.size() - 1; i >= 0; --i)
                {
                    auto& v = versions.getReference (i);
                    FilmStrip::Frame f;
                    auto sameDay = v.time.toString (true, false) == now.toString (true, false);
                    f.title = (sameDay ? String ("Today ") : v.time.formatted ("%d %b ")) + v.time.formatted ("%H:%M");
                    f.badge = kindLabel (v);
                    f.badgeColour = kindColour (v.kind);
                    if (auto it = summaries.find (v.file.getFullPathName()); it != summaries.end()) f.caption = it->second;
                    f.mix = (size_t) i < frameMixes.size() ? &frameMixes[(size_t) i] : nullptr;
                    frames.push_back (f);
                }
                FilmStrip::Frame nowFrame;
                nowFrame.title = "Now";
                nowFrame.badge = "THE MIX AS IT IS";
                nowFrame.badgeColour = theme::text;
                nowFrame.caption = "Where you are";
                nowFrame.mix = nowMix.empty() ? nullptr : &nowMix;
                nowFrame.isNow = true;
                frames.push_back (nowFrame);
                auto first = strip.frames.empty();
                strip.setFrames (std::move (frames));
                strip.markA = rowToFrame (markARow);
                auto row = versionList.getSelectedRow();
                strip.selected = strip.markB = row >= 0 ? rowToFrame (row) : -1;
                if (first) stripView.setViewPosition (jmax (0, strip.getWidth() - stripView.getWidth()), 0);
            }
            void updateAbText()
            {
                if (! auditioning)
                    abButton.setButtonText (markARow == 0 ? "A/B: hear B" : "A/B: start");
                else
                    abButton.setButtonText (hearingB ? "Hearing B: switch to A" : "Hearing A: switch to B");
                abButton.setToggleState (auditioning, dontSendNotification);
                stopButton.setEnabled (auditioning);
            }

            //== Channels ========================================================
            struct Channels : public ListBoxModel
            {
                struct Row { String id, name; bool ticked = false, changed = false; };
                std::vector<Row> rows;
                int getNumRows() override { return (int) rows.size(); }
                void paintListBoxItem (int row, Graphics& g, int w, int h, bool) override
                {
                    if (! isPositiveAndBelow (row, (int) rows.size())) return;
                    auto& r = rows[(size_t) row];
                    auto box = Rectangle<float> (8.0f, (float) h * 0.5f - 7.0f, 14.0f, 14.0f);
                    g.setColour (r.ticked ? theme::accent : theme::raised);
                    g.fillRoundedRectangle (box, 3.0f);
                    g.setColour (r.ticked ? theme::accent.brighter (0.3f) : theme::line.brighter (0.2f));
                    g.drawRoundedRectangle (box, 3.0f, 1.0f);
                    if (r.ticked)
                    {
                        Path tick;
                        tick.startNewSubPath (box.getX() + 3.0f, box.getCentreY());
                        tick.lineTo (box.getX() + 6.0f, box.getBottom() - 3.5f);
                        tick.lineTo (box.getRight() - 3.0f, box.getY() + 3.5f);
                        g.setColour (Colours::white);
                        g.strokePath (tick, PathStrokeType (1.8f));
                    }
                    g.setColour (r.changed ? theme::text : theme::dim);
                    g.setFont (theme::ui (12.0f, r.changed));
                    g.drawText (r.name, 30, 0, w - 90, h, Justification::centredLeft, true);
                    if (r.changed)
                    {
                        g.setColour (theme::warn);
                        g.setFont (theme::ui (9.0f, true));
                        g.drawText ("CHANGED", w - 64, 0, 58, h, Justification::centredRight);
                    }
                }
                void listBoxItemClicked (int row, const MouseEvent&) override
                {
                    if (isPositiveAndBelow (row, (int) rows.size()))
                        rows[(size_t) row].ticked = ! rows[(size_t) row].ticked;
                }
                void setAll (bool on)   { for (auto& r : rows) r.ticked = on; }
                void selectChanged()    { for (auto& r : rows) r.ticked = r.changed; }
                StringArray ticked() const { StringArray s; for (auto& r : rows) if (r.ticked) s.add (r.id); return s; }
            };

            //== Actions =========================================================
            File checkpointFile() const
            {
                return ctx.session.backupsFolderFor (ctx.session.getFile()).getChildFile (".timemachine-now.mixchive");
            }

            const Version* selectedVersion() const
            {
                auto row = versionList.getSelectedRow();
                return row >= 1 && row - 1 < versions.size() ? &versions.getReference (row - 1) : nullptr;
            }

            String selectedTitle() const
            {
                if (auto* v = selectedVersion())
                    return "GOING BACK TO " + describeAge (v->time, Time::getCurrentTime()).toUpperCase() + " WOULD CHANGE";
                return "PICK A VERSION";
            }

            void showSelected()
            {
                repaint();
                auto* v = selectedVersion();
                for (auto* b : { &abButton, &restoreChannelsButton, &restoreAllButton, &copyButton })
                    b->setEnabled (v != nullptr);
                if (v == nullptr)
                {
                    changes.setText ("Pick a version on the left to see what's different from now.\n\n"
                                     "Then: A/B to hear it on the ticked channels, restore only those channels "
                                     "(say, just the vocal processing), or the whole version.", false);
                    channels.rows.clear();
                    channelList.updateContent();
                    return;
                }

                auto then = SessionController::readMix (v->file);
                auto now = ctx.session.currentMix();
                auto lines = ctx.session.describeChanges (now, then);
                changes.setText (lines.isEmpty() ? String ("Same mix as now (only audio, clips or automation may differ).")
                                                 : "- " + lines.joinIntoString ("\n- "), false);

                auto changedIds = StringArray();
                for (auto& ch : then)
                    if (! ctx.session.describeChanges (now, then, StringArray (ch.id)).isEmpty())
                        changedIds.add (ch.id);

                channels.rows.clear();
                for (auto& ch : then)
                {
                    bool exists = std::any_of (now.begin(), now.end(), [&] (auto& c) { return c.id == ch.id; });
                    if (! exists) continue;   // a track that's gone can't be restored channel by channel
                    channels.rows.push_back ({ ch.id, ch.name, changedIds.contains (ch.id), changedIds.contains (ch.id) });
                }
                channelList.updateContent();
                channelList.repaint();
            }

            void toggleAB()
            {
                auto* v = selectedVersion();
                if (v == nullptr) return;
                String error;
                if (! auditioning)
                {
                    auditionChannels = channels.ticked();
                    if (auditionChannels.isEmpty()) { ctx.showMessage ("Tick the channels to compare first."); return; }
                    if (! ctx.session.writeCheckpoint (checkpointFile(), error)) { ctx.showMessage (error); return; }
                    ctx.session.applyMix (v->file, auditionChannels, error);
                    auditioning = true;
                    hearingB = true;
                    ctx.showMessage (error.isNotEmpty() ? error : "Hearing B (" + describeAge (v->time, Time::getCurrentTime())
                                                                 + ") on " + String (auditionChannels.size()) + " channel(s). Click again for A.");
                }
                else
                {
                    hearingB = ! hearingB;
                    ctx.session.applyMix (fileOfRow (hearingB ? versionList.getSelectedRow() : markARow), auditionChannels, error);
                    if (error.isNotEmpty()) ctx.showMessage (error);
                }
                updateAbText();
                repaint();
            }

            void restoreChannels()
            {
                auto* v = selectedVersion();
                if (v == nullptr) return;
                auto ids = channels.ticked();
                if (ids.isEmpty()) { ctx.showMessage ("Tick the channels to restore first."); return; }
                auto file = v->file;
                auto when = describeAge (v->time, Time::getCurrentTime());
                endAudition();
                ctx.session.takeSnapshot ("(before restore)");
                String error;
                ctx.session.applyMix (file, ids, error);
                ctx.showMessage (error.isNotEmpty() ? error : "Restored " + String (ids.size()) + " channel(s) to the mix from "
                                                              + when + ". Cmd+Z undoes it.");
                reload();
            }

            void restoreAll()
            {
                auto* v = selectedVersion();
                if (v == nullptr) return;
                auto file = v->file;
                endAudition();
                String error;
                if (ctx.session.restoreVersion (file, error)) ctx.showMessage ("Restored. What was there is kept as a version.");
                else                                          ctx.showMessage (error);
                reload();
            }

            void openCopy()
            {
                auto* v = selectedVersion();
                if (v == nullptr) return;
                auto file = v->file;
                endAudition();
                String error;
                ctx.showMessage (ctx.session.openVersionAsCopy (file, error) ? "Opened that version as a copy." : error);
                reload();
            }

            void makeBranch()
            {
                auto* w = new AlertWindow ("New branch", "Keeps the mix as it is now under a name, e.g. \"brighter vocal\" or "
                                                         "\"for the label\". Switch to it any time from this list. The audio is shared, not copied.",
                                           MessageBoxIconType::NoIcon);
                w->addTextEditor ("name", "", "Branch name:");
                w->addButton ("Make branch", 1, KeyPress (KeyPress::returnKey));
                w->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
                w->enterModalState (true, ModalCallbackFunction::create ([this, w] (int r)
                {
                    if (r != 1) return;
                    String error;
                    if (ctx.session.makeBranch (w->getTextEditorContents ("name"), error))
                    {
                        ctx.showMessage ("Branch \"" + w->getTextEditorContents ("name").trim() + "\" saved.");
                        reload();
                    }
                    else ctx.showMessage (error);
                }), true);
            }

            //== Low end =========================================================
            void startLowEnd()
            {
                if (lowEndRunning) { cancelLowEnd = true; return; }

                std::vector<std::pair<String, File>> jobs;
                auto rows = versionList.getSelectedRows();
                for (int i = rows.size(); --i >= 0;)   // oldest first
                {
                    auto row = rows[i];
                    if (row == 0) continue;
                    if (auto* v = row - 1 < versions.size() ? &versions.getReference (row - 1) : nullptr)
                        jobs.push_back ({ v->kind == Version::Kind::branch ? v->branchName : describeAge (v->time, Time::getCurrentTime()), v->file });
                }
                std::sort (jobs.begin(), jobs.end(), [] (auto& a, auto& b) { return a.second.getLastModificationTime() < b.second.getLastModificationTime(); });
                if (jobs.size() > 24) jobs.erase (jobs.begin(), jobs.end() - 24);

                String error;
                if (! ctx.session.writeCheckpoint (checkpointFile(), error)) { ctx.showMessage (error); return; }
                jobs.push_back ({ "now", checkpointFile() });

                auto& transport = ctx.session.getEdit().getTransport();
                auto loop = transport.getLoopRange();
                te::TimeRange range = transport.looping.get() && loop.getLength().inSeconds() > 2.0
                                        ? loop
                                        : te::TimeRange (transport.getPosition(), te::TimeDuration::fromSeconds (20.0));

                lowEnd.points.clear();
                lowEndJobs = jobs;
                lowEndRange = range;
                lowEndRunning = true;
                cancelLowEnd = false;
                lowEndButton.setButtonText ("Stop");
                runNextLowEnd (0);
            }

            void runNextLowEnd (size_t index)
            {
                if (cancelLowEnd || index >= lowEndJobs.size())
                {
                    lowEndRunning = false;
                    lowEndButton.setButtonText ("Compare low end");
                    lowEnd.status = cancelLowEnd ? "Stopped." : "Levels in dBFS over " + String (lowEndRange.getStart().inSeconds(), 1) + "-"
                                                                + String (lowEndRange.getEnd().inSeconds(), 1) + " s. Flat lines: the low end didn't change.";
                    lowEnd.repaint();
                    return;
                }
                lowEnd.status = "Rendering " + String ((int) index + 1) + " of " + String ((int) lowEndJobs.size()) + " (" + lowEndJobs[index].first + ")...";
                lowEnd.repaint();

                // Let the status paint before the (blocking) render of this version.
                // The render starts from a message, not from the timer itself: it keeps messages going,
                // and a timer that hasn't returned yet would start it again and again (a crash).
                Timer::callAfterDelay (30, [safe = SafePointer<TimeMachineComponent> (this), index]
                {
                    MessageManager::callAsync ([safe, index]
                    {
                        if (safe == nullptr || index >= safe->lowEndJobs.size()) return;
                        String error;
                        auto le = safe->ctx.session.lowEndOfVersion (safe->lowEndJobs[index].second, safe->lowEndRange, error);
                        if (safe == nullptr) return;   // closed meanwhile
                        if (le) safe->lowEnd.points.push_back ({ safe->lowEndJobs[index].first, *le });
                        else    safe->ctx.showMessage (error);
                        safe->runNextLowEnd (index + 1);
                    });
                });
            }

            //== Loading =========================================================
            void reload()
            {
                stopThread (4000);
                versions.clear();
                for (auto& v : ctx.session.listVersions())
                    if (v.kind != Version::Kind::autosave || v.file.existsAsFile())
                        versions.add (v);
                summaries.clear();
                frameMixes.clear();
                if (markARow > versions.size()) markARow = 0;
                versionList.updateContent();
                versionList.repaint();
                rebuildFrames();
                showSelected();
                startThread();
            }

            // Reads every version's mix in the background, then describes each against the one before it.
            void run() override
            {
                auto list = versions;
                auto mixes = std::make_shared<std::vector<MixState>>();
                for (auto& v : list)
                {
                    if (threadShouldExit()) return;
                    mixes->push_back (SessionController::readMix (v.file));
                }
                MessageManager::callAsync ([safe = SafePointer<TimeMachineComponent> (this), list, mixes]
                {
                    if (safe == nullptr) return;
                    for (int i = 0; i < list.size(); ++i)
                    {
                        String text;
                        if (i + 1 < list.size())
                        {
                            auto lines = safe->ctx.session.describeChanges ((*mixes)[(size_t) i + 1], (*mixes)[(size_t) i]);
                            text = lines.isEmpty() ? String ("No mix changes") : lines[0] + (lines.size() > 1 ? "  (+" + String (lines.size() - 1) + " more)" : String());
                        }
                        else text = "Oldest version kept";
                        safe->summaries[list[i].file.getFullPathName()] = text;
                    }
                    safe->frameMixes = *mixes;
                    safe->nowMix = safe->ctx.session.currentMix();
                    safe->rebuildFrames();
                    safe->versionList.repaint();
                });
            }

            void changeListenerCallback (ChangeBroadcaster*) override {}

        public:
            // For the preview: read every version now instead of on the reader thread, then pick B and A.
            void loadNowForPreview (int rowB, int rowA)
            {
                stopThread (4000);
                frameMixes.clear();
                for (auto& v : versions) frameMixes.push_back (SessionController::readMix (v.file));
                nowMix = ctx.session.currentMix();
                markARow = rowA;
                rebuildFrames();
                versionList.selectRow (rowB);
                stripView.setViewPosition (jmax (0, strip.getWidth() - stripView.getWidth()), 0);
            }
        private:

            AppContext& ctx;
            Array<Version> versions;
            std::map<String, String> summaries;
            ListBox versionList, channelList;
            Channels channels;
            TextEditor changes;
            TextButton abButton { "A/B: hear it" }, restoreChannelsButton { "Restore ticked channels" }, restoreAllButton { "Restore whole version" },
                       copyButton { "Open as a copy" }, branchButton { "New branch..." }, lowEndButton { "Compare low end" },
                       selChanged { "Changed ones" }, selAll { "All" }, selNone { "None" };
            LowEndChart lowEnd;
            TextButton stopButton { "Back to now" };
            FilmStrip strip;
            Viewport stripView;
            std::vector<MixState> frameMixes;   // same order as versions (newest first)
            MixState nowMix;
            int markARow = 0;                    // A: now, unless you picked a frame
            bool hearingB = true;
            bool auditioning = false, lowEndRunning = false, cancelLowEnd = false;
            StringArray auditionChannels;
            std::vector<std::pair<String, File>> lowEndJobs;
            te::TimeRange lowEndRange;
        };

        struct TimeMachineWindow : public FittedWindow
        {
            explicit TimeMachineWindow (AppContext& ctx)
                : FittedWindow ("Mix Time Machine", theme::bg, DocumentWindow::closeButton | DocumentWindow::minimiseButton)
            {
                setUsingNativeTitleBar (true);
                content = new TimeMachineComponent (ctx);
                setContentOwned (content, true);
                setResizable (true, false);
                fitToScreen ({ getWidth(), getHeight() }, { 1000, 820 }, { 1000, 820 }, { 4000, 2400 });
                setVisible (true);
            }
            void closeButtonPressed() override;
            TimeMachineComponent* content = nullptr;
        };

        std::unique_ptr<TimeMachineWindow>& window() { static std::unique_ptr<TimeMachineWindow> w; return w; }

        void TimeMachineWindow::closeButtonPressed()
        {
            MessageManager::callAsync ([] { closeTimeMachine(); });
        }
    }

    void showTimeMachine (AppContext& ctx)
    {
        if (window() == nullptr)
            window() = std::make_unique<TimeMachineWindow> (ctx);
        window()->toFront (true);
    }

    Image renderTimeMachinePreview (AppContext& ctx, int width, int height)
    {
        TimeMachineComponent c (ctx);
        c.setSize (width, height);
        c.loadNowForPreview (2, 0);
        return c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f);
    }

    void closeTimeMachine()
    {
        if (auto& w = window())
        {
            w->content->endAudition();
            w.reset();
        }
    }
}
