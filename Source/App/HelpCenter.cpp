#include "FitWindow.h"
#include "HelpCenter.h"
#include "Theme.h"
#include "KordLogo.h"

namespace mixchive::help
{
    using namespace juce;

    namespace
    {
        //======================================================================
        // The content. Keys are written like "Cmd+Shift+R"; several ways are split by " / ".
        // Lower-case words (drag, click, right-click, double-click) are mouse actions.
        struct Row      { const char* keys; const char* what; };
        struct Group    { const char* title; uint32 colour; std::vector<Row> rows; };

        const std::vector<Group>& shortcutGroups()
        {
            static const std::vector<Group> groups {
                { "Transport", 0xff59b8ff, {
                    { "Space", "Play / stop (back to where you started)" },
                    { "Option+R", "Record (arms REC if nothing is armed)" },
                    { "Return", "Go to the start" },
                    { "L", "Loop on/off (loop + record = takes)" },
                    { "right-drag ruler", "Set a loop; if there is one, move its nearest end (Shift: new loop)" },
                    { "double-click loop", "Remove the loop" },
                    { "Shift+drag ruler", "Set the loop / punch range" },
                    { "drag tempo", "Change the BPM (Shift: 0.1 steps)" },
                    { "click counter", "Bars|beats or minutes:seconds" },
                } },
                { "Editing", 0xff5ee68a, {
                    { "Cmd+Z / Cmd+Shift+Z", "Undo / redo" },
                    { "Cmd+E", "Split at the playhead" },
                    { "Cmd+D", "Duplicate the selection" },
                    { "Cmd+C / Cmd+V", "Copy clips / paste them at the playhead" },
                    { "Cmd+M", "Mute / unmute the selected clips" },
                    { "Cmd+A / Esc", "Select all / clear the selection" },
                    { "Backspace", "Delete the selection or an automation point" },
                    { "Shift+Left / Shift+Right", "Nudge clips one grid step (add Option: 10 ms)" },
                    { "Shift+Up / Shift+Down", "Move clips to the track above / below" },
                    { "Shift+drag clip", "Drag a copy" },
                    { "Option+drag", "Move freely, ignoring the grid" },
                    { "Cmd+scroll / Shift+scroll", "Zoom / scroll sideways" },
                    { "C / V", "Cut tool / pointer" },
                } },
                { "Takes and comping", 0xffffb84d, {
                    { "[ / ]", "Previous / next take at the playhead" },
                    { "click a take", "Use that piece of the take" },
                    { "drag across a take", "Use the take for just that stretch" },
                    { "Cmd+C / Cmd+V", "Copy a take piece / paste it on a track in time" },
                    { "Cmd+Shift+V", "Paste the take piece at the playhead" },
                    { "K / Return / Esc", "Keep the take playing in a shootout" },
                    { "Cmd+Shift+R", "Keep what you just sang (even when not recording)" },
                } },
                { "Mixing and plugins", 0xffb98cff, {
                    { "Cmd+Shift+A", "Automate the last knob you touched" },
                    { "drag a plugin to a slot", "Move it there with its settings" },
                    { "Option+drag a plugin", "Duplicate it to that slot" },
                    { "Cmd+C / Cmd+V", "Copy / paste the plugin under the mouse" },
                    { "Cmd+D", "Duplicate the plugin under the mouse" },
                    { "Backspace", "Remove the plugin under the mouse" },
                    { "drag a knob", "Change it (the scroll wheel never does)" },
                    { "double-click a knob", "Back to its default" },
                    { "Cmd+click a knob", "Type a value (KORD plugins)" },
                } },
                { "Song", 0xffff6b6b, {
                    { "M", "Section marker at the playhead" },
                    { "right-click a section", "Loop, copy, move or delete it with everything in it" },
                    { "right-click ruler", "Add a note to the timeline" },
                    { "Cmd+L", "Lyrics" },
                    { "T", "Pin the next lyric line while it plays" },
                    { "Cmd+Shift+K", "Song checklist" },
                } },
                { "Windows and files", 0xff5ad1c8, {
                    { "Cmd+1 / Cmd+2 / Cmd+=", "Edit / Mix / switch" },
                    { "X", "Mixer under the playlist" },
                    { "Cmd+B", "Bounce the mix" },
                    { "Cmd+Shift+B", "Capture (a vertical video of KORD playing your song)" },
                    { "Cmd+S / Cmd+Shift+S / Cmd+O", "Save / save as / open" },
                    { "Cmd+Option+T", "New track" },
                    { "Cmd+,", "Audio preferences" },
                    { "?", "This guide" },
                } },
            };
            return groups;
        }

