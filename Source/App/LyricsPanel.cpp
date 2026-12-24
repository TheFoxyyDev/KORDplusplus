#include "LyricsPanel.h"
#include "Rhymes.h"

namespace mixchive
{
    using namespace juce;

    //==========================================================================
    class LyricsPanel::LineList : public Component
    {
    public:
        explicit LineList (AppContext& c) : ctx (c) {}

        void refresh (int currentLine)
        {
            lines = ctx.session.getLyricLines();
            pins = ctx.session.getLyricPins();
            current = currentLine;
            next = -1;
            for (int i = current + 1; i < lines.size(); ++i)
                if (lines[i].trim().isNotEmpty()) { next = i; break; }
            layout();
            repaint();
        }

        int yOfLine (int i) const   { return isPositiveAndBelow (i, (int) tops.size()) ? tops[(size_t) i] : 0; }

        void layout()
        {
            tops.clear();
            heights.clear();
            int y = 10;
            for (int i = 0; i < lines.size(); ++i)
            {
                auto h = lines[i].trim().isEmpty() ? 14 : i == current ? 46 : i == next ? 34 : 26;
                tops.push_back (y);
                heights.push_back (h);
                y += h;
            }
            setSize (getWidth(), jmax (y + 200, getParentHeight()));
        }

        void paint (Graphics& g) override
        {
            g.fillAll (theme::panel);
            if (lines.isEmpty())
            {
                g.setColour (theme::dim);
                g.setFont (theme::ui (13.0f));
                g.drawFittedText ("No lyrics yet. Click Write and paste the song.", getLocalBounds().reduced (16, 20).removeFromTop (60),
                                  Justification::topLeft, 3);
                return;
            }

            for (int i = 0; i < lines.size(); ++i)
            {
                if (lines[i].trim().isEmpty()) continue;
                auto r = Rectangle<int> (0, tops[(size_t) i], getWidth(), heights[(size_t) i]);
                auto pinned = pins[(size_t) i] >= 0;
                auto isCurrent = i == current, isNext = i == next;

                if (isCurrent)
                {
                    g.setColour (theme::accent.withAlpha (0.16f));
                    g.fillRect (r);
                    g.setColour (theme::accent);
                    g.fillRect (r.removeFromLeft (3));
                }
                else if (i == hover)
                {
                    g.setColour (theme::raised);
                    g.fillRect (r);
                }

                auto bar = r.removeFromLeft (52).reduced (6, 0);
                g.setFont (theme::mono (10.5f));
                g.setColour (pinned ? theme::dim : theme::line.brighter (0.3f));
                g.drawText (pinned ? ctx.session.barLabel (pins[(size_t) i]) : String ("-"), bar, Justification::centredRight);

                auto passed = current >= 0 && i < current;
                g.setColour (isCurrent ? theme::text : isNext ? theme::text.withAlpha (0.85f) : passed ? theme::dim.withAlpha (0.7f) : theme::dim);
                g.setFont (theme::ui (isCurrent ? 19.0f : isNext ? 15.5f : 14.0f, isCurrent));
                g.drawFittedText (lines[i], r.reduced (8, 0), Justification::centredLeft, 2, 0.85f);
            }
        }

        int lineAt (int y) const
        {
            for (size_t i = 0; i < tops.size(); ++i)
                if (y >= tops[i] && y < tops[i] + heights[i] && lines[(int) i].trim().isNotEmpty())
                    return (int) i;
            return -1;
        }

        void mouseMove (const MouseEvent& e) override   { auto h = lineAt (e.y); if (h != hover) { hover = h; repaint(); } }
        void mouseExit (const MouseEvent&) override     { hover = -1; repaint(); }