        struct Feature  { const char* name; const char* what; const char* where; };
        struct Area     { const char* title; uint32 colour; std::vector<Feature> items; };

        const std::vector<Area>& featureAreas()
        {
            static const std::vector<Area> areas {
                { "Recording", 0xffff6b6b, {
                    { "Hear yourself", "Your mic through the track's plugins while it's armed", "I button on a track (right-click for Auto / Always / Off)" },
                    { "REC track", "Remove it when you don't record; add it back any time", "Right-click REC, and + Track" },
                    { "Loop takes", "Loop a line and every pass lands on its own take lane", "Loop on (L), arm REC, record" },
                    { "Take lanes", "Newest take plays, the rest are muted; M, S and Use per lane", "Under the REC track after a loop recording" },
                    { "Take shootout", "Each pass plays the next take; press K on the one you want", "Take lane menu (the arrow on a lane)" },
                    { "Take scores", "Rates every take per line on pitch, timing, level and noise", "Take lane menu: Score the takes" },
                    { "Split at phrases", "Cuts all takes at the breaths, so you comp line by line", "Take lane menu" },
                    { "Flatten the comp", "Your comp as one clean clip on a vocal track", "Take lane menu: Flatten the comp to" },
                    { "Keep what you just sang", "The last 30 s of mic input, even when not recording", "Cmd+Shift+R" },
                    { "Tracking Mode", "Small buffer, slow plugins off, doubles and adlibs rest, same volume", "TRACKING in the transport" },
                    { "Input level check", "Sing for 8 s and it tells you how to set your gain knob", "Record options menu" },
                    { "Booth remote", "Lyrics, record and redo-this-line on the artist's phone", "Session menu: Booth remote" },
                } },
                { "Vocal editing", 0xffffb84d, {
                    { "Strip silence", "Removes long empty parts, keeps room around phrases", "Right-click a clip" },
                    { "Even out the level", "Clip gain per phrase before your compressor", "Right-click a clip" },
                    { "Align to the lead", "Lines a double or adlib up with the lead, word by word", "Right-click a clip" },
                    { "Adlib assistant", "Cuts a long adlib pass and spreads it over your adlib tracks", "Right-click a clip" },
                    { "Doubles and harmonies", "A tight double, or a harmony a 3rd or 5th in key", "Right-click a clip" },
                    { "Reverse reverb", "The first word, reversed through a reverb, swells into the line", "Special in the playlist bar" },
                    { "Stutter", "Repeats a slice in time; place it or drag it into the playlist", "Special in the playlist bar" },
                    { "Tape stop", "The vocal slows down like a record switched off, or spins up", "Special in the playlist bar" },
                    { "Delay throw", "One word echoes out in time", "Special in the playlist bar" },
                    { "Vocal riser and Impact", "A word that builds into the hook, or booms down from it", "Special in the playlist bar" },
                    { "Vocal chops", "Play a line on 8 pads (A S D F G H J K) in the song's key", "Special in the playlist bar" },
                    { "Formant, Freeze pad, Telephone", "Deeper or smaller voice, a held pad, lo-fi lines", "Special in the playlist bar" },
                    { "Pitch editor", "See and fix the notes of a vocal", "Right-click a clip" },
                } },
                { "Mixing", 0xffb98cff, {
                    { "KORD plugins", "KORD's own EQ and more, made to match KORD", "Plugin browser, maker KORD" },
                    { "Order of the sends", "Delay into reverb or reverb into delay: drag one send above the other", "Sends on a mixer strip (right-click for side by side)" },
                    { "BYP", "Every plugin on a channel off, and back on the way it was", "Top right of a strip on the Mix tab" },
                    { "Bounce", "Your own file name, and WAV, MP3 and M4A in one go", "Cmd+B" },
                    { "Chains", "Your vocal chain on any track in one go", "Right-click a mixer strip" },
                    { "Automation presets", "Wobble, ramps, gates, pumps... at any length", "Automate button in the playlist bar" },
                    { "Automate last tweaked", "A lane for the knob you just touched", "Cmd+Shift+A" },
                    { "VOCAL meter", "Says if the lead vocal is buried, sitting well or too loud", "Toolbar" },
                    { "Clip guard", "A safety limiter on the master with a warning when it clips", "Master tab" },
                    { "Reference A/B", "Switch between your mix and a reference song", "Master tab" },
                    { "Capture", "A vertical video of KORD playing your song, for Instagram, TikTok and Shorts. Crop leaves out the tracks you don't want to show. On a Mac it can film you with the laptop's camera too", "Capture in the playlist bar" },
                } },
                { "Song and writing", 0xff5ee68a, {
                    { "Lyrics", "Pin lines to the song; the current line shows big", "Cmd+L" },
                    { "Rhymes", "Rhymes for the word you're typing, plus syllable counts", "Lyrics, Write mode" },
                    { "Sections", "Intro, Verse, Hook... move or copy whole sections", "M, and the SECTIONS strip" },
                    { "Timeline notes", "\"Redo this line\" pinned to a spot", "Right-click the ruler" },
                    { "Song checklist", "What's left, ticked off as you go", "Cmd+Shift+K" },
                    { "Tap tempo", "Tap along to set the BPM", "TAP in the counter" },
                } },
                { "Sessions and sharing", 0xff59b8ff, {
                    { "Start screen", "Templates and recent sessions", "Click the KORD logo" },
                    { "Import stems", "Sorts, checks, lines up and routes an artist's files", "Import stems, next to the session name" },
                    { "Project folders", "Every song in its own folder with its audio", "Saving does it" },
                    { "Version history", "A snapshot every 10 minutes", "Session menu" },
                    { "Mix Time Machine", "Go back days, compare mixes, branches", "Session menu" },
                    { "Listen links", "The artist listens on their phone and comments", "Session menu: Share a listen link" },
                } },
                { "Listening", 0xff5ad1c8, {
                    { "Perception", "Loudness, harshness, brightness and more over the whole song", "Perception in the playlist bar" },
                    { "Psychoacoustic Zoom", "The same, for one clip", "Right-click a clip" },
                    { "Ear-break reminder", "Suggests a break after long, loud sessions", "Session menu" },
                } },
            };
            return areas;
        }

        //======================================================================
        String keySymbol (const String& token)
        {
           #if JUCE_MAC
            if (token == "Cmd")    return String::charToString (0x2318);
            if (token == "Shift")  return String::charToString (0x21E7);
            if (token == "Option") return String::charToString (0x2325);
            if (token == "Ctrl")   return String::charToString (0x2303);
           #else
            if (token == "Cmd")    return "Ctrl";
            if (token == "Option") return "Alt";
           #endif
            if (token == "Left")   return String::charToString (0x2190);
            if (token == "Right")  return String::charToString (0x2192);
            if (token == "Up")     return String::charToString (0x2191);
            if (token == "Down")   return String::charToString (0x2193);
            if (token == "Return") return "Return";
            return token;
        }

        // Draws "Cmd+Shift+R / Cmd+S" as keycaps; mouse actions as soft pills. Returns the width used.
        float drawKeys (Graphics& g, const String& spec, Rectangle<float> area, bool measureOnly = false)
        {
            float x = area.getX();
            auto h = 22.0f;
            auto y = area.getCentreY() - h * 0.5f;
            auto alternatives = StringArray::fromTokens (spec, "/", {});
            for (int a = 0; a < alternatives.size(); ++a)
            {
                auto alt = alternatives[a].trim();
                if (a > 0)
                {
                    if (! measureOnly) { g.setColour (theme::dim); g.setFont (theme::ui (11.0f)); g.drawText ("or", Rectangle<float> (x, y, 20.0f, h), Justification::centred); }
                    x += 22.0f;
                }
                // A mouse action ("right-drag ruler"): one pill, lower case.
                if (alt.isNotEmpty() && CharacterFunctions::isLowerCase (alt[0]))
                {
                    auto f = theme::ui (12.0f);
                    auto w = (float) GlyphArrangement::getStringWidthInt (f, alt) + 18.0f;
                    if (! measureOnly)
                    {
                        auto r = Rectangle<float> (x, y, w, h);
                        g.setColour (theme::accent.withAlpha (0.12f));
                        g.fillRoundedRectangle (r, h * 0.5f);
                        g.setColour (theme::accent.withAlpha (0.5f));
                        g.drawRoundedRectangle (r.reduced (0.5f), h * 0.5f, 1.0f);
                        g.setColour (theme::text);
                        g.setFont (f);
                        g.drawText (alt, r, Justification::centred);
                    }
                    x += w + 4.0f;
                    continue;
                }
                auto tokens = StringArray::fromTokens (alt, "+", {});
                if (alt.endsWith ("++")) { tokens.removeEmptyStrings(); tokens.add ("+"); }
                for (auto& t : tokens)
                {
                    t = t.trim();
                    if (t.isEmpty()) continue;
                    if (CharacterFunctions::isLowerCase (t[0]))
                    {
                        // A mouse action after a modifier: "Shift+drag clip"
                        auto f = theme::ui (12.0f);
                        auto w = (float) GlyphArrangement::getStringWidthInt (f, t) + 18.0f;
                        if (! measureOnly)
                        {
                            auto r = Rectangle<float> (x, y, w, h);
                            g.setColour (theme::accent.withAlpha (0.12f));
                            g.fillRoundedRectangle (r, h * 0.5f);
                            g.setColour (theme::accent.withAlpha (0.5f));
                            g.drawRoundedRectangle (r.reduced (0.5f), h * 0.5f, 1.0f);
                            g.setColour (theme::text);
                            g.setFont (f);
                            g.drawText (t, r, Justification::centred);
                        }
                        x += w + 4.0f;
                        continue;
                    }
                    auto label = keySymbol (t);
                    auto f = label.length() == 1 ? theme::ui (13.0f, true) : theme::ui (11.5f, true);
                    auto w = jmax (h, (float) GlyphArrangement::getStringWidthInt (f, label) + 14.0f);
                    if (! measureOnly)
                    {
                        auto r = Rectangle<float> (x, y, w, h);
                        g.setColour (Colours::black.withAlpha (0.6f));
                        g.fillRoundedRectangle (r.translated (0.0f, 2.0f), 5.0f);
                        g.setGradientFill (ColourGradient (theme::raised.brighter (0.22f), r.getX(), r.getY(), theme::raised.darker (0.1f), r.getX(), r.getBottom(), false));
                        g.fillRoundedRectangle (r, 5.0f);
                        g.setColour (Colours::white.withAlpha (0.12f));
                        g.drawRoundedRectangle (r.reduced (0.5f), 5.0f, 1.0f);
                        g.setColour (theme::text);
                        g.setFont (f);
                        g.drawText (label, r, Justification::centred);
                    }
                    x += w + 4.0f;
                }
            }
            return x - area.getX();
        }