        void mouseDown (const MouseEvent& e) override
        {
            auto i = lineAt (e.y);
            if (i < 0) return;
            auto& transport = ctx.session.getEdit().getTransport();

            if (e.mods.isPopupMenu())
            {
                PopupMenu m;
                m.addItem (1, "Pin to the playhead (" + ctx.session.barLabel (transport.getPosition().inSeconds()) + ")");
                m.addItem (2, "Unpin", pins[(size_t) i] >= 0);
                m.showMenuAsync (PopupMenu::Options(), [this, i] (int r)
                {
                    if (r == 1) ctx.session.pinLyricLine (i, ctx.session.getEdit().getTransport().getPosition().inSeconds());
                    if (r == 2) ctx.session.pinLyricLine (i, -1.0);
                });
                return;
            }

            // Click a pinned line: jump there (a bar early when stopped, so you can come in).
            if (pins[(size_t) i] >= 0)
                transport.setPosition (te::TimePosition::fromSeconds (pins[(size_t) i]));
            else
                ctx.showMessage ("This line isn't pinned yet: right-click it, or press T as it starts while the song plays.");
        }

    private:
        AppContext& ctx;
        StringArray lines;
        std::vector<double> pins;
        std::vector<int> tops, heights;
        int current = -1, next = -1, hover = -1;
    };


    static bool rhymesWanted = true;   // the Rhymes switch, kept while KORD runs

    //==========================================================================
    // Line endings that rhyme get the same colour; counts per line show in the gutter, orange when a
    // line is far off the verse's usual count.
    namespace lyricmarks
    {
        struct Line { int start = 0, end = 0; String text; int syllables = 0; Range<int> lastWord; String vowels; int group = -1; bool uneven = false; };

        static Colour groupColour (int g)
        {
            static const Colour c[] { Colour (0xff59b8ff), Colour (0xffff6fb5), Colour (0xff3ee08f), Colour (0xffffb526),
                                      Colour (0xffb08cff), Colour (0xff3fd6e0), Colour (0xffff7a59), Colour (0xffd6e03f) };
            return c[(size_t) g % 8];
        }

        static std::vector<Line> analyse (const String& text, const rhyme::Dictionary* dict)
        {
            std::vector<Line> lines;
            int start = 0;
            for (;;)
            {
                auto nl = text.indexOfChar (start, '\n');
                auto end = nl < 0 ? text.length() : nl;
                Line l;
                l.start = start; l.end = end; l.text = text.substring (start, end);
                // last word: letters and apostrophes, skipping punctuation at the end
                int e = end;
                while (e > start && ! (CharacterFunctions::isLetter (text[e - 1]) || text[e - 1] == '\'')) --e;
                int b = e;
                while (b > start && (CharacterFunctions::isLetter (text[b - 1]) || text[b - 1] == '\'')) --b;
                l.lastWord = { b, e };
                if (l.text.trim().isNotEmpty())
                {
                    l.syllables = dict != nullptr ? dict->lineSyllables (l.text) : 0;
                    if (dict == nullptr)
                        for (auto& w : StringArray::fromTokens (l.text, " \t,.;:!?\"()[]-", {}))
                            l.syllables += rhyme::guessSyllables (w);
                    if (dict != nullptr && e > b) l.vowels = dict->vowelKey (text.substring (b, e));
                }
                lines.push_back (l);
                if (nl < 0) break;
                start = nl + 1;
            }

            // Per verse (lines between empty lines): rhyme groups and uneven lines.
            int group = 0;
            for (size_t v = 0; v < lines.size();)
            {
                if (lines[v].text.trim().isEmpty()) { ++v; continue; }
                auto w = v;
                while (w < lines.size() && lines[w].text.trim().isNotEmpty()) ++w;

                std::map<String, std::vector<size_t>> byVowels;
                for (auto i = v; i < w; ++i)
                    if (lines[i].vowels.isNotEmpty()) byVowels[lines[i].vowels].push_back (i);
                for (auto& [key, members] : byVowels)
                    if (members.size() >= 2)
                    {
                        for (auto i : members) lines[i].group = group;
                        ++group;
                    }

                std::vector<int> counts;
                for (auto i = v; i < w; ++i) counts.push_back (lines[i].syllables);
                if (counts.size() >= 3)
                {
                    auto sorted = counts;
                    std::sort (sorted.begin(), sorted.end());
                    auto median = sorted[sorted.size() / 2];
                    for (auto i = v; i < w; ++i)
                        lines[i].uneven = std::abs (lines[i].syllables - median) >= jmax (4, median / 4);
                }
                v = w;
            }
            return lines;
        }
    }