        void drawCardBack (Graphics& g, Rectangle<float> r, Colour accent)
        {
            g.setGradientFill (ColourGradient (theme::panel.brighter (0.04f), r.getX(), r.getY(), theme::panel.darker (0.12f), r.getX(), r.getBottom(), false));
            g.fillRoundedRectangle (r, 10.0f);
            g.setColour (theme::line);
            g.drawRoundedRectangle (r.reduced (0.5f), 10.0f, 1.0f);
            g.setColour (accent);
            g.fillRoundedRectangle (r.getX() + 14.0f, r.getY() + 16.0f, 3.0f, 14.0f, 1.5f);
        }

        //======================================================================
        // One scrolling page of cards in two columns (masonry), filtered by the search text.
        class CardsPage : public Component
        {
        public:
            explicit CardsPage (bool features) : showFeatures (features), rowH (features ? 58 : 32) {}

            void setFilter (const String& f)  { filter = f.trim().toLowerCase(); layout(); repaint(); }

            void layout()
            {
                cards.clear();
                auto width = jmax (300, getParentWidth());
                auto colW = (width - 3 * gap) / 2;
                int colY[2] = { gap, gap };
                auto place = [&] (Card c, int rows)
                {
                    auto h = 52 + rows * rowH + 10;
                    auto col = colY[0] <= colY[1] ? 0 : 1;
                    c.area = { gap + col * (colW + gap), colY[col], colW, h };
                    colY[col] += h + gap;
                    cards.push_back (std::move (c));
                };
                if (showFeatures)
                {
                    for (auto& a : featureAreas())
                    {
                        Card c { a.title, Colour (a.colour), {}, {} };
                        for (auto& f : a.items)
                            if (matches (String (a.title) + " " + f.name + " " + f.what + " " + f.where))
                                c.features.push_back (&f);
                        if (! c.features.empty()) place (c, (int) c.features.size());
                    }
                }
                else
                {
                    for (auto& gr : shortcutGroups())
                    {
                        Card c { gr.title, Colour (gr.colour), {}, {} };
                        for (auto& r : gr.rows)
                            if (matches (String (gr.title) + " " + r.keys + " " + r.what))
                                c.rows.push_back (&r);
                        if (! c.rows.empty()) place (c, (int) c.rows.size());
                    }
                }
                setSize (width, jmax (colY[0], colY[1]) + gap);
            }

            void paint (Graphics& g) override
            {
                if (cards.empty())
                {
                    g.setColour (theme::dim);
                    g.setFont (theme::ui (15.0f));
                    g.drawText ("Nothing matches \"" + filter + "\"", getLocalBounds().withHeight (120), Justification::centred);
                    return;
                }
                for (auto& c : cards)
                {
                    auto r = c.area.toFloat();
                    drawCardBack (g, r, c.colour);
                    g.setColour (theme::text);
                    g.setFont (theme::ui (15.0f, true));
                    g.drawText (c.title, r.withTrimmedLeft (26.0f).withHeight (46.0f), Justification::centredLeft);
                    auto y = r.getY() + 50.0f;
                    if (showFeatures)
                    {
                        for (auto* f : c.features)
                        {
                            auto row = Rectangle<float> (r.getX() + 18.0f, y, r.getWidth() - 36.0f, (float) rowH);
                            g.setColour (theme::text);
                            g.setFont (theme::ui (13.5f, true));
                            g.drawText (f->name, row.withHeight (20.0f), Justification::centredLeft);
                            g.setColour (theme::dim);
                            g.setFont (theme::ui (12.5f));
                            g.drawText (f->what, row.withTrimmedTop (19.0f).withHeight (18.0f), Justification::centredLeft, true);
                            g.setColour (c.colour.withAlpha (0.9f));
                            g.setFont (theme::ui (11.5f));
                            g.drawText (String::charToString (0x2192) + "  " + f->where, row.withTrimmedTop (37.0f).withHeight (16.0f), Justification::centredLeft, true);
                            y += (float) rowH;
                        }
                    }
                    else
                    {
                        // One column edge per card, so the descriptions line up.
                        float split = 150.0f;
                        for (auto* row : c.rows)
                            split = jmax (split, drawKeys (g, row->keys, Rectangle<float> (0.0f, 0.0f, 1000.0f, (float) rowH), true) + 16.0f);
                        split = jmin (split, (r.getWidth() - 36.0f) * 0.55f);
                        for (auto* row : c.rows)
                        {
                            auto line = Rectangle<float> (r.getX() + 18.0f, y, r.getWidth() - 36.0f, (float) rowH);
                            drawKeys (g, row->keys, line.withWidth (split));
                            g.setColour (theme::dim);
                            g.setFont (theme::ui (13.0f));
                            g.drawFittedText (row->what, line.withTrimmedLeft (split).toNearestInt(), Justification::centredLeft, 2, 0.9f);
                            y += (float) rowH;
                        }
                    }
                }
            }

        private:
            struct Card
            {
                String title;
                Colour colour;
                std::vector<const Row*> rows;
                std::vector<const Feature*> features;
                Rectangle<int> area;
            };
            bool showFeatures;
            String filter;
            std::vector<Card> cards;
            const int gap = 14;
            const int rowH;

            bool matches (const String& text) const   { return filter.isEmpty() || text.toLowerCase().contains (filter); }

            void parentSizeChanged() override         { layout(); }
        };

        //======================================================================
        class GuideContent : public Component
        {
        public:
            GuideContent (int tab, std::function<void()> tour) : startTour (std::move (tour))
            {
                shortcuts.setFilter ({});
                for (auto* b : { &shortcutsTab, &featuresTab })
                {
                    b->setClickingTogglesState (false);
                    b->setColour (TextButton::buttonOnColourId, theme::accent.withAlpha (0.85f));
                    addAndMakeVisible (*b);
                }
                shortcutsTab.onClick = [this] { showTab (0); };
                featuresTab.onClick  = [this] { showTab (1); };
                tourButton.onClick = [this] { if (startTour) startTour(); };
                tourButton.setTooltip ("A one-minute walk through KORD's window");
                addAndMakeVisible (tourButton);

                search.setTextToShowWhenEmpty ("Search shortcuts and features", theme::dim);
                search.setColour (TextEditor::backgroundColourId, theme::raised);
                search.setColour (TextEditor::outlineColourId, theme::line);
                search.setColour (TextEditor::focusedOutlineColourId, theme::accent);
                search.setColour (TextEditor::textColourId, theme::text);
                search.setFont (theme::ui (14.0f));
                search.setIndents (12, 7);
                search.setComponentID ("search");
                search.onTextChange = [this] { shortcuts.setFilter (search.getText()); features.setFilter (search.getText()); };
                addAndMakeVisible (search);

                viewport.setScrollBarsShown (true, false);
                viewport.setScrollBarThickness (8);
                addAndMakeVisible (viewport);
                setSize (1000, 720);
                showTab (tab);
            }