    //==========================================================================
    class LyricsPanel::Overlay : public Component
    {
    public:
        explicit Overlay (TextEditor& e) : editor (e) { setInterceptsMouseClicks (false, false); }

        void update (const std::vector<lyricmarks::Line>& l)   { lines = l; repaint(); }

        void paint (Graphics& g) override
        {
            g.setColour (theme::raised.withAlpha (0.55f));
            g.fillRect (0, 0, gutter - 4, getHeight());
            g.setFont (theme::mono (10.5f));
            for (auto& l : lines)
            {
                if (l.text.trim().isEmpty()) continue;
                auto caret = editor.getCaretRectangleForCharIndex (l.start);
                if (caret.getBottom() < 0 || caret.getY() > getHeight()) continue;
                g.setColour (l.uneven ? theme::warn : theme::dim);
                g.drawText (String (l.syllables), 0, caret.getY(), gutter - 8, caret.getHeight(), Justification::centredRight);

                if (l.group >= 0 && ! l.lastWord.isEmpty())
                {
                    auto colour = lyricmarks::groupColour (l.group);
                    for (auto r : editor.getTextBounds (l.lastWord))
                    {
                        g.setColour (colour.withAlpha (0.18f));
                        g.fillRoundedRectangle (r.toFloat().expanded (1.5f, 0.0f), 3.0f);
                        g.setColour (colour);
                        g.fillRoundedRectangle ((float) r.getX(), (float) r.getBottom() - 1.0f, (float) r.getWidth(), 2.0f, 1.0f);
                    }
                }
            }
        }

        static constexpr int gutter = 30;

    private:
        TextEditor& editor;
        std::vector<lyricmarks::Line> lines;
    };

    //==========================================================================
    // The rhymer block under the editor: rhymes for the word you're on (or, at the start of a new
    // line, the last word of the line above). Click a word to put it in at the cursor.
    class LyricsPanel::RhymeBlock : public Component
    {
    public:
        std::function<void (const String&)> onPick;

        void show (const String& word, bool fromLineAbove)
        {
            if (word == target && fromLineAbove == fromAbove && haveDict == (rhyme::shared() != nullptr)) return;
            target = word;
            fromAbove = fromLineAbove;
            auto dict = rhyme::shared();
            haveDict = dict != nullptr;
            result = {};
            if (dict != nullptr && word.isNotEmpty())
                result = dict->rhymesFor (word, 48, boost);
            layoutChips();
            repaint();
        }

        void setBoost (const StringArray& words)   { boost = words; }

        void paint (Graphics& g) override
        {
            auto r = getLocalBounds();
            g.setColour (theme::raised);
            g.fillRoundedRectangle (r.toFloat().reduced (6.0f, 2.0f), 8.0f);
            g.setColour (theme::line);
            g.drawRoundedRectangle (r.toFloat().reduced (6.5f, 2.5f), 8.0f, 1.0f);

            auto head = r.reduced (16, 0).removeFromTop (30);
            g.setFont (theme::ui (10.5f, true));
            g.setColour (theme::dim);
            g.drawText ("RHYMES", head.removeFromLeft (52), Justification::centredLeft);

            if (! haveDict)
            {
                g.setFont (theme::ui (12.5f));
                g.setColour (theme::dim);
                auto msg = rhyme::sharedIsMissing() ? "The rhyme dictionary isn't installed yet, so there are no rhymes. Syllable counts still work."
                                                    : "Loading the rhyme dictionary...";
                g.drawFittedText (msg, r.reduced (18, 34), Justification::topLeft, 4);
                return;
            }
            if (target.isEmpty())
            {
                g.setFont (theme::ui (12.5f));
                g.setColour (theme::dim);
                g.drawFittedText ("Type a line: rhymes for the word you're on show up here. On a new line, they rhyme with the line above.",
                                  r.reduced (18, 34), Justification::topLeft, 4);
                return;
            }

            g.setFont (theme::ui (15.0f, true));
            g.setColour (theme::text);
            auto w = GlyphArrangement::getStringWidthInt (g.getCurrentFont(), result.word);
            g.drawText (result.word, head.removeFromLeft (w + 8), Justification::centredLeft);
            g.setFont (theme::ui (11.0f));
            g.setColour (theme::dim);
            g.drawText (String (result.syllables) + (result.syllables == 1 ? " syllable" : " syllables")
                          + (fromAbove ? "  -  line above" : "") + (result.known ? "" : "  -  guessed"),
                        head, Justification::centredLeft);

            if (chips.empty())
            {
                g.setFont (theme::ui (12.5f));
                g.drawFittedText ("No rhymes found for this word.", r.reduced (18, 34), Justification::topLeft, 2);
            }

            g.saveState();
            g.reduceClipRegion (r.reduced (8, 0).withTrimmedTop (30).withTrimmedBottom (6));
            for (size_t i = 0; i < chips.size(); ++i)
            {
                auto& c = chips[i];
                auto b = c.bounds.translated (0, -scroll).toFloat();
                if (c.isLabel)
                {
                    g.setFont (theme::ui (9.5f, true));
                    g.setColour (theme::dim);
                    g.drawText (c.text, b, Justification::centredLeft);
                    continue;
                }
                auto col = c.perfect ? theme::accent : theme::dim;
                g.setColour (col.withAlpha ((int) i == hover ? 0.32f : c.perfect ? 0.16f : 0.10f));
                g.fillRoundedRectangle (b, b.getHeight() / 2);
                g.setColour (col.withAlpha (0.5f));
                g.drawRoundedRectangle (b.reduced (0.5f), b.getHeight() / 2, 1.0f);
                g.setColour (c.perfect ? theme::text : theme::text.withAlpha (0.8f));
                g.setFont (theme::ui (12.5f, c.perfect));
                g.drawText (c.text, b, Justification::centred);
            }
            g.restoreState();
        }

        void resized() override   { layoutChips(); }

        void mouseMove (const MouseEvent& e) override   { auto h = chipAt (e.getPosition()); if (h != hover) { hover = h; repaint(); } }
        void mouseExit (const MouseEvent&) override     { hover = -1; repaint(); }
        void mouseUp (const MouseEvent& e) override
        {
            auto i = chipAt (e.getPosition());
            if (i >= 0 && onPick) onPick (chips[(size_t) i].text);
        }
        void mouseWheelMove (const MouseEvent&, const MouseWheelDetails& w) override
        {
            scroll = jlimit (0, jmax (0, contentHeight - (getHeight() - 36)), scroll - roundToInt (w.deltaY * 120.0f));
            repaint();
        }

    private:
        struct Chip { Rectangle<int> bounds; String text; bool perfect = false, isLabel = false; };

        void layoutChips()
        {
            chips.clear();
            scroll = 0;
            auto area = getLocalBounds().reduced (16, 0).withTrimmedTop (32);
            int x = area.getX(), y = area.getY();
            const int h = 24, gap = 5;
            auto font = theme::ui (12.5f, true);
            auto addGroup = [&] (const StringArray& words, bool perfect, const String& label)
            {
                if (words.isEmpty()) return;
                if (x != area.getX()) { x = area.getX(); y += h + gap; }
                chips.push_back ({ { x, y, area.getWidth(), 14 }, label, perfect, true });
                y += 16;
                for (auto& w : words)
                {
                    auto cw = GlyphArrangement::getStringWidthInt (font, w) + 20;
                    if (x + cw > area.getRight() && x != area.getX()) { x = area.getX(); y += h + gap; }
                    chips.push_back ({ { x, y, cw, h }, w, perfect, false });
                    x += cw + gap;
                }
            };
            addGroup (result.perfect, true, "PERFECT");
            addGroup (result.near, false, "NEAR");
            contentHeight = y + h - area.getY();
        }