            void paint (Graphics& g) override
            {
                g.fillAll (theme::bg);
                auto top = getLocalBounds().removeFromTop (64).toFloat();
                g.setGradientFill (ColourGradient (theme::raised.brighter (0.04f), 0.0f, 0.0f, theme::panel, 0.0f, top.getBottom(), false));
                g.fillRect (top);
                g.setColour (theme::line);
                g.drawHorizontalLine (63, 0.0f, (float) getWidth());
                auto logo = kordWordmark();
                if (logo.isValid())
                    g.drawImage (logo, Rectangle<float> (20.0f, 24.0f, 60.0f, 15.0f), RectanglePlacement::xLeft | RectanglePlacement::yMid | RectanglePlacement::onlyReduceInSize);
                g.setColour (theme::text);
                g.setFont (theme::ui (18.0f, true));
                g.drawText ("GUIDE", Rectangle<float> (92.0f, 0.0f, 100.0f, 64.0f), Justification::centredLeft);
            }

            void resized() override
            {
                auto r = getLocalBounds();
                auto top = r.removeFromTop (64).reduced (20, 15);
                top.removeFromLeft (170);
                shortcutsTab.setBounds (top.removeFromLeft (110));
                top.removeFromLeft (6);
                featuresTab.setBounds (top.removeFromLeft (110));
                tourButton.setBounds (top.removeFromRight (150));
                top.removeFromRight (12);
                search.setBounds (top.removeFromRight (jmin (300, top.getWidth() - 20)));
                viewport.setBounds (r.reduced (6, 4));
                current().layout();
            }

            bool keyPressed (const KeyPress& k) override
            {
                if (k == KeyPress::escapeKey)
                    if (auto* w = findParentComponentOfClass<DocumentWindow>()) { w->closeButtonPressed(); return true; }
                return false;
            }

        private:
            CardsPage shortcuts { false }, features { true };
            Viewport viewport;
            TextButton shortcutsTab { "Shortcuts" }, featuresTab { "Features" }, tourButton { "Take the tour" };
            TextEditor search;
            std::function<void()> startTour;
            int tabShown = 0;

            CardsPage& current() { return tabShown == 0 ? (CardsPage&) shortcuts : (CardsPage&) features; }

            void showTab (int t)
            {
                tabShown = t;
                shortcutsTab.setToggleState (t == 0, dontSendNotification);
                featuresTab.setToggleState (t == 1, dontSendNotification);
                viewport.setViewedComponent (&current(), false);
                current().layout();
                viewport.setViewPosition (0, 0);
            }
        };

        class GuideWindow : public FittedWindow
        {
        public:
            GuideWindow (int tab, std::function<void()> tour, const Component* around)
                : FittedWindow ("KORD Guide", theme::bg, DocumentWindow::closeButton, true)
            {
                setUsingNativeTitleBar (true);
                setContentOwned (new GuideContent (tab, std::move (tour)), true);
                setResizable (true, false);
                fitToScreen ({ getWidth(), getHeight() }, { 900, 600 }, { 760, 480 }, { 1800, 1400 }, around);
            }
            void closeButtonPressed() override  { setVisible (false); }
        };
    }

    Image renderGuide (int tab, int width, int height, const String& filter)
    {
        GuideContent content (tab, {});
        content.setSize (width, height);
        if (filter.isNotEmpty())
            if (auto* ed = dynamic_cast<TextEditor*> (content.findChildWithID ("search")))
                ed->setText (filter, true);
        return content.createComponentSnapshot (content.getLocalBounds(), true, 1.0f);
    }

    void showGuide (Component* centreAround, std::unique_ptr<DocumentWindow>& holder, int tab, std::function<void()> startTour)
    {
        // A new window each time, so it opens on the tab asked for.
        holder.reset();
        auto tourThenClose = [startTour, &holder]
        {
            if (holder != nullptr) holder->setVisible (false);
            if (startTour) startTour();
        };
        holder = std::make_unique<GuideWindow> (tab, tourThenClose, centreAround);
        holder->setVisible (true);
        holder->toFront (true);
    }