        int chipAt (Point<int> p) const
        {
            for (size_t i = 0; i < chips.size(); ++i)
                if (! chips[i].isLabel && chips[i].bounds.translated (0, -scroll).contains (p) && p.y > 30)
                    return (int) i;
            return -1;
        }

        String target;
        bool fromAbove = false, haveDict = false;
        rhyme::Dictionary::Result result;
        StringArray boost;
        std::vector<Chip> chips;
        int hover = -1, scroll = 0, contentHeight = 0;
    };
    //==========================================================================
    LyricsPanel::LyricsPanel (AppContext& c) : ctx (c), list (std::make_unique<LineList> (c)),
        rhymes (std::make_unique<RhymeBlock>()), overlay (std::make_unique<Overlay> (editor))
    {
        rhymesOn = rhymesWanted;
        rhyme::shared();   // starts loading the dictionary in the background
        editor.setIndents (Overlay::gutter, 6);
        rhymes->onPick = [this] (const String& w) { insertWord (w); };
        rhymesToggle.setToggleState (rhymesOn, dontSendNotification);
        rhymesToggle.setTooltip ("Show rhymes for the word you're on, and colour the line endings that rhyme");
        rhymesToggle.onClick = [this]
        {
            rhymesOn = rhymesToggle.getToggleState();
            rhymesWanted = rhymesOn;
            lastTextHash = 0;
            resized();
        };
        editor.setMultiLine (true, true);
        editor.setReturnKeyStartsNewLine (true);
        editor.setFont (theme::ui (15.0f));
        editor.setTextToShowWhenEmpty ("Paste or type the lyrics here, one line per line. Leave an empty line between verses.", theme::dim);
        editor.setText (ctx.session.getLyrics(), dontSendNotification);
        editor.onTextChange = [this] { textDirty = true; };
        editor.onFocusLost = [this] { commitText(); };

        viewport.setViewedComponent (list.get(), false);
        viewport.setScrollBarsShown (true, false);
        viewport.setScrollBarThickness (8);

        for (auto* b : { &writeButton, &singButton })
        {
            b->setClickingTogglesState (false);
            b->setColour (TextButton::buttonOnColourId, theme::accent);
        }
        writeButton.setConnectedEdges (Button::ConnectedOnRight);
        singButton.setConnectedEdges (Button::ConnectedOnLeft);
        writeButton.onClick = [this] { setSingMode (false); };
        singButton.onClick = [this] { setSingMode (true); };
        tapButton.setTooltip ("While the song plays, press T as each line starts: it's pinned to that moment");
        tapButton.onClick = [this] { tap(); };
        clearButton.onClick = [this] { ctx.session.clearLyricPins(); };
        closeButton.setTooltip ("Hide lyrics (Cmd+L)");
        closeButton.onClick = [this] { if (onClose) onClose(); };

        hint.setFont (theme::ui (11.5f));
        hint.setColour (Label::textColourId, theme::dim);
        hint.setJustificationType (Justification::topLeft);

        for (auto* comp : std::initializer_list<Component*> { &editor, overlay.get(), rhymes.get(), &rhymesToggle, &viewport, &writeButton, &singButton, &tapButton, &clearButton, &closeButton, &hint })
            addChildComponent (comp);
        for (auto* comp : std::initializer_list<Component*> { &writeButton, &singButton, &closeButton, &hint })
            comp->setVisible (true);

        ctx.session.addChangeListener (this);
        setSingMode (ctx.session.getLyrics().isNotEmpty());
        startTimerHz (12);
    }