    //==========================================================================
    TourOverlay::TourOverlay (std::vector<TourStep> s, std::function<void()> onFinished)
        : steps (std::move (s)), finished (std::move (onFinished))
    {
        setWantsKeyboardFocus (true);
        setAlwaysOnTop (true);
        for (auto* b : { &back, &next, &skip })
            addAndMakeVisible (*b);
        next.setColour (TextButton::buttonColourId, theme::accent.withAlpha (0.9f));
        next.setColour (TextButton::textColourOffId, Colours::black);
        back.onClick = [this] { go (index - 1); };
        next.onClick = [this] { if (index + 1 >= (int) steps.size()) finish(); else go (index + 1); };
        skip.onClick = [this] { finish(); };
    }

    TourOverlay::~TourOverlay()   { stopTimer(); }

    void TourOverlay::parentSizeChanged()
    {
        if (auto* p = getParentComponent()) setBounds (p->getLocalBounds());
    }

    void TourOverlay::resized()
    {
        if (steps.empty() || getLocalBounds().isEmpty()) return;
        // Everything moved: put the highlight where its part is now, at once.
        stopTimer();
        holeFrom = holeTo = hole = targetOf (steps[(size_t) index]);
        back.setEnabled (index > 0);
        layoutCard();
        repaint();
    }

    Rectangle<float> TourOverlay::targetOf (const TourStep& step) const
    {
        auto area = step.target ? step.target() : Rectangle<int>();
        if (area.isEmpty())
            return getLocalBounds().toFloat().withSizeKeepingCentre (0.0f, 0.0f);   // no part to show: just the card
        return area.toFloat().expanded (8.0f).getIntersection (getLocalBounds().toFloat().reduced (3.0f));
    }

    StringArray TourOverlay::problems (size_t expectedSteps)
    {
        StringArray list;
        if (expectedSteps != 0 && steps.size() != expectedSteps)
            list.add (String ((int) steps.size()) + " steps instead of " + String ((int) expectedSteps));
        for (int i = 0; i < (int) steps.size(); ++i)
        {
            jumpTo (i);
            auto& step = steps[(size_t) i];
            if (! getLocalBounds().contains (card)) list.add (step.title + ": the card is outside the window");
            if (! step.target) continue;
            if (step.target().getWidth() < 40 || step.target().getHeight() < 18) list.add (step.title + ": nothing highlighted");
            if (! getLocalBounds().contains (step.target())) list.add (step.title + ": the highlight is outside the window");
            if (hole.getHeight() > 90.0f && i + 2 < (int) steps.size()) list.add (step.title + ": the highlight is too big");
            if (hole.intersects (card.toFloat())) list.add (step.title + ": the card covers what it explains");
        }
        return list;
    }

    void TourOverlay::go (int i)
    {
        if (steps.empty()) { finish(); return; }
        index = jlimit (0, (int) steps.size() - 1, i);
        auto& step = steps[(size_t) index];
        if (step.before) step.before();
        auto target = targetOf (step);
        holeFrom = hole.isEmpty() ? target : hole;
        holeTo = target;
        animStart = Time::getMillisecondCounterHiRes();
        startTimerHz (60);
        back.setEnabled (index > 0);
        next.setButtonText (index + 1 >= (int) steps.size() ? "Done" : "Next");
        layoutCard();
        grabKeyboardFocus();
        repaint();
    }

    void TourOverlay::timerCallback()
    {
        auto t = jlimit (0.0, 1.0, (Time::getMillisecondCounterHiRes() - animStart) / 260.0);
        auto e = (float) (1.0 - std::pow (1.0 - t, 3.0));   // ease out
        hole = Rectangle<float> (holeFrom.getX() + e * (holeTo.getX() - holeFrom.getX()),
                                 holeFrom.getY() + e * (holeTo.getY() - holeFrom.getY()),
                                 holeFrom.getWidth() + e * (holeTo.getWidth() - holeFrom.getWidth()),
                                 holeFrom.getHeight() + e * (holeTo.getHeight() - holeFrom.getHeight()));
        if (t >= 1.0) stopTimer();
        repaint();
    }