    LyricsPanel::~LyricsPanel()
    {
        commitText();
        ctx.session.removeChangeListener (this);
        viewport.setViewedComponent (nullptr, false);
    }

    void LyricsPanel::commitText()
    {
        if (! textDirty) return;
        textDirty = false;
        ctx.session.setLyrics (editor.getText());
    }

    void LyricsPanel::setSingMode (bool sing)
    {
        commitText();
        singMode = sing;
        writeButton.setToggleState (! sing, dontSendNotification);
        singButton.setToggleState (sing, dontSendNotification);
        editor.setVisible (! sing);
        overlay->setVisible (! sing);
        rhymes->setVisible (! sing && rhymesOn);
        rhymesToggle.setVisible (! sing);
        viewport.setVisible (sing);
        tapButton.setVisible (sing);
        clearButton.setVisible (sing);
        hint.setText (sing ? "Play the song and press T as each line starts. Click a pinned line to jump there; right-click to pin or unpin."
                           : "Numbers are syllables per line (orange: far off the verse). Line endings that rhyme share a colour.", dontSendNotification);
        if (! sing)
            editor.setText (ctx.session.getLyrics(), dontSendNotification);
        lastLine = -2;
        lastTextHash = 0;
        timerCallback();
        resized();
    }

    void LyricsPanel::previewCaret (int index)
    {
        editor.setCaretPosition (index);
        lastTextHash = 0;
        lastCaret = -1;
        timerCallback();
    }

    void LyricsPanel::tap()
    {
        commitText();
        auto t = ctx.session.getEdit().getTransport().getPosition().inSeconds();
        auto line = ctx.session.pinNextLyricLine (t);
        if (line < 0)
            ctx.showMessage ("Every line after this point is already pinned.");
        if (! singMode) setSingMode (true);
    }

    void LyricsPanel::changeListenerCallback (ChangeBroadcaster*)
    {
        lastLine = -2;   // pins or text may have changed
    }

    void LyricsPanel::updateRhymeTarget()
    {
        auto text = editor.getText();
        auto caret = jlimit (0, text.length(), editor.getCaretPosition());
        auto lineStart = text.substring (0, caret).lastIndexOfChar ('\n') + 1;
        auto before = text.substring (lineStart, caret);

        auto lastWordOf = [] (const String& s)
        {
            int e = s.length();
            while (e > 0 && ! (CharacterFunctions::isLetter (s[e - 1]) || s[e - 1] == '\'')) --e;
            int b = e;
            while (b > 0 && (CharacterFunctions::isLetter (s[b - 1]) || s[b - 1] == '\'')) --b;
            return s.substring (b, e);
        };

        if (before.trim().isEmpty())
        {
            // start of a line: rhyme with the line above (skipping empty lines inside nothing: a verse break ends it)
            auto above = lineStart > 0 ? text.substring (0, lineStart - 1) : String();
            auto prevLine = above.fromLastOccurrenceOf ("\n", false, false);
            rhymes->show (lastWordOf (prevLine), true);
            return;
        }

        auto midWord = caret > 0 && (CharacterFunctions::isLetter (text[caret - 1]) || text[caret - 1] == '\'');
        auto word = lastWordOf (before);
        if (midWord)
        {
            // still typing it: follow it only once it's a word the dictionary knows, so the block doesn't flicker
            auto dict = rhyme::shared();
            if (dict == nullptr || dict->syllables (word) <= 0 || dict->rhymeKey (word).isEmpty() || word.length() < 2)
                return;
        }
        rhymes->show (word, false);
    }