    void TourOverlay::layoutCard()
    {
        const int w = 400, h = 210;
        auto target = holeTo.toNearestInt();
        auto area = getLocalBounds().reduced (16);
        Rectangle<int> c;
        if (target.getWidth() <= 0)
            c = area.withSizeKeepingCentre (w, h);
        else if (target.getBottom() + 18 + h < area.getBottom())
            c = Rectangle<int> (w, h).withPosition (target.getCentreX() - w / 2, target.getBottom() + 18);
        else if (target.getY() - 18 - h > area.getY())
            c = Rectangle<int> (w, h).withPosition (target.getCentreX() - w / 2, target.getY() - 18 - h);
        else
            c = Rectangle<int> (w, h).withPosition (target.getRight() + 18, target.getCentreY() - h / 2);
        card = c.constrainedWithin (area);
        auto buttons = card.reduced (18, 14).removeFromBottom (30);
        next.setBounds (buttons.removeFromRight (90));
        buttons.removeFromRight (8);
        back.setBounds (buttons.removeFromRight (80));
        skip.setBounds (buttons.removeFromLeft (96));
    }

    void TourOverlay::paint (Graphics& g)
    {
        // Dim everything but the hole.
        Path dim;
        dim.addRectangle (getLocalBounds().toFloat());
        if (! hole.isEmpty())
            dim.addRoundedRectangle (hole, 10.0f);
        dim.setUsingNonZeroWinding (false);
        g.setColour (Colours::black.withAlpha (0.72f));
        g.fillPath (dim);

        if (hole.getWidth() > 1.0f)
        {
            g.setColour (theme::accent.withAlpha (0.25f));
            g.drawRoundedRectangle (hole.expanded (4.0f), 13.0f, 6.0f);
            g.setColour (theme::accent);
            g.drawRoundedRectangle (hole, 10.0f, 2.0f);
        }

        if (steps.empty()) return;
        auto& step = steps[(size_t) index];
        auto c = card.toFloat();
        g.setColour (Colours::black.withAlpha (0.5f));
        g.fillRoundedRectangle (c.translated (0.0f, 6.0f).expanded (2.0f), 14.0f);
        g.setGradientFill (ColourGradient (theme::raised.brighter (0.06f), c.getX(), c.getY(), theme::panel, c.getX(), c.getBottom(), false));
        g.fillRoundedRectangle (c, 12.0f);
        g.setColour (theme::accent.withAlpha (0.6f));
        g.drawRoundedRectangle (c.reduced (0.5f), 12.0f, 1.0f);

        auto inner = card.reduced (20, 16);
        auto top = inner.removeFromTop (18);
        g.setColour (theme::accent);
        g.setFont (theme::ui (11.0f, true));
        g.drawText ("STEP " + String (index + 1) + " OF " + String ((int) steps.size()), top, Justification::centredLeft);
        // Progress dots
        auto dots = top.removeFromRight ((int) steps.size() * 10);
        for (int i = 0; i < (int) steps.size(); ++i)
        {
            g.setColour (i == index ? theme::accent : theme::line.brighter (0.4f));
            g.fillEllipse ((float) dots.getX() + (float) i * 10.0f, (float) dots.getCentreY() - 3.0f, 6.0f, 6.0f);
        }
        inner.removeFromTop (6);
        g.setColour (theme::text);
        g.setFont (theme::ui (19.0f, true));
        g.drawText (step.title, inner.removeFromTop (28), Justification::centredLeft, true);
        inner.removeFromTop (4);
        g.setColour (theme::dim.brighter (0.25f));
        g.setFont (theme::ui (14.0f));
        g.drawFittedText (step.body, inner.withTrimmedBottom (40), Justification::topLeft, 5, 1.0f);
    }

    bool TourOverlay::keyPressed (const KeyPress& k)
    {
        if (k == KeyPress::escapeKey)                                  { finish(); return true; }
        if (k == KeyPress::rightKey || k == KeyPress::returnKey || k == KeyPress::spaceKey)
        {
            if (index + 1 >= (int) steps.size()) finish(); else go (index + 1);
            return true;
        }
        if (k == KeyPress::leftKey)                                    { go (index - 1); return true; }
        return true;   // the tour has the keyboard while it runs
    }

    void TourOverlay::mouseDown (const MouseEvent&)
    {
        // Clicks outside the card do nothing (so you don't lose your place); use the buttons.
    }

    void TourOverlay::finish()
    {
        stopTimer();
        auto cb = finished;
        if (cb) MessageManager::callAsync (cb);
    }
}