    void LyricsPanel::insertWord (const String& w)
    {
        auto text = editor.getText();
        auto caret = jlimit (0, text.length(), editor.getCaretPosition());
        auto prev = caret > 0 ? text[caret - 1] : (juce_wchar) '\n';
        String insert = w;
        if (! (prev == ' ' || prev == '\n' || prev == '\t')) insert = " " + insert;
        editor.grabKeyboardFocus();
        editor.setCaretPosition (caret);
        editor.insertTextAtCaret (insert + " ");
        textDirty = true;
    }

    void LyricsPanel::timerCallback()
    {
        if (! singMode)
        {
            // Write mode: refresh marks when the text or scroll changes, and the rhymes when the caret moves.
            auto text = editor.getText();
            auto hash = (int) text.hashCode() ^ (rhyme::shared() != nullptr ? 0x5a5a : 0);
            auto scrollY = editor.getCaretRectangleForCharIndex (0).getY();
            if (hash != lastTextHash || scrollY != lastScrollY)
            {
                if (hash != lastTextHash)
                {
                    auto dict = rhyme::shared();
                    auto marks = lyricmarks::analyse (text, dict.get());
                    if (! rhymesOn) for (auto& m : marks) m.group = -1;
                    overlay->update (marks);
                    StringArray mine;
                    for (auto& w : StringArray::fromTokens (text.toLowerCase(), " \t\n,.;:!?\"()[]-", {}))
                        mine.addIfNotAlreadyThere (rhyme::Dictionary::cleanWord (w));
                    rhymes->setBoost (mine);
                }
                else overlay->repaint();
                lastTextHash = hash;
                lastScrollY = scrollY;
            }
            if (rhymesOn && (editor.getCaretPosition() != lastCaret || hash != lastTextHash))
            {
                lastCaret = editor.getCaretPosition();
                updateRhymeTarget();
            }
            return;
        }
        auto t = ctx.session.getEdit().getTransport().getPosition().inSeconds();
        auto line = ctx.session.lyricLineAt (t);
        if (line == lastLine) return;
        lastLine = line;

        list->setSize (viewport.getMaximumVisibleWidth(), list->getHeight());
        list->refresh (line);
        if (line >= 0)   // keep the current line a third of the way down
            viewport.setViewPosition (0, jmax (0, list->yOfLine (line) - viewport.getHeight() / 3));
    }

    void LyricsPanel::paint (Graphics& g)
    {
        g.fillAll (theme::panel);
        g.setColour (theme::line);
        g.fillRect (0, 0, 1, getHeight());
        g.setColour (theme::dim);
        g.setFont (theme::ui (11.0f, true));
        g.drawText ("LYRICS", 14, 8, 80, 24, Justification::centredLeft);
    }

    void LyricsPanel::resized()
    {
        auto r = getLocalBounds().withTrimmedLeft (1);
        auto top = r.removeFromTop (40).reduced (10, 8);
        closeButton.setBounds (top.removeFromRight (24));
        top.removeFromRight (8);
        singButton.setBounds (top.removeFromRight (56));
        writeButton.setBounds (top.removeFromRight (56));

        hint.setBounds (r.removeFromBottom (44).reduced (12, 4));
        if (! singMode)
        {
            auto row = r.removeFromBottom (26).reduced (10, 2);
            rhymesToggle.setBounds (row.removeFromLeft (90));
            rhymes->setVisible (rhymesOn);
            if (rhymesOn)
                rhymes->setBounds (r.removeFromBottom (jlimit (150, 260, r.getHeight() * 2 / 5)));
        }
        if (singMode)
        {
            auto buttons = r.removeFromBottom (36).reduced (10, 4);
            tapButton.setBounds (buttons.removeFromLeft (110));
            clearButton.setBounds (buttons.removeFromRight (90));
        }
        editor.setBounds (r.reduced (8, 0));
        overlay->setBounds (editor.getBounds());
        viewport.setBounds (r);
        list->setSize (viewport.getMaximumVisibleWidth(), jmax (list->getHeight(), r.getHeight()));
        list->layout();
    }
}
