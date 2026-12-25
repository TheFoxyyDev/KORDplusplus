#include "SpecialTools.h"
#include "AudioHelpers.h"
#include "SongChecklist.h"
#include "MasterScope.h"
#include "MainComponent.h"
#include "LocalTools.h"
#include "HelpCenter.h"
#include "CrashJournal.h"
#include "PitchEditor.h"
#include "ChannelStrip.h"
#include "AudioPreferences.h"
#include "MasterGuard.h"
#include "InputLevelCheck.h"
#include "VersionHistory.h"
#include "TransportKeys.h"
#include "StartScreen.h"
#include "TemplateManager.h"
#include "PsychoacousticZoom.h"
#include "TimeMachine.h"
#include "PluginWindow.h"
#include "VocalMeter.h"
#include "EarBreak.h"
#include "ListenShare.h"
#include "Booth.h"

namespace mixchive
{
    using namespace juce;

    static String& settingsFolderOverride()   { static String s; return s; }

    PropertiesFile::Options settingsOptions()
    {
        PropertiesFile::Options o;
        o.applicationName = "Settings";
        o.filenameSuffix = ".xml";
        o.folderName = settingsFolderOverride().isNotEmpty() ? settingsFolderOverride() : String ("Mixchive");
        o.osxLibrarySubFolder = "Application Support";
        o.storageFormat = PropertiesFile::storeAsXML;
        return o;
    }

    //==========================================================================
    void IconButton::paintButton (Graphics& g, bool over, bool down)
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        auto on = getToggleState();
        auto activeColour = onColour.isTransparent() ? theme::accent : onColour;

        g.setColour (on ? activeColour.withAlpha (0.22f) : theme::raised.brighter (over ? 0.08f : 0.0f).darker (down ? 0.1f : 0.0f));
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (on ? activeColour : theme::line);
        g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);

        auto c = ! isEnabled() ? theme::dim.withAlpha (0.4f) : (on ? activeColour : theme::text);
        auto box = r.withSizeKeepingCentre (14.0f, 14.0f);
        Path p;

        switch (icon)
        {
            case Icon::toStart:
                p.addRectangle (box.getX(), box.getY(), 2.5f, box.getHeight());
                p.addTriangle (box.getRight(), box.getY(), box.getRight(), box.getBottom(), box.getX() + 3.0f, box.getCentreY());
                break;
            case Icon::play:
                p.addTriangle (box.getX() + 1.0f, box.getY(), box.getX() + 1.0f, box.getBottom(), box.getRight(), box.getCentreY());
                break;
            case Icon::stop:
                p.addRoundedRectangle (box.reduced (1.0f), 1.5f);
                break;
            case Icon::record:
                c = isEnabled() ? theme::bad : theme::bad.withAlpha (0.35f);
                p.addEllipse (box.reduced (0.5f));
                break;
            case Icon::metronome:
            {
                Path body;   // the wooden pyramid, with its arm swung to the right
                body.startNewSubPath (box.getX() + 4.5f, box.getY());
                body.lineTo (box.getRight() - 4.5f, box.getY());
                body.lineTo (box.getRight() - 1.0f, box.getBottom());
                body.lineTo (box.getX() + 1.0f, box.getBottom());
                body.closeSubPath();
                g.setColour (c);
                g.strokePath (body, PathStrokeType (1.6f, PathStrokeType::curved, PathStrokeType::rounded));
                g.drawLine (box.getCentreX(), box.getBottom() - 3.0f, box.getRight() + 0.5f, box.getY() + 2.0f, 1.6f);
                p.addEllipse (box.getCentreX() + 1.8f, box.getY() + 4.2f, 3.6f, 3.6f);
                break;
            }
            case Icon::loop:
            {
                Path arc;
                arc.addCentredArc (box.getCentreX(), box.getCentreY(), 6.0f, 6.0f, 0.0f, 0.6f, MathConstants<float>::twoPi - 0.2f, true);
                g.setColour (c);
                g.strokePath (arc, PathStrokeType (2.0f, PathStrokeType::curved, PathStrokeType::rounded));
                auto tip = Point<float> (box.getCentreX(), box.getCentreY()).getPointOnCircumference (6.0f, 0.6f);
                p.addTriangle (tip.translated (-4.0f, -3.0f), tip.translated (3.5f, -3.5f), tip.translated (0.5f, 3.5f));
                break;
            }
        }

        g.setColour (c);
        g.fillPath (p);
    }

    //==========================================================================
    void ToolbarTab::setAlert (bool on)
    {
        if (alert != on) { alert = on; repaint(); }
    }

    void ToolbarTab::paintButton (Graphics& g, bool over, bool down)
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        auto on = getToggleState();

        if (reordering)
        {
            g.setColour (theme::accent.withAlpha (0.25f));
            g.fillRoundedRectangle (r, 6.0f);
            g.setColour (theme::accent);
            g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.5f);
        }
        else if (on)
        {
            g.setColour (theme::accent.withAlpha (large ? 0.2f : 0.16f));
            g.fillRoundedRectangle (r, 6.0f);
            if (large)
            {
                g.setColour (theme::accent);
                g.fillRoundedRectangle (r.getCentreX() - 10.0f, r.getBottom() - 3.0f, 20.0f, 2.5f, 1.25f);   // underline
            }
        }
        else if (over)
        {
            g.setColour (theme::text.withAlpha (0.07f));
            g.fillRoundedRectangle (r, 6.0f);
        }

        auto c = on ? theme::accent : (over ? theme::text : (large ? theme::text.withAlpha (0.85f) : theme::dim));
        if (down) c = c.brighter (0.2f);

        auto iconArea = r.withHeight (r.getHeight() * 0.58f).withSizeKeepingCentre (18.0f, 14.0f).translated (0.0f, 3.0f);
        auto labelArea = r.withTrimmedTop (r.getHeight() * 0.58f);
        g.setColour (c);
        Path p;
        auto x = iconArea.getX(), y = iconArea.getY(), w = iconArea.getWidth(), h = iconArea.getHeight();

        switch (icon)
        {
            case Icon::edit:   // waveform lanes
                for (int i = 0; i < 3; ++i)
                    p.addRoundedRectangle (x + (i == 1 ? 3.0f : 0.0f), y + i * 5.5f, w - (i == 1 ? 3.0f : i * 5.0f), 3.0f, 1.0f);
                break;
            case Icon::mix:    // three faders
                for (int i = 0; i < 3; ++i)
                {
                    auto fx = x + 2.0f + i * 6.5f;
                    p.addRectangle (fx, y, 1.5f, h);
                    p.addRoundedRectangle (fx - 2.5f, y + (i == 0 ? 2.0f : i == 1 ? 8.0f : 5.0f), 6.5f, 4.0f, 1.0f);
                }
                break;
            case Icon::master: // stereo meter
                p.addRoundedRectangle (x + 4.0f, y + 4.0f, 4.0f, h - 4.0f, 1.0f);
                p.addRoundedRectangle (x + 10.0f, y + 1.0f, 4.0f, h - 1.0f, 1.0f);
                break;
            case Icon::plugins: // plug
                p.addRoundedRectangle (x + 4.0f, y + 4.0f, 10.0f, 7.0f, 2.0f);
                p.addRectangle (x + 6.0f, y, 1.5f, 4.0f);
                p.addRectangle (x + 10.5f, y, 1.5f, 4.0f);
                p.addRectangle (x + 8.25f, y + 11.0f, 1.5f, 3.0f);
                break;
            case Icon::diagnostics: // check mark
            {
                Path tick;
                tick.startNewSubPath (x + 3.0f, y + 7.0f);
                tick.lineTo (x + 7.5f, y + 11.5f);
                tick.lineTo (x + 15.0f, y + 2.5f);
                g.strokePath (tick, PathStrokeType (2.0f, PathStrokeType::curved, PathStrokeType::rounded));
                break;
            }
            case Icon::audio:  // speaker
                p.addRectangle (x + 2.0f, y + 4.5f, 4.0f, 5.0f);
                p.addTriangle (x + 6.0f, y + 4.5f, x + 11.0f, y, x + 11.0f, y + h);
                p.addTriangle (x + 6.0f, y + 9.5f, x + 11.0f, y + h, x + 6.0f, y + 4.5f);
                p.addRectangle (x + 13.0f, y + 4.0f, 1.5f, 6.0f);
                p.addRectangle (x + 16.0f, y + 2.0f, 1.5f, 10.0f);
                break;
            case Icon::themes: // palette dots
                for (int i = 0; i < 4; ++i)
                    p.addEllipse (x + 1.0f + (i % 2) * 9.0f, y + (i / 2) * 7.0f, 6.0f, 6.0f);
                break;
            case Icon::save:   // floppy
            {
                Path body;
                body.addRoundedRectangle (x + 2.0f, y, 14.0f, 14.0f, 2.0f);
                g.strokePath (body, PathStrokeType (1.5f));
                p.addRectangle (x + 5.0f, y + 1.5f, 7.0f, 4.0f);
                p.addRoundedRectangle (x + 5.0f, y + 8.5f, 8.0f, 4.0f, 1.0f);
                break;
            }
            case Icon::bounce: // arrow out of a tray
            {
                Path tray;
                tray.startNewSubPath (x + 2.0f, y + 8.0f);
                tray.lineTo (x + 2.0f, y + 13.5f);
                tray.lineTo (x + 16.0f, y + 13.5f);
                tray.lineTo (x + 16.0f, y + 8.0f);
                g.strokePath (tray, PathStrokeType (1.5f, PathStrokeType::curved, PathStrokeType::rounded));
                p.addRectangle (x + 8.25f, y + 3.5f, 1.5f, 7.0f);
                p.addTriangle (x + 5.0f, y + 4.5f, x + 13.0f, y + 4.5f, x + 9.0f, y - 0.5f);
                break;
            }
            case Icon::help:   // keyboard key
            {
                Path key;
                key.addRoundedRectangle (x + 1.0f, y + 1.0f, 16.0f, 12.0f, 2.5f);
                g.strokePath (key, PathStrokeType (1.5f));
                for (int i = 0; i < 3; ++i)
                    p.addRectangle (x + 4.0f + i * 4.0f, y + 4.0f, 2.0f, 2.0f);
                p.addRectangle (x + 5.0f, y + 8.5f, 8.0f, 1.8f);
                break;
            }
        }
        g.fillPath (p);

        g.setFont (theme::ui (large ? 11.0f : 10.0f, true));
        g.drawFittedText (getButtonText(), labelArea.toNearestInt(), Justification::centredTop, 1, 0.75f);

        if (alert)
        {
            g.setColour (theme::bad);
            g.fillEllipse (r.getRight() - 11.0f, r.getY() + 4.0f, 7.0f, 7.0f);
        }
    }

    void ToolbarTab::mouseDown (const MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
        {
            if (onRightClick != nullptr) onRightClick();
            return;   // never "down": a right-click doesn't press the tab
        }
        Button::mouseDown (e);
    }

    void ToolbarTab::mouseDrag (const MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            return;
        if (! reordering && std::abs (e.getDistanceFromDragStartX()) > 8 && onReorderDrag != nullptr)
        {
            reordering = true;
            setState (buttonNormal);
            repaint();
        }
        if (reordering)
            onReorderDrag (e, false);
        else
            Button::mouseDrag (e);
    }

    void ToolbarTab::mouseUp (const MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            return;
        if (reordering)
        {
            reordering = false;
            setState (buttonNormal);
            onReorderDrag (e, true);
            repaint();
            return;
        }
        Button::mouseUp (e);
    }

    //==========================================================================
    void SessionButton::setState (const String& n, const String& d, bool u)
    {
        if (n == name && d == detail && u == unsaved)
            return;
        name = n; detail = d; unsaved = u;
        repaint();
    }

    void SessionButton::paintButton (Graphics& g, bool over, bool down)
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (over ? theme::text.withAlpha (down ? 0.1f : 0.07f) : Colours::transparentBlack);
        g.fillRoundedRectangle (r, 6.0f);

        // Folder icon
        auto icon = r.removeFromLeft (34.0f).withSizeKeepingCentre (18.0f, 14.0f);
        Path folder;
        folder.startNewSubPath (icon.getX(), icon.getBottom());
        folder.lineTo (icon.getX(), icon.getY());
        folder.lineTo (icon.getX() + 6.0f, icon.getY());
        folder.lineTo (icon.getX() + 8.0f, icon.getY() + 2.5f);
        folder.lineTo (icon.getRight(), icon.getY() + 2.5f);
        folder.lineTo (icon.getRight(), icon.getBottom());
        folder.closeSubPath();
        g.setColour (theme::dim);
        g.strokePath (folder, PathStrokeType (1.5f, PathStrokeType::curved, PathStrokeType::rounded));

        auto arrow = r.removeFromRight (20.0f);
        g.setFont (theme::ui (10.0f));
        g.drawText (String (CharPointer_UTF8 ("\xe2\x96\xbe")), arrow, Justification::centred);

        auto top = r.removeFromTop (r.getHeight() * 0.55f);
        g.setColour (theme::text);
        g.setFont (theme::ui (13.5f, true));
        g.drawText (name, top, Justification::bottomLeft, true);

        g.setColour (unsaved ? theme::warn : theme::dim);
        g.setFont (theme::ui (10.5f));
        auto line = r.withTrimmedTop (1.0f);
        if (unsaved)
        {
            g.fillEllipse (line.getX(), line.getY() + 4.0f, 6.0f, 6.0f);
            line.removeFromLeft (10.0f);
        }
        g.drawText (detail, line, Justification::topLeft, true);
    }

    //==========================================================================
    MainComponent::MainComponent (te::Engine& e, PluginCatalog& c)
        : engine (e), catalog (c), session (e, c, {}, true), scanner (c), acceptance (c),
          ctx { e, c, session, scanner, acceptance, {}, {}, {}, {}, {}, {} },
          settings (settingsOptions())
    {
        ctx.showMessage = [this] (const String& m) { showMessage (m); };
        ctx.showTab = [this] (int i) { showPage (i); };
        ctx.useTheme = [this] (const String& name) { useTheme (name); };
        ctx.currentThemeName = [this] { return themeName; };
        ctx.openSpecialTools = [this] { showSpecialMenu(); };
        ctx.themeEdited = [this] { lookRefreshPending = true; };

        // Theme first, so every view is built in it.
        themeName = settings.getValue ("theme", "Studio Dark");
        // One-time: move the old default look to the new one (a theme you picked yourself stays).
        if (settings.getIntValue ("themeVersion", 1) < 2)
        {
            settings.setValue ("themeVersion", 2);
            if (themeName == "Midnight")
            {
                themeName = "Studio Dark";
                settings.setValue ("theme", themeName);
            }
        }
        for (auto& t : ThemeView::allThemes())
            if (t.name == themeName)
                theme::apply (t);
        if (auto* lf = dynamic_cast<theme::LookAndFeel*> (&LookAndFeel::getDefaultLookAndFeel()))
            lf->refresh();

        positionLabel.setJustificationType (Justification::centred);
        timeLabel.setJustificationType (Justification::centred);
        bpmLabel.setJustificationType (Justification::centred);
        bpmLabel.setEditable (false, true);
        bpmLabel.setTooltip ("Tempo. Double-click to type a new BPM.");
        bpmLabel.onTextChange = [this]
        {
            auto v = bpmLabel.getText().retainCharacters ("0123456789.").getDoubleValue();
            if (v > 0) session.setBpm (v);
        };
        deviceLabel.setJustificationType (Justification::centredRight);

        toStartButton.onClick = [this] { session.getEdit().getTransport().setPosition (te::TimePosition()); };
        playButton.onClick    = [this] { session.togglePlay(); };
        stopButton.onClick    = [this]
        {
            auto& t = session.getEdit().getTransport();
            if (t.isPlaying()) session.stopTransport();
            else               t.setPosition (te::TimePosition());
        };
        recordButton.onColour = theme::bad;
        recordButton.onClick = [this] { toggleRecord(); };
        recordOptionsButton.setButtonText (String (CharPointer_UTF8 ("\xe2\x96\xbe")));
        recordOptionsButton.setTooltip ("Recording options: count-in, pre-roll, punch in/out");
        recordOptionsButton.onClick = [this] { showRecordOptions(); };
        trackingButton.setClickingTogglesState (false);
        trackingButton.setColour (TextButton::buttonOnColourId, theme::bad);
        trackingButton.setTooltip ("Tracking Mode: small buffer, slow plugins bypassed, and doubles, adlibs and heavy chains rest (same volume) "
                                   "while you record. Click again to restore everything.");
        trackingButton.onClick = [this]
        {
            auto on = ! session.isTrackingMode();
            auto summary = session.setTrackingMode (on);
            showMessage ((on ? "Tracking Mode on" : "Tracking Mode off") + String (summary.isNotEmpty() ? ": " + summary : String()));
        };
        bpmLabel.addMouseListener (this, false);
        keyLabel.setJustificationType (Justification::centred);
        keyLabel.setTooltip ("Key of the song (detected from the beat). Click to set it.");
        keyLabel.setMouseCursor (MouseCursor::PointingHandCursor);
        keyLabel.addMouseListener (this, false);
        tapButton.setTooltip ("Tap tempo: tap along on the beat 4+ times and the tempo follows (a 2 s pause starts over)");
        tapButton.onClick = [this] { tapTempo(); };
        addAndMakeVisible (tapButton);
        masterScope = std::make_unique<MasterScope> (session);
        addAndMakeVisible (*masterScope);
        vocalMeter = std::make_unique<VocalMeter> (session);
        addAndMakeVisible (*vocalMeter);
        earBreak = std::make_unique<EarBreak> (session, settings);
        addChildComponent (*earBreak);

        // Listen links: comments come back into the open session; links shared before keep working.
        ListenServer::get().attach (&session);
        BoothRemote::get().attach (&session);
        if (ListenServer::get().hasShares()) { String e; ListenServer::get().start (e); }
        bpmLabel.setTooltip ("Tempo. Drag up/down to change it in whole BPM (Shift: 0.1 steps). Double-click to type.");
        bpmLabel.setMouseCursor (MouseCursor::UpDownResizeCursor);
        session.onMessage = [this] (const String& m) { showMessage (m); };
        session.onBeforeSessionChange = [] { closeAllPitchEditors(); closeAllPsychoacousticZooms(); closeSpecialTools(); };
        counterShowsTime = settings.getBoolValue ("counterShowsTime", true);   // minutes:seconds by default
        positionLabel.setInterceptsMouseClicks (false, false);
        timeLabel.setInterceptsMouseClicks (false, false);
        loadRecordOptions();
        loopButton.setClickingTogglesState (false);
        loopButton.onClick = [this]
        {
            auto& t = session.getEdit().getTransport();
            t.looping = ! t.looping.get();
        };
        playButton.onColour = theme::good;
        metronomeButton.onClick = [this]
        {
            auto& o = session.recordOptions;
            o.metronome = ! o.metronome;
            saveRecordOptions();
            showMessage (! o.metronome ? "Metronome off."
                         : o.clickOnlyWhenRecording ? "Metronome on: it clicks while you record. Right-click the button to hear it while playing too."
                                                    : "Metronome on.");
        };
        metronomeButton.onRightClick = [this] { showMetronomeMenu(); };
        addAndMakeVisible (metronomeButton);

        sessionButton.setTooltip ("Session: recent sessions, new (pick a template), open, save as, version history, templates");
        importStemsButton.setTooltip ("Import stems: a folder of stems (beat, vocals, rough mix) into a ready-to-mix session, with a checkup");
        importStemsButton.onClick = [this] { showStemImport (ctx, stemImportWindow); };
        logoButton.onClick = [this] { if (startScreen == nullptr) showStartScreen(); };
        addAndMakeVisible (logoButton);
        addAndMakeVisible (importStemsButton);
        sessionButton.onClick = [this] { showSessionMenu(); };

        struct PageButton { ToolbarTab* tab; int page; const char* id; };
        for (auto pb : { PageButton { &editTab, editPage, "edit" }, PageButton { &mixTab, mixPage, "mix" },
                         PageButton { &masterTab, masterPage, "master" }, PageButton { &pluginsTab, pluginsPage, "plugins" },
                         PageButton { &diagnosticsTab, diagnosticsPage, "tests" }, PageButton { &audioTab, audioPage, "audio" },
                         PageButton { &themesTab, themesPage, "themes" } })
        {
            pb.tab->id = pb.id;
            pb.tab->onClick = [this, p = pb.page] { if (p == audioPage) showAudioPreferences(); else showPage (p); };
        }
        saveTab.id = "save";     saveTab.onClick   = [this] { saveFile (false); };
        bounceTab.id = "bounce"; bounceTab.onClick = [this] { bounce(); };
        helpTab.id = "help";     helpTab.onClick   = [this] { showShortcuts(); };

        for (auto* t : allTabs())
        {
            // A drag to reorder ends with a mouse-up over the tab: don't treat it as a click.
            auto click = t->onClick;
            t->onClick = [this, click]
            {
                if (std::exchange (suppressTabClick, false)) return;
                if (click) click();
            };
            t->onRightClick = [this, t] { showToolbarMenu (toolTabs.contains (t->id)); };
            t->onReorderDrag = [this, t] (const MouseEvent& e, bool finished) { reorderDrag (*t, e, finished); };
            addChildComponent (t);
        }
        loadToolbar();

        // Scan progress always reaches the status bar and the plugin list, whatever page is open.
        scanner.onProgress = [this] (const String& msg, int done, int total)
        {
            showMessage ("Scanning plugins: " + String (done) + " of " + String (total) + ". " + msg);
            if (auto* b = dynamic_cast<PluginBrowserView*> (page.get())) b->scanProgress (msg, done, total);
        };
        scanner.onFinished = [this] (int problems)
        {
            catalog.updateKnownPluginList (engine.getPluginManager().knownPluginList);
            showMessage (problems == 0 ? "Plugin scan finished." : "Plugin scan finished. " + String (problems) + " file(s) failed; see Plugins.");
            if (auto* b = dynamic_cast<PluginBrowserView*> (page.get())) b->scanFinished (problems);
        };

        themeView = std::make_unique<ThemeView> (ctx);

        for (auto* comp : std::initializer_list<Component*> { &deviceLabel, &messageLabel, &positionLabel, &timeLabel, &bpmLabel,
                                                             &toStartButton, &playButton, &stopButton, &recordButton, &loopButton,
                                                             &sessionButton, &recordOptionsButton, &trackingButton,
                                                             &keyLabel })
            addAndMakeVisible (comp);

        currentPage = settings.getIntValue ("page", editPage);
        if (currentPage > masterPage) currentPage = editPage;

        refreshLook();
        session.addChangeListener (this);
        setWantsKeyboardFocus (true);
        setSize (1500, 920);
        updateTitle();
        startTimerHz (20);

        // Space plays / stops even while a plugin window is in front.
        installPluginWindowKeys ([] (Component* w) { return isPluginWindow (w); },
                                 [safe = SafePointer<MainComponent> (this)]
                                 {
                                     if (safe != nullptr)
                                         safe->keyPressed (KeyPress (KeyPress::spaceKey));
                                 });

        MessageManager::callAsync ([safe = SafePointer<MainComponent> (this)] { if (safe) safe->startup(); });
    }

    std::unique_ptr<Component> MainComponent::createPage (int p)
    {
        switch (p)
        {
            case mixPage:         return std::make_unique<MixView> (ctx);
            case masterPage:      return std::make_unique<MasterView> (ctx);
            case pluginsPage:     return std::make_unique<PluginBrowserView> (ctx);
            case diagnosticsPage: return std::make_unique<AcceptanceView> (ctx);
            default:              return std::make_unique<EditView> (ctx);
        }
    }

    void MainComponent::showPage (int p)
    {
        currentPage = p;
        if (p <= masterPage)
            settings.setValue ("page", p);

        if (page != nullptr && page.get() == themeView.get())
        {
            removeChildComponent (themeView.get());
            page.release();   // the theme page is owned by themeView
        }
        page.reset();

        if (p == themesPage)
            page.reset (themeView.get());
        else
            page = createPage (p);

        addAndMakeVisible (*page);
        if (startScreen != nullptr) startScreen->toFront (true);   // a page switch never covers the start screen
        if (templateManager != nullptr) templateManager->toFront (true);

        for (auto* t : { &editTab, &mixTab, &masterTab, &pluginsTab, &diagnosticsTab, &audioTab, &themesTab })
            t->setToggleState (false, dontSendNotification);
        ToolbarTab* tabs[] = { &editTab, &mixTab, &masterTab, &pluginsTab, &diagnosticsTab, &audioTab, &themesTab };
        tabs[jlimit (0, 6, p)]->setToggleState (true, dontSendNotification);

        resized();
    }

    void MainComponent::useTheme (const String& name)
    {
        for (auto& t : ThemeView::allThemes())
        {
            if (t.name == name)
            {
                theme::apply (t);
                themeName = name;
                settings.setValue ("theme", name);
                refreshLook();
                showMessage ("Theme: " + name);
                return;
            }
        }
    }

    void MainComponent::refreshLook()
    {
        if (auto* lf = dynamic_cast<theme::LookAndFeel*> (&LookAndFeel::getDefaultLookAndFeel()))
            lf->refresh();

        deviceLabel.setFont (theme::mono (11.5f));
        deviceLabel.setColour (Label::textColourId, theme::dim);
        messageLabel.setFont (theme::ui (13.0f));
        messageLabel.setColour (Label::textColourId, theme::dim);
        positionLabel.setFont (theme::counter (21.0f));
        for (auto* l : { &positionLabel, &timeLabel, &bpmLabel, &keyLabel })
            l->setBorderSize ({});   // the LCD rows are tight: no extra padding pushing text into its neighbours
        positionLabel.setColour (Label::textColourId, theme::accent);
        timeLabel.setFont (theme::counter (11.5f));
        timeLabel.setColour (Label::textColourId, theme::dim);
        bpmLabel.setFont (theme::counter (17.0f));
        bpmLabel.setColour (Label::textColourId, theme::text);
        keyLabel.setFont (theme::counter (12.0f));
        keyLabel.setColour (Label::textColourId, theme::dim);
        playButton.onColour = theme::good;

        if (auto* w = getTopLevelComponent())
            if (auto* dw = dynamic_cast<DocumentWindow*> (w))
                dw->setBackgroundColour (theme::bg);

        showPage (currentPage);
        sendLookAndFeelChange();
        repaint();
    }

    MainComponent::~MainComponent()
    {
        if (ownsRunningMarker) paths::appSupport().getChildFile ("KORD is running.txt").deleteFile();   // closed normally
        removePluginWindowKeys();
        closeAllPsychoacousticZooms();
        closeSpecialTools();
        closeTimeMachine();
        BoothRemote::get().attach (nullptr);
        ListenServer::get().attach (nullptr);
        closeAllPitchEditors();
        for (auto& tool : localTools()) if (tool.closeAll) tool.closeAll();
        audioPreferences.reset();
        session.onBeforeSessionChange = nullptr;
        if (page.get() == themeView.get())
            page.release();
        page.reset();
        scanner.onProgress = nullptr;
        scanner.onFinished = nullptr;
        session.removeChangeListener (this);
        scanner.cancel();
        acceptance.cancel();
    }


    namespace
    {
        File runningMarkerFile()   { return paths::appSupport().getChildFile ("KORD is running.txt"); }
    }

    void MainComponent::updateRunningMarker()
    {
        if (! ownsRunningMarker) return;
        auto text = session.getFile().getFullPathName() + "\n" + (session.isUntitled() ? "untitled" : "saved") + "\n";
        if (text == runningMarkerText) return;
        runningMarkerText = text;
        runningMarkerFile().replaceWithText (text);
    }

    void MainComponent::offerCrashRestore (const String& sessionPath, bool wasUntitled, std::function<void()> otherwise)
    {
        // What can come back: the untitled work KORD just kept in "Unsaved" (made at this launch), or the saved
        // session with its autosave.
        File toOpen;
        String what;
        if (wasUntitled)
        {
            if (auto unsaved = session.listUnsaved(); ! unsaved.isEmpty()
                 && unsaved.getFirst().getCreationTime() > Time::getCurrentTime() - RelativeTime::minutes (5))
            {
                toOpen = unsaved.getFirst();
                what = "your untitled session (last autosaved " + unsaved.getFirst().getLastModificationTime().formatted ("%H:%M") + ")";
            }
        }
        else if (File f (sessionPath); f.existsAsFile())
        {
            toOpen = f;
            auto autosave = session.autosaveFileFor (f);
            auto newest = autosave.existsAsFile() && autosave.getLastModificationTime() > f.getLastModificationTime() ? autosave : f;
            what = f.getFileNameWithoutExtension() + " (last backup " + newest.getLastModificationTime().formatted ("%H:%M") + ")";
        }

        if (toOpen == File()) { otherwise(); return; }
        Logger::outputDebugString ("KORD: last run didn't close normally, offering to restore " + toOpen.getFullPathName());

        AlertWindow::showOkCancelBox (MessageBoxIconType::WarningIcon, "KORD closed unexpectedly",
            "Restore what you were working on?\n\n" + what + "\n\n"
            "KORD opens the newest backup it has. The older save stays in the session's Backups folder.",
            "Restore last backup", "Start fresh", this,
            ModalCallbackFunction::create ([this, toOpen, otherwise] (int r)
            {
                if (r != 1) { otherwise(); return; }
                openWithRecovery (toOpen, false);
                updateRunningMarker();
            }));
    }

    void MainComponent::openDocument (const File& f)
    {
        if (! startupDone) { pendingDocument = f; return; }
        closeStartScreen();
        openRecent (f);
    }

    void MainComponent::restoreLastBackup()
    {
        auto versions = session.listVersions();
        SessionController::Version newest;
        for (auto& v : versions)
            if (v.kind != SessionController::Version::Kind::beforeRestore && v.kind != SessionController::Version::Kind::branch) { newest = v; break; }
        if (newest.file == File())
        {
            showMessage ("No backup of this session yet. KORD autosaves every 30 seconds once something changes.");
            return;
        }
        auto ago = Time::getCurrentTime() - newest.time;
        auto when = ago.inMinutes() < 1 ? String ("less than a minute ago")
                  : ago.inHours() < 1 ? String ((int) ago.inMinutes()) + " min ago"
                  : newest.time.formatted ("%d %b, %H:%M");
        AlertWindow::showOkCancelBox (MessageBoxIconType::QuestionIcon, "Restore last backup?",
            "Go back to the newest backup of this session, from " + when + ".\n\n"
            "What you have now is kept first, so you can go back to it in the Mix Time Machine.",
            "Restore", "Cancel", this,
            ModalCallbackFunction::create ([this, file = newest.file] (int r)
            {
                if (r != 1) return;
                String error;
                if (session.restoreVersion (file, error)) showMessage ("Restored the last backup.");
                else showMessage (error);
            }));
    }

    //==========================================================================
    void MainComponent::startup()
    {
        // 0. Did KORD close normally last time? (Read before this run writes its own marker.)
        String crashedPath;
        bool crashedUntitled = false, crashed = false;
        if (auto marker = runningMarkerFile(); marker.existsAsFile())
        {
            auto lines = StringArray::fromLines (marker.loadFileAsString());
            crashed = true;
            crashedPath = lines[0];
            crashedUntitled = lines[1] == "untitled";
        }
        ownsRunningMarker = true;
        updateRunningMarker();
        auto afterChecks = [this, crashed, crashedPath, crashedUntitled]
        {
            startupDone = true;
            if (pendingDocument.existsAsFile())   // opened from Finder: that session, not the start screen
            {
                auto f = pendingDocument;
                pendingDocument = File();
                openRecent (f);
                return;
            }
            if (crashed) offerCrashRestore (crashedPath, crashedUntitled, [this] { showStartScreen(); });
            else showStartScreen();
        };

        // 1. Did the last run crash inside a plugin?
        if (auto leftover = CrashJournal::takeLeftoverEntry())
        {
            auto name = leftover->pluginName.isNotEmpty() ? leftover->pluginName : String ("a plugin");
            auto uid = leftover->pluginUid;

            AlertWindow::showOkCancelBox (MessageBoxIconType::WarningIcon, "KORD closed unexpectedly",
                "KORD quit while " + leftover->action + " for " + name + ".\n\n"
                "Block this plugin so your session can open without it? Its settings stay in the session, "
                "and you can unblock it later in the Plugins tab.",
                "Block it", "Don't block", this,
                ModalCallbackFunction::create ([this, uid, name, afterChecks] (int result)
                {
                    if (result == 1 && uid.isNotEmpty())
                    {
                        catalog.setBlocked (uid, true);
                        showMessage (name + " is blocked.");
                    }
                    afterChecks();
                }));
        }
        else
        {
            afterChecks();
        }

        // 2. Scan anything new or changed (including Waves updates) in the background.
        startBackgroundScan();
    }

    void MainComponent::startBackgroundScan()
    {
        if (scanner.isScanning())
            return;

        auto work = catalog.findWork (false, false);
        if (work.empty())
            return;

        auto first = catalog.getAllPlugins().isEmpty();
        scanner.start (std::move (work));
        showMessage (first ? "First run: scanning your plugins in the background. WaveShells take a minute or two."
                           : "Found new or updated plugins. Scanning them in the background.");
    }

    void MainComponent::openLastSessionOrRecover()
    {
        File last (settings.getValue ("lastSession"));
        if (last.existsAsFile())
            openWithRecovery (last);
    }

    void MainComponent::openRecent (const File& f)
    {
        // Nothing gets lost: the open session is saved first (an untitled one to KORD's own folder)
        if (session.hasUnsavedChanges())
        {
            String error;
            session.save (error);
        }
        openWithRecovery (f);
        if (session.getFile() == f)
        {
            settings.setValue ("lastSession", f.getFullPathName());
            addRecent (f);
        }
    }

    void MainComponent::addRecent (const File& f)
    {
        if (session.isUntitled() || ! f.existsAsFile())
            return;
        StringArray list;
        list.addLines (settings.getValue ("recentSessions"));
        list.removeString (f.getFullPathName());
        list.removeEmptyStrings();
        list.insert (0, f.getFullPathName());
        while (list.size() > 50)
            list.remove (list.size() - 1);
        settings.setValue ("recentSessions", list.joinIntoString ("\n"));
    }

    void MainComponent::showStartScreen()
    {
        StartScreen::Callbacks cb;
        auto later = [this] (std::function<void()> fn)
        {
            // Never delete the start screen from inside its own click.
            MessageManager::callAsync ([safe = SafePointer<MainComponent> (this), fn]
            {
                if (safe == nullptr) return;
                safe->closeStartScreen();
                fn();
            });
        };
        // Over a session you're working on (not the empty one KORD starts with), the choices make a
        // real new session: your song is saved first if it has changes, and Esc / Cancel keep it open.
        auto overSession = ! session.isUntitled() || session.hasUnsavedChanges();
        for (auto* t : session.getTracks()) overSession |= ! t->getClips().isEmpty();
        auto saveOpenSong = [this]
        {
            if (! session.isUntitled() && session.hasUnsavedChanges())
            {
                String error;
                if (session.save (error)) settings.setValue ("lastSession", session.getFile().getFullPathName());
            }
        };
        cb.blank = [this, later, overSession, saveOpenSong]
        {
            later ([this, overSession, saveOpenSong]
            {
                if (overSession)
                {
                    saveOpenSong();
                    session.newBlankSession();
                }
                showMessage ("Blank session. Session > Save as... gives it its own project folder.");
            });
        };
        if (overSession)
            cb.cancel = [later] { later ([] {}); };
        cb.fromTemplate = [this, later, saveOpenSong] (std::optional<File> t)
        {
            later ([this, t, saveOpenSong]
            {
                saveOpenSong();
                session.newSession (t);
                showMessage ("New session from " + (t.has_value() && t->existsAsFile() ? "\"" + t->getFileNameWithoutExtension() + "\"."
                                                                                     : String ("the vocal template.")));
            });
        };
        cb.open = [this, later] (const File& f) { later ([this, f] { openRecent (f); }); };
        cb.openOther = [this, later] { later ([this] { openFile(); }); };
        // The template manager opens over the start screen; picking a template there closes both.
        cb.templates = [this] { MessageManager::callAsync ([safe = SafePointer<MainComponent> (this)] { if (safe != nullptr) safe->showTemplateManager (0); }); };
        // The tour: keep (or start) a blank session, then walk through the window.
        cb.tour = [this, later, cbBlank = cb.blank, cbCancel = cb.cancel]
        {
            if (cbCancel) cbCancel(); else if (cbBlank) cbBlank();
            later ([this] { startTour(); });
        };

        // Recent sessions; the last one first even if it was saved before this list existed.
        StringArray recent;
        recent.addLines (settings.getValue ("recentSessions"));
        File last (settings.getValue ("lastSession"));
        if (last.existsAsFile() && ! last.isAChildOf (paths::appSupport()) && ! recent.contains (last.getFullPathName()))
            recent.insert (0, last.getFullPathName());
        // Untitled work from last time (kept, never deleted) goes first.
        if (auto unsaved = session.listUnsaved(); ! unsaved.isEmpty()
             && (last.isAChildOf (paths::appSupport()) || unsaved.getFirst().getLastModificationTime() > Time::getCurrentTime() - RelativeTime::days (2)))
            recent.insert (0, unsaved.getFirst().getFullPathName());
        recent.removeEmptyStrings();

        startScreen = std::make_unique<StartScreen> (std::move (cb), recent);
        addAndMakeVisible (*startScreen);
        resized();
        startScreen->grabKeyboardFocus();
    }

    void MainComponent::closeStartScreen()
    {
        startScreen.reset();
        grabKeyboardFocus();
    }

    void MainComponent::openWithRecovery (const File& last, bool askFirst)
    {
        if (! last.existsAsFile())
        {
            showMessage ("Not found: " + last.getFullPathName());
            return;
        }

        auto autosave = session.autosaveFileFor (last);
        auto useAutosave = autosave.existsAsFile() && autosave.getLastModificationTime() > last.getLastModificationTime();

        auto open = [this, last] (const File& f)
        {
            String error;
            if (session.openSession (f, error))
            {
                if (f != last)
                    session.saveAs (last, error);  // recovered autosave becomes the session again; old file is backed up
                settings.setValue ("lastSession", last.getFullPathName());
                addRecent (last);
                showMessage ("Opened " + last.getFileName() + (f != last ? " from its autosave." : "."));
            }
            else
            {
                showMessage (error);
            }
        };

        if (useAutosave && ! askFirst)
        {
            open (autosave);
        }
        else if (useAutosave)
        {
            AlertWindow::showOkCancelBox (MessageBoxIconType::QuestionIcon, "Recover unsaved changes?",
                last.getFileName() + " has an autosave newer than the last save. Open the autosave? "
                "The last saved version is kept in its Backups folder.",
                "Open autosave", "Open last save", this,
                ModalCallbackFunction::create ([open, last, autosave] (int r) { open (r == 1 ? autosave : last); }));
        }
        else
        {
            open (last);
        }
    }

    //==========================================================================
    void MainComponent::openFile()
    {
        chooser = std::make_unique<FileChooser> ("Open session", paths::defaultProjectsDir(), SessionController::projectWildcard());
        chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                              [this] (const FileChooser& fc)
        {
            auto f = fc.getResult();
            if (f == File())
                return;

            String error;
            if (session.openSession (f, error))
            {
                settings.setValue ("lastSession", f.getFullPathName());
                addRecent (f);
                showMessage ("Opened " + f.getFileName() + ".");
            }
            else
            {
                showMessage (error);
            }
        });
    }

    void MainComponent::saveFile (bool forceChooser, std::function<void()> whenSaved)
    {
        if (! forceChooser && session.getEditingTemplate() != File())
        {
            String error;
            auto t = session.getEditingTemplate();
            auto ok = session.saveEditedTemplate (error);
            showMessage (ok ? "Saved template \"" + t.getFileNameWithoutExtension() + "\" (no audio or automation kept)." : error);
            updateTitle();
            if (ok && whenSaved) { whenSaved(); return; }
            if (templateManager != nullptr) showTemplateManager();
            return;
        }

        if (! forceChooser && ! session.isUntitled())
        {
            String error;
            auto ok = session.save (error);
            showMessage (ok ? "Saved " + session.getFile().getFileName() + "." : error);
            if (ok && whenSaved) whenSaved();
            return;
        }

        chooser = std::make_unique<FileChooser> ("Save session as", paths::defaultProjectsDir().getChildFile ("My Song.kdp"),
                                                 "*.kdp");
        chooser->launchAsync (FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles
                                | FileBrowserComponent::warnAboutOverwriting,
                              [this, whenSaved] (const FileChooser& fc)
        {
            auto f = fc.getResult();
            if (f == File())
                return;

            String error;
            auto target = SessionController::projectFileFor (f);
            if (session.saveAs (target, error, true))
            {
                settings.setValue ("lastSession", session.getFile().getFullPathName());
                addRecent (session.getFile());
                showMessage (error.isNotEmpty() ? error
                                                : "Saved in its own project folder \"" + target.getParentDirectory().getFileName()
                                                    + "\" (session, Audio Files, Backups and Bounces all go there).");
                if (whenSaved) whenSaved();
            }
            else
            {
                showMessage (error);
            }
        });
    }

    void MainComponent::confirmQuit (std::function<void()> quitNow)
    {
        if (saveQuestion != nullptr && saveQuestion->isVisible()) { saveQuestion->toFront (true); return; }
        if (session.isRecording()) toggleRecord();   // keeps the take

        // Leave Tracking Mode first, so the normal buffer size is what gets remembered.
        if (session.isTrackingMode())
            session.setTrackingMode (false);

        auto finish = [this, quitNow]
        {
            settings.setValue ("lastSession", session.getFile().getFullPathName());
            settings.saveIfNeeded();
            quitNow();
        };

        // An untitled session you haven't done anything in has nothing to save.
        auto unsaved = session.hasUnsavedChanges();
        if (unsaved && session.isUntitled() && session.getEditingTemplate() == File() && ! session.canUndo())
        {
            unsaved = false;
            for (auto* t : session.getTracks()) unsaved |= ! t->getClips().isEmpty();
        }
        if (! unsaved) { finish(); return; }

        auto isTemplate = session.getEditingTemplate() != File();
        auto name = isTemplate ? "Template: " + session.getEditingTemplate().getFileNameWithoutExtension()
                  : session.isUntitled() ? String ("Untitled session") : session.getFile().getFileNameWithoutExtension();
        auto detail = ! isTemplate && session.isUntitled()
                        ? String ("This session has no name yet. Save lets you pick one and gives it its own project folder.")
                        : "You made changes since the last save" + (isTemplate ? String (".") : " at " + session.getFile().getLastModificationTime().formatted ("%H:%M") + ".")
                            + " If you don't save, they're lost.";
        saveQuestion = std::make_unique<SaveQuestion> (name, detail, [safe = SafePointer<MainComponent> (this), finish] (SaveQuestion::Answer a)
        {
            if (safe == nullptr) return;
            safe->saveQuestion.reset();
            if (a == SaveQuestion::Answer::save)     safe->saveFile (false, finish);
            if (a == SaveQuestion::Answer::dontSave)
            {
                // Without this, the next launch would bring the changes back from the autosave.
                safe->session.autosaveFileFor (safe->session.getFile()).deleteFile();
                finish();
            }
        });
        saveQuestion->open();
    }

    void MainComponent::showSpecialMenu()
    {
        String clip;
        if (session.selectedClip)
            if (auto c = session.selectedClip()) clip = c->getName();
        // Never delete the screen from inside its own click.
        auto later = [safe = SafePointer<MainComponent> (this)] (std::function<void (MainComponent&)> then)
        {
            MessageManager::callAsync ([safe, then]
            {
                if (safe == nullptr) return;
                safe->specialMenu.reset();
                safe->grabKeyboardFocus();
                if (then) then (*safe);
            });
        };
        specialMenu = std::make_unique<SpecialToolsMenu> (clip, [later] (SpecialTool t) { later ([t] (MainComponent& m) { showSpecialTool (m.ctx, t); }); },
                                                          [later] { later ({}); });
        addAndMakeVisible (*specialMenu);
        resized();
        specialMenu->grabKeyboardFocus();
    }

    void MainComponent::showSwitchedOff()
    {
        auto off = session.switchedOffInserts();
        if (off.isEmpty()) { showMessage ("Every plugin is on."); return; }
        StringArray lines;
        for (auto* p : off)
            lines.add ((p->getOwnerTrack() != nullptr ? p->getOwnerTrack()->getName() : String ("Master")) + ":  " + p->getName());
        auto extra = lines.size() - 18;
        if (extra > 0) { lines.removeRange (18, extra); lines.add ("...and " + String (extra) + " more"); }
        AlertWindow::showOkCancelBox (MessageBoxIconType::QuestionIcon, "Switched-off plugins",
            lines.joinIntoString ("\n") + "\n\nSome of these may be off on purpose. Cmd+Z puts them back the way they were.",
            "Switch all on", "Leave them off", this,
            ModalCallbackFunction::create ([this] (int r)
            {
                if (r == 1) showMessage ("Switched on " + String (session.switchOnInserts()) + " plugin(s).");
            }));
    }

    //==========================================================================
    void MainComponent::showMessage (const String& m)
    {
        messageLabel.setText (m, dontSendNotification);
    }

    void MainComponent::updateTitle()
    {
        auto name = session.isUntitled() ? String ("Untitled session") : session.getFile().getFileNameWithoutExtension();
        auto unsaved = session.hasUnsavedChanges();
        String detail;
        if (auto t = session.getEditingTemplate(); t != File())
        {
            sessionButton.setState ("Template: " + t.getFileNameWithoutExtension(),
                                    SessionController::templateKindName (SessionController::templateKindOf (t))
                                        + (unsaved ? " template, unsaved: Cmd+S saves the template" : " template: Cmd+S saves it"), unsaved);
            return;
        }
        if (session.isUntitled())  detail = "Not saved yet: Save gives it a project folder";
        else if (unsaved)          detail = "Unsaved changes";
        else                       detail = "Saved " + session.getFile().getLastModificationTime().formatted ("%H:%M")
                                            + "  in " + session.getFile().getParentDirectory().getFileName();
        sessionButton.setState (name, detail, unsaved);
    }

    void MainComponent::showSessionMenu()
    {
        PopupMenu m;

        // The last 10 sessions you opened, then "More" for the rest
        StringArray recent;
        recent.addLines (settings.getValue ("recentSessions"));
        recent.removeEmptyStrings();
        recent.removeString (session.getFile().getFullPathName());
        for (int i = recent.size(); --i >= 0;)
            if (! File (recent[i]).existsAsFile()) recent.remove (i);
        auto recentLabel = [] (const File& f)
        {
            return f.getFileNameWithoutExtension() + "   (" + f.getLastModificationTime().formatted ("%d %b %Y") + ")";
        };
        if (! recent.isEmpty())
        {
            m.addSectionHeader ("RECENT");
            for (int i = 0; i < jmin (10, recent.size()); ++i)
                m.addItem (1000 + i, recentLabel (File (recent[i])));
            if (recent.size() > 10)
            {
                PopupMenu more;
                for (int i = 10; i < recent.size(); ++i)
                    more.addItem (1000 + i, recentLabel (File (recent[i])));
                more.addSeparator();
                more.addItem (2, "Browse for another session...");
                m.addSubMenu ("More... (" + String (recent.size() - 10) + ")", more);
            }
            m.addSeparator();
        }
        m.addItem (1, "New session...  (choose a template)");
        m.addItem (2, "Open...");
        m.addItem (11, "Import stems...  (a folder of stems into a ready-to-mix session)");
        m.addItem (13, "Share a listen link...  (the artist plays it on their phone and comments)");
        m.addItem (14, String (BoothRemote::get().isOn() ? "Booth remote (on)..." : "Booth remote...") + "  (the artist records from their phone in the booth)");
        for (size_t t = 0; t < localTools().size(); ++t)
            m.addItem (900 + (int) t, localTools()[t].name + "...  (" + localTools()[t].description + ")");
        m.addSeparator();
        m.addItem (3, "Save");
        m.addItem (4, "Save as...");
        m.addItem (16, "Rename session...", session.getEditingTemplate() == File() && ! session.isRecording());
        if (auto off = session.switchedOffInserts(); ! off.isEmpty())
            m.addItem (17, String (off.size()) + (off.size() == 1 ? " plugin is" : " plugins are") + " switched off...  (see which, or switch them all on)");
        m.addItem (15, "Restore last backup...  (the newest autosave or backup)");
        m.addItem (8, "Mix Time Machine...  (versions, A/B, branches)");
        m.addItem (10, "Song checklist...  (Cmd+Shift+K)");
        m.addItem (12, "Ear-break reminder...  (" + (earBreak->intervalMinutes() > 0 ? "every " + String (earBreak->intervalMinutes()) + " min" : String ("off")) + ")");
        {
            int64 bytes = 0;
            auto n = session.trashFileCount (&bytes);
            m.addItem (9, n > 0 ? "Empty the Trash folder (" + String (n) + " deleted take" + (n == 1 ? "" : "s") + ", " + File::descriptionOfSizeInBytes (bytes) + ")..."
                                : String ("Empty the Trash folder (empty)"), n > 0);
        }
        m.addSeparator();
        m.addItem (5, "Undo (Cmd+Z)", session.canUndo());
        m.addItem (6, "Redo (Cmd+Shift+Z)", session.canRedo());
        m.addSeparator();
        if (auto t = session.getEditingTemplate(); t != File())
            m.addItem (31, "Save template \"" + t.getFileNameWithoutExtension() + "\"  (Cmd+S)");
        m.addItem (30, "Templates...  (recording, mixing, mastering)");
        m.addItem (7, "Save this project as a template...");
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&sessionButton), [this, recent] (int r)
        {
            if (r >= 900 && r - 900 < (int) localTools().size()) { localTools()[(size_t) (r - 900)].open (ctx); return; }
            if (r == 1) showStartScreen();
            if (r == 2) openFile();
            if (r == 3) saveFile (false);
            if (r == 4) saveFile (true);
            if (r == 16) renameSession();
            if (r == 17) showSwitchedOff();
            if (r == 8) showTimeMachine (ctx);
            if (r == 15) restoreLastBackup();
            if (r == 9) confirmEmptyTrash (ctx);
            if (r == 10) showSongChecklist (ctx, checklistWindow);
            if (r == 11) showStemImport (ctx, stemImportWindow);
            if (r == 12) earBreak->showOptions (&sessionButton);
            if (r == 13) showListenShare (ctx, listenWindow);
            if (r == 14) showBoothRemote (ctx, boothWindow);
            if (r >= 1000 && r - 1000 < recent.size()) openRecent (File (recent[r - 1000]));
            if (r == 5) session.undo();
            if (r == 6) session.redo();
            if (r == 30) showTemplateManager();
            if (r == 31) saveFile (false);
            if (r == 7)  promptSaveAsTemplate (session.getEditingTemplate() != File() ? SessionController::templateKindOf (session.getEditingTemplate()) : 0);
        });
    }

    void MainComponent::saveOpenSongFirst()
    {
        if (! session.isUntitled() && session.hasUnsavedChanges())
        {
            String error;
            if (session.save (error)) settings.setValue ("lastSession", session.getFile().getFullPathName());
        }
    }

    void MainComponent::showTemplateManager (int kind)
    {
        if (kind < 0)
            kind = session.getEditingTemplate() != File() ? SessionController::templateKindOf (session.getEditingTemplate()) : 0;

        // Every choice runs after the window is gone (never delete it from inside its own click).
        auto later = [this] (std::function<void()> fn)
        {
            MessageManager::callAsync ([safe = SafePointer<MainComponent> (this), fn]
            {
                if (safe == nullptr) return;
                safe->closeTemplateManager();
                if (safe->startScreen != nullptr) safe->closeStartScreen();
                fn();
            });
        };

        TemplateManager::Callbacks cb;
        cb.use = [this, later] (int k, const File& f)
        {
            later ([this, k, f]
            {
                saveOpenSongFirst();
                if (f == File()) session.newBuiltInSession (k);
                else             session.newSession (f);
                showMessage ("New session from \"" + (f == File() ? SessionController::builtInName (k) : f.getFileNameWithoutExtension()) + "\".");
            });
        };
        cb.edit = [this, later] (int k, const File& f)
        {
            later ([this, k, f]
            {
                saveOpenSongFirst();
                if (f == File())
                {
                    auto target = SessionController::templatesFolder (k).getNonexistentChildFile ("My " + SessionController::builtInName (k).toLowerCase(), ".kdp", true);
                    session.customizeBuiltIn (k, target);
                    showMessage ("Your own copy of \"" + SessionController::builtInName (k) + "\": change tracks, plugins and levels, then Cmd+S saves it as \""
                                 + target.getFileNameWithoutExtension() + "\". Rename it in Session > Templates.");
                }
                else
                {
                    session.editTemplate (f);
                    showMessage ("Editing template \"" + f.getFileNameWithoutExtension() + "\": change tracks, plugins and levels, then Cmd+S saves the template. "
                                 "Opening or starting another session stops editing.");
                }
                updateTitle();
            });
        };
        cb.saveCurrent = [this] (int k) { promptSaveAsTemplate (k); };
        cb.message = [this] (const String& m) { showMessage (m); };
        cb.close = [this]
        {
            MessageManager::callAsync ([safe = SafePointer<MainComponent> (this)] { if (safe != nullptr) safe->closeTemplateManager(); });
        };

        templateManager = std::make_unique<TemplateManager> (std::move (cb), kind);
        addAndMakeVisible (*templateManager);
        resized();
        templateManager->grabKeyboardFocus();
    }

    void MainComponent::closeTemplateManager()
    {
        templateManager.reset();
        if (startScreen != nullptr) startScreen->grabKeyboardFocus();
        else                        grabKeyboardFocus();
    }

    void MainComponent::promptSaveAsTemplate (int kind)
    {
        auto* w = new AlertWindow ("Save as template",
                                   "Keeps this project's tracks, buses, returns, plugins (with settings), sends and fader levels. "
                                   "Leaves out the audio, automation and key, so it's ready for the next song.",
                                   MessageBoxIconType::NoIcon);
        auto suggested = session.isUntitled() ? String ("My Template") : session.getFile().getFileNameWithoutExtension() + " template";
        w->addTextEditor ("name", suggested, "Template name:");
        w->addComboBox ("kind", { "Recording", "Mixing", "Mastering" }, "Kind:");
        if (auto* box = w->getComboBoxComponent ("kind")) box->setSelectedItemIndex (jlimit (0, 2, kind), dontSendNotification);
        w->addButton ("Save", 1, KeyPress (KeyPress::returnKey));
        w->addButton ("Save and use for new sessions", 2);
        w->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        w->enterModalState (true, ModalCallbackFunction::create ([this, w] (int result)
        {
            if (result == 0) return;
            String error;
            auto name = w->getTextEditorContents ("name");
            auto k = w->getComboBoxComponent ("kind") != nullptr ? w->getComboBoxComponent ("kind")->getSelectedItemIndex() : 0;
            if (session.saveAsTemplate (name, result == 2, error, k))
            {
                showMessage ("Saved " + SessionController::templateKindName (k).toLowerCase() + " template \"" + name.trim() + "\""
                             + (result == 2 ? ". New sessions now start from it." : ". Find it in Session > Templates."));
                if (templateManager != nullptr) showTemplateManager (k);
            }
            else
                showMessage (error);
        }), true);
    }

    void MainComponent::changeListenerCallback (ChangeBroadcaster*) { updateTitle(); }

    void MainComponent::timerCallback()
    {
        updateRunningMarker();
        if (lookRefreshPending)
        {
            lookRefreshPending = false;
            refreshLook();
        }

        updateTitle();
        auto& transport = session.getEdit().getTransport();
        playButton.setToggleState (transport.isPlaying(), dontSendNotification);
        loopButton.setToggleState (transport.looping.get(), dontSendNotification);
        metronomeButton.setToggleState (session.recordOptions.metronome, dontSendNotification);
        session.wrapAtSongEnd();

        // Bars.beats.sixteenths and clock time
        auto t = transport.getPosition().inSeconds();
        auto beatS = 60.0 / jmax (20.0, session.getBpm());
        auto beats = t / beatS;
        auto bar = (int) std::floor (beats / 4.0) + 1;
        auto beat = (int) std::floor (std::fmod (beats, 4.0)) + 1;
        auto sixteenth = (int) std::floor (std::fmod (beats, 1.0) * 4.0) + 1;
        auto bars = String (bar).paddedLeft (' ', 3) + " . " + String (beat) + " . " + String (sixteenth);
        auto mins = (int) (t / 60.0);
        auto clock = String (mins) + ":" + String (std::fmod (t, 60.0), 3).paddedLeft ('0', 6);
        positionLabel.setText (counterShowsTime ? clock : bars, dontSendNotification);
        timeLabel.setText (counterShowsTime ? bars : clock, dontSendNotification);

        recordButton.setToggleState (session.isRecording(), dontSendNotification);
        trackingButton.setToggleState (session.isTrackingMode(), dontSendNotification);
        if (! bpmLabel.isBeingEdited())
        {
            auto bpm = session.getBpm();
            bpmLabel.setText ((std::abs (bpm - std::round (bpm)) < 0.001 ? String ((int) std::round (bpm)) : String (bpm, 1)) + " BPM", dontSendNotification);
        }

        {
            auto key = session.getKeyName();
            auto shortKey = key.isEmpty() ? String ("key ?") : key.replace (" minor", " min").replace (" major", " maj");
            if (keyLabel.getText() != shortKey)
                keyLabel.setText (shortKey, dontSendNotification);
        }

        auto& dm = engine.getDeviceManager();
        if (auto* device = dm.deviceManager.getCurrentAudioDevice())
        {
            // Dropouts: the computer didn't finish an audio buffer in time. Each one is a click,
            // and many in a row sound like distortion, so make them impossible to miss.
            auto xruns = device->getXRunCount();
            if (device != lastDevice || xruns < lastXRuns)
            {
                lastDevice = device;
                lastXRuns = xruns;
                dropoutsSinceReset = 0;
            }
            if (xruns > lastXRuns)
            {
                dropoutsSinceReset += xruns - lastXRuns;
                lastXRuns = xruns;
                lastDropoutTime = Time::getMillisecondCounter();
                if (Time::getMillisecondCounter() - lastDropoutWarning > 15000)
                {
                    lastDropoutWarning = Time::getMillisecondCounter();
                    auto buffer = device->getCurrentBufferSizeSamples();
                    showMessage ("Audio is dropping out (CPU can't keep up at " + String (buffer) + " samples): that crackle sounds like distortion. "
                                 + (buffer < 256 ? "Raise the buffer to 256" : "Freeze heavy tracks")
                                 + (session.isTrackingMode() ? " or turn off TRACKING." : ".")
                                 + " Audio > Troubleshoot (Cmd+,) shows why.");
                }
            }

            // Bluetooth headsets drop to 8-24 kHz "headset mode" whenever their mic is in use
            // (AirPods do this): everything then sounds muffled and crunchy.
            if (device->getCurrentSampleRate() < 44100.0 && ! warnedLowRate)
            {
                warnedLowRate = true;
                showMessage (device->getName() + " is running at " + String (device->getCurrentSampleRate() / 1000.0, 0)
                             + " kHz (Bluetooth headset mode): audio will sound muffled and distorted. Use your Scarlett (Audio, Cmd+,).");
            }
            if (device->getCurrentSampleRate() >= 44100.0)
                warnedLowRate = false;

            // Master clipping: say so once (not on every click), and mark the MASTER tab.
            if (auto* guard = session.masterGuard())
            {
                auto masterClips = guard->meter().clipCount();
                if (masterClips < lastMasterClips) lastMasterClips = 0;   // meters were reset
                if (masterClips > lastMasterClips && ! guard->limiterOn.get()
                     && Time::getMillisecondCounter() - lastClipWarning > 20000)
                {
                    lastClipWarning = Time::getMillisecondCounter();
                    showMessage ("The master is clipping (" + String (masterClips) + "x). Pull the master fader down, or turn on "
                                 "the Safety limiter on the MASTER page (Cmd+3).");
                }
                lastMasterClips = masterClips;
                masterTab.setAlert (masterClips > 0 && ! guard->limiterOn.get());
            }

            auto recent = Time::getMillisecondCounter() - lastDropoutTime < 3000 && dropoutsSinceReset > 0;
            deviceLabel.setColour (Label::textColourId, recent ? theme::bad : theme::dim);
            deviceLabel.setText (device->getName() + "   " + String (device->getCurrentSampleRate() / 1000.0, 1) + " kHz   "
                                 + String (device->getCurrentBufferSizeSamples()) + " smp   CPU "
                                 + String (roundToInt (dm.deviceManager.getCpuUsage() * 100.0)) + "%"
                                 + (dropoutsSinceReset > 0 ? "   " + String (dropoutsSinceReset) + " dropouts" : String()),
                                 dontSendNotification);
        }
        else
            deviceLabel.setText ("No audio device", dontSendNotification);
    }

    bool MainComponent::keyPressed (const KeyPress& key)
    {
        if (InsertSlot::handleKeyForHoveredSlot (key))   // Cmd+C/V/D on a plugin slot under the mouse
            return true;

        for (auto& tool : localTools())
            if (tool.key.isValid() && key == tool.key) { tool.open (ctx); return true; }

        auto& transport = session.getEdit().getTransport();
        if (key == KeyPress::spaceKey)
        {
            if (session.isRecording() || session.isPlaying()) session.stopTransport();
            else session.togglePlay();
            return true;
        }
        if (key == KeyPress (',', ModifierKeys::commandModifier, 0))
        {
            showAudioPreferences();
            return true;
        }
        if (key.getModifiers().isCommandDown() && (key.getKeyCode() == 'z' || key.getKeyCode() == 'Z'))
        {
            auto ok = key.getModifiers().isShiftDown() ? session.redo() : session.undo();
            showMessage (ok ? (key.getModifiers().isShiftDown() ? "Redo" : "Undo") : "Nothing to undo");
            return true;
        }
        // Option/Alt+R: play and record at once (on a Mac, Option+R types the (R) symbol).
        if (key.getModifiers().isAltDown() && (key.getKeyCode() == 'r' || key.getKeyCode() == 'R' || key.getTextCharacter() == 0x00AE))
        {
            toggleRecord();
            return true;
        }
        if (key == KeyPress::returnKey)                                  { transport.setPosition (te::TimePosition()); return true; }
        if (key == KeyPress ('l', 0, 'l'))                               { transport.looping = ! transport.looping.get(); return true; }
        if (key == KeyPress ('b', ModifierKeys::commandModifier, 0))     { bounce(); return true; }
        if (key == KeyPress ('a', ModifierKeys::commandModifier | ModifierKeys::shiftModifier, 0))
        {
            if (auto* ev = dynamic_cast<EditView*> (page.get())) ev->automateLastTweaked (false);
            else ctx.showMessage ("Open the Edit page to automate the last tweaked knob.");
            return true;
        }
        if (key == KeyPress ('r', ModifierKeys::commandModifier | ModifierKeys::shiftModifier, 0))
        {
            captureNow();
            return true;
        }
        // A running take shootout: K / Enter / Esc keep the take that plays, wherever the keyboard focus is
        if (session.isShootoutRunning() && (key == KeyPress ('k') || key == KeyPress (KeyPress::returnKey) || key == KeyPress (KeyPress::escapeKey)))
        {
            session.stopShootout (true);
            return true;
        }
        if (key == KeyPress ('k', ModifierKeys::commandModifier | ModifierKeys::shiftModifier, 0))
        {
            showSongChecklist (ctx, checklistWindow);
            return true;
        }
        if (key == KeyPress ('l', ModifierKeys::commandModifier, 0))
        {
            if (currentPage != editPage) showPage (editPage);
            if (auto* ev = dynamic_cast<EditView*> (page.get())) ev->toggleLyrics();
            return true;
        }
        if (key == KeyPress ('m', 0, 'm'))
        {
            // A section marker at the playhead, on the nearest beat (tap it while the song plays).
            auto beat = 60.0 / jmax (20.0, session.getBpm());
            auto at = std::round (transport.getPosition().inSeconds() / beat) * beat;
            session.beginAction ("Add marker");
            auto index = session.addMarker (at);
            auto markers = session.getMarkers();
            if (isPositiveAndBelow (index, (int) markers.size()))
                showMessage ("Marker \"" + markers[(size_t) index].name + "\" at bar " + session.barLabel (at).upToFirstOccurrenceOf (".", false, false)
                             + ". Double-click it in the SECTIONS strip to rename; right-click to copy or move the section.");
            return true;
        }
        if (key == KeyPress ('t', 0, 't'))
            if (auto* ev = dynamic_cast<EditView*> (page.get()); ev != nullptr && ev->tapLyrics())
                return true;
        if (key.getTextCharacter() == '?')                               { showShortcuts(); return true; }
        if (key == KeyPress ('c', 0, 'c') || key == KeyPress ('v', 0, 'v'))
        {
            if (auto* ev = dynamic_cast<EditView*> (page.get())) ev->setTool (key.getKeyCode() == 'c' || key.getKeyCode() == 'C');
            return true;
        }
        if (key == KeyPress ('x', 0, 'x'))
        {
            if (auto* ev = dynamic_cast<EditView*> (page.get())) ev->toggleMixerDock();
            return true;
        }
        if (key == KeyPress ('=', ModifierKeys::commandModifier, 0))     { showPage (currentPage == mixPage ? editPage : mixPage); return true; }
        if (key == KeyPress ('1', ModifierKeys::commandModifier, 0))     { showPage (editPage); return true; }
        if (key == KeyPress ('2', ModifierKeys::commandModifier, 0))     { showPage (mixPage); return true; }

        if (key == KeyPress ('s', ModifierKeys::commandModifier, 0))     { saveFile (false); return true; }
        if (key == KeyPress ('s', ModifierKeys::commandModifier | ModifierKeys::shiftModifier, 0)) { saveFile (true); return true; }
        if (key == KeyPress ('o', ModifierKeys::commandModifier, 0))     { openFile(); return true; }
        if (key == KeyPress ('t', ModifierKeys::commandModifier | ModifierKeys::altModifier, 0)) { session.addTrack(); return true; }
        // Clip shortcuts (Cmd+C, Cmd+V, Delete...) also after a click on a toolbar button
        if (auto* ev = dynamic_cast<EditView*> (page.get())) return ev->playlistKey (key);
        return false;
    }

    void MainComponent::toggleRecord()
    {
        if (session.isRecording())
        {
            session.stopTransport();
            showMessage ("Recording stopped.");
            return;
        }

        if (session.getInputNames().isEmpty())
        {
            showMessage ("No audio input available. Connect your interface and enable its inputs in Audio setup.");
            return;
        }

        session.startRecording();
        auto& o = session.recordOptions;
        String what = "Recording";
        if (o.countInBars > 0) what << " after a " << o.countInBars << "-bar count-in";
        if (o.preRollBars > 0) what << ", " << o.preRollBars << "-bar pre-roll";
        if (o.punch)           what << ", punching in/out on the loop range";
        showMessage (what + ". Space or Option+R stops.");
    }

    void MainComponent::loadRecordOptions()
    {
        auto& o = session.recordOptions;
        o.countInBars = settings.getIntValue ("countInBars", 1);
        o.preRollBars = settings.getIntValue ("preRollBars", 0);
        o.punch = settings.getBoolValue ("punch", false);
        o.metronome = settings.getBoolValue ("metronome", true);
        o.clickOnlyWhenRecording = settings.getBoolValue ("clickOnlyWhenRecording", true);
        o.returnToStart = settings.getBoolValue ("returnToStart", true);
        o.preRecordSeconds = settings.getIntValue ("preRecordSeconds", 5);
        session.applyClickSettings();
    }

    void MainComponent::saveRecordOptions()
    {
        auto& o = session.recordOptions;
        settings.setValue ("countInBars", o.countInBars);
        settings.setValue ("preRollBars", o.preRollBars);
        settings.setValue ("punch", o.punch);
        settings.setValue ("metronome", o.metronome);
        settings.setValue ("clickOnlyWhenRecording", o.clickOnlyWhenRecording);
        settings.setValue ("returnToStart", o.returnToStart);
        settings.setValue ("preRecordSeconds", o.preRecordSeconds);
        session.applyClickSettings();
        repaint();
    }

    void MainComponent::showMetronomeMenu()
    {
        auto& o = session.recordOptions;
        PopupMenu m;
        m.addSectionHeader ("Metronome");
        m.addItem (1, "Off", true, ! o.metronome);
        m.addItem (2, "While recording", true, o.metronome && o.clickOnlyWhenRecording);
        m.addItem (3, "While recording and playing", true, o.metronome && ! o.clickOnlyWhenRecording);
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&metronomeButton), [this] (int r)
        {
            if (r == 0) return;
            session.recordOptions.metronome = r != 1;
            if (r != 1) session.recordOptions.clickOnlyWhenRecording = r == 2;
            saveRecordOptions();
        });
    }

    void MainComponent::renameSession()
    {
        if (session.isUntitled())   // it gets its name with the first save
        {
            showMessage ("This session has no name yet: save it and give it one.");
            saveFile (true);
            return;
        }
        auto old = session.getFile();
        auto* w = new AlertWindow ("Rename session", "Your recordings, backups and version history stay with it.", MessageBoxIconType::NoIcon);
        w->addTextEditor ("name", old.getFileNameWithoutExtension(), "Name:");
        w->addButton ("Rename", 1, KeyPress (KeyPress::returnKey));
        w->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        w->enterModalState (true, ModalCallbackFunction::create ([this, w, old] (int result)
        {
            if (result == 0 || session.getFile() != old) return;
            String error;
            if (! session.renameSession (w->getTextEditorContents ("name"), error)) { showMessage (error); return; }

            auto now = session.getFile();
            StringArray recent;
            recent.addLines (settings.getValue ("recentSessions"));
            recent.removeString (old.getFullPathName());
            settings.setValue ("recentSessions", recent.joinIntoString ("\n"));
            settings.setValue ("lastSession", now.getFullPathName());
            addRecent (now);
            ListenServer::get().sessionRenamed (old, now);
            updateTitle();
            showMessage ("Renamed to \"" + now.getFileNameWithoutExtension() + "\". Its project folder is still called \""
                         + now.getParentDirectory().getFileName() + "\", so no recording goes missing.");
        }), true);
    }

    void MainComponent::showRecordOptions()
    {
        auto& o = session.recordOptions;
        PopupMenu m;
        m.addSectionHeader ("Count-in");
        m.addItem (1, "Off", true, o.countInBars == 0);
        m.addItem (2, "1 bar", true, o.countInBars == 1);
        m.addItem (3, "2 bars", true, o.countInBars == 2);
        m.addSectionHeader ("Pre-roll");
        m.addItem (11, "Off", true, o.preRollBars == 0);
        m.addItem (12, "1 bar", true, o.preRollBars == 1);
        m.addItem (13, "2 bars", true, o.preRollBars == 2);
        m.addSeparator();
        m.addItem (21, "Punch in/out on the loop range (shift-drag the ruler)", true, o.punch);
        m.addSeparator();
        m.addItem (41, "Return to start position on stop", true, o.returnToStart);
        m.addSectionHeader ("Pre-record (keep what you sang just before pressing record)");
        m.addItem (51, "Off", true, o.preRecordSeconds == 0);
        m.addItem (52, "5 seconds", true, o.preRecordSeconds == 5);
        m.addItem (53, "10 seconds", true, o.preRecordSeconds == 10);
        m.addItem (54, "30 seconds", true, o.preRecordSeconds == 30);
        m.addSeparator();
        m.addItem (61, "Capture what I just sang (last 30 s)    Cmd+Shift+R");
        m.addItem (71, "Input level check...  (sets your Scarlett gain)");

        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&recordOptionsButton), [this] (int r)
        {
            auto& opt = session.recordOptions;
            if (r >= 1 && r <= 3)   opt.countInBars = r - 1;
            if (r >= 11 && r <= 13) opt.preRollBars = r - 11;
            if (r == 21)            opt.punch = ! opt.punch;
            if (r == 41)            opt.returnToStart = ! opt.returnToStart;
            if (r >= 51 && r <= 54) opt.preRecordSeconds = std::array<int, 4> { 0, 5, 10, 30 }[(size_t) (r - 51)];
            if (r == 61)            { captureNow(); return; }
            if (r == 71)            { levelcheck::show (ctx); return; }
            if (r != 0)
            {
                saveRecordOptions();
                session.notifyChanged();
            }
        });
    }

    void MainComponent::mouseDrag (const MouseEvent& e)
    {
        if (e.eventComponent == this && draggingSection.isNotEmpty())
        {
            if (! sectionMoved && e.getDistanceFromDragStart() < 6) return;
            sectionMoved = true;
            setMouseCursor (MouseCursor::DraggingHandCursor);
            int w = 0;
            for (auto& p : placedSections) if (p.id == draggingSection) w = p.area.getWidth();
            dragX = e.mods.isAltDown() ? e.x - dragGrab : snapSectionX (draggingSection, e.x - dragGrab, w);   // Option: no snapping
            overDock = dockDrop.contains (e.getPosition());
            if (e.mods.isAltDown()) snapGuideX = -1;
            resized();
            repaint (toolbarBounds());
            return;
        }

        // Drag the tempo: whole BPM steps, Shift for 0.1
        if (e.eventComponent != &bpmLabel || bpmLabel.isBeingEdited())
            return;

        auto dy = -e.getDistanceFromDragStartY();
        if (! bpmDragging && std::abs (dy) < 2)
            return;

        if (! bpmDragging)
        {
            bpmDragging = true;
            session.beginAction ("Change tempo");
        }

        auto fine = e.mods.isShiftDown();
        auto value = bpmDragStart + (fine ? 0.1 : 1.0) * (double) (dy / 4);
        value = fine ? std::round (value * 10.0) / 10.0 : std::round (value);
        value = jlimit (40.0, 300.0, value);

        if (std::abs (value - session.getBpm()) > 0.001)
        {
            session.setBpm (value);
            bpmLabel.setText (String (value, fine ? 1 : 0) + " BPM", dontSendNotification);
        }
    }

    void MainComponent::mouseUp (const MouseEvent& e)
    {
        if (draggingSection.isNotEmpty())
        {
            auto id = draggingSection;
            auto moved = sectionMoved;
            setMouseCursor (MouseCursor::NormalCursor);
            if (moved && overDock)
            {
                overDock = false;
                draggingSection = {};
                dragX = INT_MIN;
                snapGuideX = -1;
                sectionMoved = false;
                setDocked (id, true);
                return;
            }
            overDock = false;
            if (moved)
            {
                resized();                 // final spot with the dragged one pinned
                saveSectionPositions();    // remember where every section ended up
            }
            draggingSection = {};
            dragX = INT_MIN;
            snapGuideX = -1;
            sectionMoved = false;
            resized();
            repaint();

            // A plain click on the counter switches bars|beats and minutes:seconds (like FL Studio).
            if (! moved && id == "counter"
                && positionLabel.getBounds().getUnion (timeLabel.getBounds()).expanded (6, 6).contains (e.getEventRelativeTo (this).getPosition()))
            {
                counterShowsTime = ! counterShowsTime;
                settings.setValue ("counterShowsTime", counterShowsTime);
                timerCallback();
                repaint();
            }
            return;
        }

        if (e.eventComponent == &bpmLabel && bpmDragging)
            showMessage ("Tempo " + String (session.getBpm(), 1) + " BPM. The grid and metronome follow; audio clips keep their speed.");
        bpmDragging = false;
    }

    void MainComponent::bounce()
    {
        struct BouncePanel : public Component
        {
            BouncePanel (SessionController& s, PropertiesFile& st, std::function<void (const String&)> msg)
                : session (s), settings (st), showMessage (std::move (msg))
            {
                title.setText ("Bounce", dontSendNotification);
                title.setFont (theme::ui (18.0f, true));
                mix.setButtonText ("Full mix (through the master chain)");
                stemsMixed.setButtonText ("Stems, mixed: every track with its plugins, fader and pan");
                stemsDry.setButtonText ("Stems, dry: every track's raw audio, no plugins");
                busStems.setButtonText ("Bus stems: Instrumental, Lead Vocals, Doubles, Adlibs...");
                mix.setToggleState (settings.getBoolValue ("bounceMix", true), dontSendNotification);
                stemsMixed.setToggleState (settings.getBoolValue ("bounceStemsMixed", false), dontSendNotification);
                stemsDry.setToggleState (settings.getBoolValue ("bounceStemsDry", false), dontSendNotification);
                busStems.setToggleState (settings.getBoolValue ("bounceBusStems", false), dontSendNotification);

                // Only the part selected on the ruler (right-drag across the bar numbers)
                selection = session.getEdit().getTransport().getLoopRange();
                if (selection.getLength().inSeconds() > 0.01)
                {
                    auto& ts = session.getEdit().tempoSequence;
                    auto bar = [&ts] (te::TimePosition t) { return ts.toBarsAndBeats (t).bars + 1; };
                    auto endBar = bar (selection.getEnd() - te::TimeDuration::fromSeconds (0.001));
                    partOnly.setButtonText ("Only the selected part: bar " + String (bar (selection.getStart()))
                                            + (endBar > bar (selection.getStart()) ? " to " + String (endBar) : String())
                                            + "  (" + String (selection.getLength().inSeconds(), 1) + " s)");
                    partOnly.setToggleState (settings.getBoolValue ("bouncePartOnly", false), dontSendNotification);
                }
                else
                {
                    partOnly.setButtonText ("Only the selected part  (right-drag across the bar numbers to select one)");
                    partOnly.setEnabled (false);
                }
                ringOut.setButtonText ("Let reverb and delay ring out 3 s after it");
                ringOut.setToggleState (settings.getBoolValue ("bounceRingOut", false), dontSendNotification);
                ringOut.setEnabled (partOnly.getToggleState());
                partOnly.onClick = [this] { ringOut.setEnabled (partOnly.getToggleState()); };

                auto hasLame = SessionController::lameExecutable().existsAsFile();
                format.addItem ("WAV, 24-bit", 1);
                format.addItem ("WAV, 32-bit float", 2);
                format.addItem ("MP3, 320 kbps" + String (hasLame ? "" : "  (needs LAME, see below)"), 3);
                format.addItem ("MP3, 192 kbps" + String (hasLame ? "" : "  (needs LAME, see below)"), 4);
                format.addItem ("AAC (.m4a), 256 kbps", 5);
                format.setItemEnabled (3, hasLame);
                format.setItemEnabled (4, hasLame);
                auto saved = settings.getIntValue ("bounceFormat", 1);
                format.setSelectedId (format.isItemEnabled (saved) ? saved : 1, dontSendNotification);
                formatLabel.setText ("Format", dontSendNotification);

                note.setColour (Label::textColourId, theme::dim);
                note.setFont (theme::ui (12.0f));
                note.setJustificationType (Justification::topLeft);
                note.setText ("Files go to a dated folder in \"Bounces\" next to your session. Stems use the full song length (or the whole selected part) "
                              "so they line up when imported anywhere. Returns (reverb/delay) are part of the full mix and bus stems."
                              + String (hasLame ? "" : "\nMP3: run scripts/build-lame.sh once to build the LAME encoder, then rebuild KORD."),
                              dontSendNotification);

                go.onClick = [this] { run(); };
                for (auto* c : std::initializer_list<Component*> { &title, &mix, &stemsMixed, &stemsDry, &busStems, &partOnly, &ringOut, &formatLabel, &format, &note, &go, &status })
                    addAndMakeVisible (c);
                setSize (560, 430);
            }

            void run()
            {
                SessionController::BounceOptions o;
                o.mix = mix.getToggleState();
                o.stemsMixed = stemsMixed.getToggleState();
                o.stemsDry = stemsDry.getToggleState();
                o.busStems = busStems.getToggleState();
                using F = SessionController::BounceOptions::Format;
                const F formats[] = { F::wav24, F::wav24, F::wav32, F::mp3_320, F::mp3_192, F::aac256 };
                o.format = formats[jlimit (1, 5, format.getSelectedId())];
                if (partOnly.isEnabled() && partOnly.getToggleState())
                {
                    o.range = selection;
                    o.ringOut = ringOut.getToggleState();
                }
                if (partOnly.isEnabled()) settings.setValue ("bouncePartOnly", partOnly.getToggleState());
                settings.setValue ("bounceRingOut", ringOut.getToggleState());

                settings.setValue ("bounceMix", o.mix);
                settings.setValue ("bounceStemsMixed", o.stemsMixed);
                settings.setValue ("bounceStemsDry", o.stemsDry);
                settings.setValue ("bounceBusStems", o.busStems);
                settings.setValue ("bounceFormat", format.getSelectedId());

                if (! (o.mix || o.stemsMixed || o.stemsDry || o.busStems))
                {
                    status.setText ("Tick at least one thing to bounce.", dontSendNotification);
                    return;
                }

                go.setEnabled (false);
                auto result = session.bounce (o, [this] (const String& m) { status.setText (m, dontSendNotification); });
                go.setEnabled (true);

                if (! result.files.isEmpty())
                {
                    status.setText ("Bounced " + String (result.files.size()) + " file(s).", dontSendNotification);
                    showMessage ("Bounced " + String (result.files.size()) + " file(s) to " + result.folder.getFileName()
                                 + (result.problems.isEmpty() ? String() : ". Problems: " + result.problems.joinIntoString ("; ")));
                    result.folder.revealToUser();
                    if (auto* dw = findParentComponentOfClass<DialogWindow>())
                        dw->exitModalState (1);
                }
                else
                {
                    status.setText (result.problems.joinIntoString ("\n"), dontSendNotification);
                }
            }

            void paint (Graphics& g) override { g.fillAll (theme::panel); }

            void resized() override
            {
                auto r = getLocalBounds().reduced (18);
                title.setBounds (r.removeFromTop (30));
                r.removeFromTop (6);
                for (auto* b : { &mix, &stemsMixed, &stemsDry, &busStems })
                    b->setBounds (r.removeFromTop (26));
                r.removeFromTop (10);
                partOnly.setBounds (r.removeFromTop (26));
                ringOut.setBounds (r.removeFromTop (26).withTrimmedLeft (24));
                r.removeFromTop (10);
                auto row = r.removeFromTop (28);
                formatLabel.setBounds (row.removeFromLeft (70));
                format.setBounds (row.removeFromLeft (260));
                r.removeFromTop (10);
                note.setBounds (r.removeFromTop (70));
                auto bottom = r.removeFromBottom (32);
                go.setBounds (bottom.removeFromRight (120));
                status.setBounds (bottom.withTrimmedRight (10));
            }

            SessionController& session;
            PropertiesFile& settings;
            std::function<void (const String&)> showMessage;
            Label title, formatLabel, note, status;
            ToggleButton mix, stemsMixed, stemsDry, busStems, partOnly, ringOut;
            te::TimeRange selection;
            ComboBox format;
            TextButton go { "Bounce" };
        };

        DialogWindow::LaunchOptions o;
        o.content.setOwned (new BouncePanel (session, settings, [this] (const String& m) { showMessage (m); }));
        o.dialogTitle = "Bounce";
        o.dialogBackgroundColour = theme::panel;
        o.useNativeTitleBar = true;
        o.resizable = false;
        o.escapeKeyTriggersCloseButton = true;
        o.componentToCentreAround = this;
        o.launchAsync();
    }

    void MainComponent::showShortcuts (int tab)
    {
        help::showGuide (this, guideWindow, tab, [this] { startTour(); });
    }

    void MainComponent::startTour()
    {
        if (currentPage != editPage) showPage (editPage);

        auto well = [this] (const String& id)
        {
            return [this, id]
            {
                for (auto& w : wells)
                    if (w.id == id) return w.area;
                return Rectangle<int>();
            };
        };
        // The union of the playlist's buttons with these labels (they live inside the Edit page).
        auto buttons = [this] (StringArray labels)
        {
            return [this, labels]
            {
                Rectangle<int> r;
                std::function<void (Component&)> walk = [&] (Component& c)
                {
                    for (auto* child : c.getChildren())
                    {
                        if (auto* b = dynamic_cast<Button*> (child); b != nullptr && b->isShowing() && labels.contains (b->getButtonText()))
                        {
                            auto area = getLocalArea (b->getParentComponent(), b->getBounds());
                            r = r.isEmpty() ? area : r.getUnion (area);
                        }
                        walk (*child);
                    }
                };
                if (page != nullptr) walk (*page);
                return r;
            };
        };
        auto tracksArea = [this]
        {
            if (page == nullptr) return Rectangle<int>();
            auto r = page->getBounds();
            Rectangle<int> bar;
            for (auto* child : page->getChildren())
                if (auto* b = dynamic_cast<Button*> (child); b != nullptr && b->getButtonText() == "+ Track")
                    bar = b->getBounds();
            r.setTop (r.getY() + (bar.isEmpty() ? 60 : bar.getBottom() + 40));
            return r.withHeight (jmin (r.getHeight(), 360));
        };

        std::vector<help::TourStep> steps {
            { "Welcome to KORD", "A one-minute tour of where everything is. Use Next, or the arrow keys. Esc ends the tour.", {}, {} },
            { "Start screen", "Click the KORD logo for a new session, your templates and your recent songs.",
              [this] { return logoButton.getBounds(); }, {} },
            { "Edit and Mix", "Edit is the playlist where you record and arrange. Mix is the mixer. Cmd+1 and Cmd+2 switch.", well ("views"), {} },
            { "Transport", "Play, stop, record and loop. TRACKING gives you the lowest delay while you record, at the same volume.", well ("transport"), {} },
            { "Counter, tempo and key", "Where you are in the song. Click TAP along with the beat to set the BPM; click the key to change it.", well ("counter"), {} },
            { "Meters", "MASTER shows what the mix plays. VOCAL tells you if the lead vocal is buried, sitting well or too loud.", well ("vocal"), {} },
            { "Your session", "Click the name for recent songs. Import stems brings in an artist's files: sorted, checked and lined up.", well ("session"), {} },
            { "Tools", "Save, bounce the mix, your plugins, and this guide (press ? any time).", well ("tools"), {} },
            { "Playlist bar", "Track height, Special tools (ten vocal effects), Perception (how your song really sounds), Automate, History, Lyrics and the mixer under the playlist.",
              buttons ({ "S", "M", "L", "Special", "Perception", "Automate", "History", "Lyrics", "Mixer" }), {} },
            { "Tracks and takes", "Arm REC with R and loop a line (L) to record takes: they land on lanes under REC. "
                                  "Right-drag the bar numbers to make a loop. Right-click a clip for the vocal tools.", tracksArea, {} },
            { "You're set", "Press ? for every shortcut and the full feature list. Make something good.", {}, {} },
        };

        tourOverlay = std::make_unique<help::TourOverlay> (std::move (steps), [this]
        {
            tourOverlay.reset();
            getProperties().set ("tourDone", true);
        });
        addAndMakeVisible (*tourOverlay);
        tourOverlay->setBounds (getLocalBounds());
        tourOverlay->toFront (true);
    }

    void MainComponent::showKeyMenu()
    {
        static const char* names[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
        PopupMenu major, minor;
        for (int i = 0; i < 12; ++i)
        {
            major.addItem (1 + i, String (names[i]) + " major", true, session.getKeyRoot() == i && ! session.isMinorKey());
            minor.addItem (101 + i, String (names[i]) + " minor", true, session.getKeyRoot() == i && session.isMinorKey());
        }
        PopupMenu m;
        m.addSectionHeader ("Key of the song");
        m.addSubMenu ("Major", major);
        m.addSubMenu ("Minor", minor);
        m.addItem (999, "Unknown", true, session.getKeyRoot() < 0);
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&keyLabel), [this] (int r)
        {
            if (r >= 1 && r <= 12)    session.setKey (r - 1, false);
            if (r >= 101 && r <= 112) session.setKey (r - 101, true);
            if (r == 999)             session.setKey (-1, false);
        });
    }

    void MainComponent::mouseDown (const MouseEvent& e)
    {
        if (e.eventComponent == this && e.mods.isPopupMenu() && toolbarBounds().contains (e.getPosition()))
        {
            showToolbarMenu (e.x > getWidth() / 2);
            return;
        }

        // Grab a section by its well (or caption) to move it
        if (e.eventComponent == this && toolbarBounds().contains (e.getPosition()))
            for (auto& w : wells)
                if (w.area.withTrimmedBottom (-12).contains (e.getPosition()))
                {
                    draggingSection = w.id;
                    dragGrab = e.x - w.area.getX();
                    dragX = INT_MIN;
                    sectionMoved = false;
                    return;   // a click without dragging is handled on mouse up (the counter toggles there)
                }

        if (e.eventComponent == &keyLabel)
        {
            showKeyMenu();
            return;
        }

        if (e.eventComponent == &bpmLabel)
        {
            bpmDragStart = session.getBpm();
            bpmDragging = false;
            return;
        }

        // Click the counter to switch between bars|beats and minutes:seconds (like FL Studio).
        auto counter = positionLabel.getBounds().getUnion (timeLabel.getBounds()).expanded (6, 6);
        if (counter.contains (e.getEventRelativeTo (this).getPosition()))
        {
            counterShowsTime = ! counterShowsTime;
            settings.setValue ("counterShowsTime", counterShowsTime);
            timerCallback();
            repaint();
        }
    }

    void MainComponent::paint (Graphics& g)
    {
        g.fillAll (theme::bg);
        auto top = toolbarBounds();
        auto ty = (float) top.getY();
        g.setGradientFill (ColourGradient (theme::panel.brighter (0.04f), 0.0f, ty, theme::panel, 0.0f, ty + (float) toolbarHeight, false));
        g.fillRect (top);
        g.setColour (theme::panel);
        g.fillRect (getLocalBounds().removeFromBottom (24));
        g.setColour (theme::line);
        g.drawHorizontalLine (toolbarAtBottom ? top.getY() : toolbarHeight, 0.0f, (float) getWidth());
        g.drawHorizontalLine (getHeight() - 24, 0.0f, (float) getWidth());

        // (The wordmark is the logo button: click it for the start screen)

        // Groups: a soft well behind each, with its name underneath
        for (auto& w : wells)
        {
            if (! w.painted) continue;
            auto a = w.area.toFloat();
            g.setColour (theme::bg.withAlpha (0.45f));
            g.fillRoundedRectangle (a, 8.0f);
            g.setColour (theme::line.withAlpha (0.7f));
            g.drawRoundedRectangle (a.reduced (0.5f), 8.0f, 1.0f);
            g.setColour (w.id == draggingSection ? theme::accent : theme::dim.withAlpha (0.75f));
            g.setFont (theme::ui (8.5f, true));
            g.drawText (w.caption, w.area.getX(), w.area.getBottom() + 1, w.area.getWidth(), 11, Justification::centred);
        }

        // Where a dragged section would land
        if (draggingSection.isNotEmpty() && sectionMoved)
            for (auto& w : wells)
                if (w.id == draggingSection)
                {
                    g.setColour (theme::accent.withAlpha (0.9f));
                    g.drawRoundedRectangle (w.area.toFloat().expanded (2.0f), 9.0f, 2.0f);
                }
        if (snapGuideX >= 0 && sectionMoved)
        {
            g.setColour (theme::accent.withAlpha (0.8f));
            for (float y = ty + 2.0f; y < ty + (float) toolbarHeight - 2.0f; y += 6.0f)
                g.fillRect ((float) snapGuideX - 0.5f, y, 1.5f, 3.0f);
        }
        if (! hiddenSections.contains ("counter") && ! dockedSections.contains ("counter"))
        {
            // Counter LCD (Pro Tools style)
            auto lcd = counterArea;
            g.setColour (theme::bg.darker (0.3f));
            g.fillRoundedRectangle (lcd.toFloat(), 6.0f);
            g.setColour (theme::line);
            g.drawRoundedRectangle (lcd.toFloat().reduced (0.5f), 6.0f, 1.0f);
            g.drawVerticalLine (counterDividerX, (float) lcd.getY() + 8, (float) lcd.getBottom() - 8);
            g.drawVerticalLine (tapButton.getX() - 4, (float) lcd.getY() + 8, (float) lcd.getBottom() - 8);
            g.setColour (theme::dim);
            g.setFont (theme::ui (8.0f, true));
            // Captions sit in their own row above the numbers
            g.drawText (counterShowsTime ? "MIN:SEC  (click: bars)" : "BAR | BEAT  (click: time)",
                        positionLabel.getX(), lcd.getY() + 2, positionLabel.getWidth(), 10, Justification::centred);
            g.drawText ("TEMPO | KEY", bpmLabel.getX(), lcd.getY() + 2, bpmLabel.getWidth(), 10, Justification::centred);
        }

        // Recording options summary in the transport group's caption line
        auto& o = session.recordOptions;
        StringArray flags;
        if (o.countInBars > 0) flags.add ("CI " + String (o.countInBars));
        if (o.preRollBars > 0) flags.add ("PR " + String (o.preRollBars));
        if (o.punch)           flags.add ("PUNCH");
        if (! flags.isEmpty() && ! hiddenSections.contains ("transport"))
        {
            g.setColour (o.punch ? theme::bad : theme::warn.withAlpha (0.9f));
            g.setFont (theme::ui (8.5f, true));
            g.drawText (flags.joinIntoString (" "), recordButton.getX() - 30, (int) ty + toolbarHeight - 12, 110, 11, Justification::centred);
        }
    }

    //== Customizable toolbar ====================================================
    Array<ToolbarTab*> MainComponent::allTabs()
    {
        return { &editTab, &mixTab, &masterTab, &pluginsTab, &diagnosticsTab, &audioTab, &themesTab, &saveTab, &bounceTab, &helpTab };
    }

    ToolbarTab* MainComponent::tabById (const String& id)
    {
        for (auto* t : allTabs())
            if (t->id == id)
                return t;
        return nullptr;
    }

    void MainComponent::loadToolbar()
    {
        auto valid = [this] (StringArray list)
        {
            StringArray out;
            for (auto& id : list)
                if (tabById (id) != nullptr && ! out.contains (id))
                    out.add (id);
            return out;
        };
        viewTabs = valid (StringArray::fromTokens (settings.getValue ("toolbarViews", "edit,mix"), ",", {}));
        toolTabs = valid (StringArray::fromTokens (settings.getValue ("toolbarTools", "save,bounce,plugins,audio,themes,tests,help"), ",", {}));
        for (auto& id : viewTabs)
            toolTabs.removeString (id);

        // Sections and placement
        const StringArray known { "views", "transport", "metronome", "counter", "meters", "vocal", "|", "session", "tools" };
        sectionOrder.clear();
        for (auto& id : StringArray::fromTokens (settings.getValue ("toolbarSections", known.joinIntoString (",")), ",", {}))
            if (known.contains (id) && ! sectionOrder.contains (id))
                sectionOrder.add (id);
        for (auto& id : known)   // anything missing (older settings) goes back in its usual place
            if (! sectionOrder.contains (id))
                sectionOrder.insert (jmin (known.indexOf (id), sectionOrder.size()), id);
        sectionPos.clear();
        for (auto& pair : StringArray::fromTokens (settings.getValue ("toolbarPositions", ""), ";", {}))
            if (pair.contains ("="))
                sectionPos[pair.upToFirstOccurrenceOf ("=", false, false)] = jlimit (0.0, 1.0, pair.fromFirstOccurrenceOf ("=", false, false).getDoubleValue());
        dockedSections = StringArray::fromTokens (settings.getValue ("toolbarDocked", ""), ",", {});
        dockedSections.removeEmptyStrings();
        hiddenSections = StringArray::fromTokens (settings.getValue ("toolbarHidden", ""), ",", {});
        hiddenSections.removeEmptyStrings();
        toolbarAtBottom = settings.getBoolValue ("toolbarBottom", false);

        for (auto* t : allTabs())
        {
            auto inViews = viewTabs.contains (t->id), inTools = toolTabs.contains (t->id);
            t->setVisible ((inViews && ! hiddenSections.contains ("views")) || (inTools && ! hiddenSections.contains ("tools")));
            t->setLarge (inViews);
        }
        for (auto* c : std::initializer_list<Component*> { &toStartButton, &playButton, &stopButton, &recordButton, &recordOptionsButton, &loopButton, &trackingButton })
            c->setVisible (! hiddenSections.contains ("transport"));
        metronomeButton.setVisible (! hiddenSections.contains ("metronome"));
        for (auto* c : std::initializer_list<Component*> { &positionLabel, &timeLabel, &bpmLabel, &keyLabel, &tapButton })
            c->setVisible (! hiddenSections.contains ("counter"));
        sessionButton.setVisible (! hiddenSections.contains ("session"));
        importStemsButton.setVisible (! hiddenSections.contains ("session"));
        if (masterScope != nullptr) masterScope->setVisible (! hiddenSections.contains ("meters"));
        if (vocalMeter != nullptr) vocalMeter->setVisible (! hiddenSections.contains ("vocal"));
    }

    String MainComponent::sectionCaption (const String& id)
    {
        if (id == "views")     return "VIEWS";
        if (id == "transport") return "TRANSPORT";
        if (id == "metronome") return "METRONOME";
        if (id == "counter")   return "COUNTER";
        if (id == "session")   return "SESSION";
        if (id == "meters")    return "MASTER";
        if (id == "vocal")     return "VOCAL";
        if (id == "tools")     return "TOOLS";
        return {};
    }

    Rectangle<int> MainComponent::toolbarBounds() const
    {
        auto r = getLocalBounds();
        return toolbarAtBottom ? r.withTrimmedBottom (24).removeFromBottom (toolbarHeight) : r.removeFromTop (toolbarHeight);
    }

    // Snaps a dragged section: to the bar's centre, its edges, right next to another section,
    // to another section's centre line, or else to an 8 px grid. Sets the guide line to show it.
    int MainComponent::snapSectionX (const String& id, int x, int w)
    {
        const int reach = 10, gap = 10;
        auto minX = toolbarRow.getX(), maxX = toolbarRow.getRight();
        std::vector<std::pair<int, int>> targets;   // (x for the section, guide line x)
        targets.push_back ({ minX, minX });
        targets.push_back ({ maxX - w, maxX });
        targets.push_back ({ toolbarRow.getCentreX() - w / 2, toolbarRow.getCentreX() });
        targets.push_back ({ getWidth() / 2 - w / 2, getWidth() / 2 });
        for (auto& p : placedSections)
        {
            if (p.id == id) continue;
            targets.push_back ({ p.area.getRight() + gap, p.area.getRight() + gap / 2 });
            targets.push_back ({ p.area.getX() - gap - w, p.area.getX() - gap / 2 });
            targets.push_back ({ p.area.getCentreX() - w / 2, p.area.getCentreX() });
        }
        int best = -1, bestDist = reach + 1;
        for (size_t i = 0; i < targets.size(); ++i)
            if (auto d = std::abs (targets[i].first - x); d < bestDist) { bestDist = d; best = (int) i; }
        if (best >= 0)
        {
            snapGuideX = targets[(size_t) best].second;
            return targets[(size_t) best].first;
        }
        snapGuideX = -1;
        return minX + roundToInt ((x - minX) / 8.0) * 8;
    }

    void MainComponent::saveSectionPositions()
    {
        StringArray out;
        for (auto& p : placedSections)
        {
            auto free = jmax (1, toolbarRow.getWidth() - p.area.getWidth());
            auto frac = jlimit (0.0, 1.0, (p.area.getX() - toolbarRow.getX()) / (double) free);
            sectionPos[p.id] = frac;
            out.add (p.id + "=" + String (frac, 4));
        }
        settings.setValue ("toolbarPositions", out.joinIntoString (";"));
    }

    void MainComponent::tapTempo()
    {
        auto now = Time::getMillisecondCounterHiRes() / 1000.0;
        if (! tapTimes.isEmpty() && now - tapTimes.getLast() > 2.0)
            tapTimes.clear();   // a pause starts a new count
        tapTimes.add (now);
        while (tapTimes.size() > 9)
            tapTimes.remove (0);

        if (tapTimes.size() < 2)
        {
            showMessage ("Tap tempo: keep tapping on the beat (4 taps or more).");
            return;
        }
        auto bpm = 60.0 * (tapTimes.size() - 1) / (tapTimes.getLast() - tapTimes.getFirst());
        bpm = std::round (bpm * 10.0) / 10.0;
        if (tapTimes.size() >= 4 && bpm >= 40.0 && bpm <= 300.0)
        {
            // Whole BPM when it's within a hair of one (most beats are)
            auto whole = std::round (bpm);
            bpm = std::abs (bpm - whole) < 0.35 ? whole : bpm;
            auto taps = String (tapTimes.size()) + " taps";
            auto apply = [this, bpm, taps]
            {
                if (session.isRecording()) { showMessage ("Tap tempo: " + String (bpm, 1) + " BPM. Stop recording first, then tap again to use it."); return; }
                session.beginAction ("Tap tempo");
                session.setBpm (bpm);
                showMessage ("Tap tempo: " + String (session.getBpm(), 1) + " BPM (" + taps + "). Only the grid changed; Cmd+Z puts the old tempo back.");
            };

            // While the song plays, wait until you're done tapping: one change instead of one per tap.
            if (! session.isPlaying()) { apply(); return; }
            showMessage ("Tap tempo: " + String (bpm, 1) + " BPM (" + taps + "). Keep tapping, or stop to use it.");
            Timer::callAfterDelay (1000, [safe = Component::SafePointer<MainComponent> (this), apply, last = now]
            {
                if (safe != nullptr && ! safe->tapTimes.isEmpty() && safe->tapTimes.getLast() == last) apply();
            });
        }
        else
        {
            showMessage ("Tap tempo: about " + String (bpm, 1) + " BPM... keep tapping.");
        }
    }

    void MainComponent::moveSection (const String& id, int newIndex)
    {
        auto from = sectionOrder.indexOf (id);
        if (from < 0) return;
        sectionOrder.remove (from);
        if (newIndex > from) --newIndex;
        sectionOrder.insert (jlimit (0, sectionOrder.size(), newIndex), id);
        saveToolbar();
    }

    void MainComponent::saveToolbar()
    {
        settings.setValue ("toolbarViews", viewTabs.joinIntoString (","));
        settings.setValue ("toolbarTools", toolTabs.joinIntoString (","));
        settings.setValue ("toolbarSections", sectionOrder.joinIntoString (","));
        settings.setValue ("toolbarHidden", hiddenSections.joinIntoString (","));
        settings.setValue ("toolbarDocked", dockedSections.joinIntoString (","));
        settings.setValue ("toolbarBottom", toolbarAtBottom);
        loadToolbar();
        resized();
        repaint();
    }

    void MainComponent::showToolbarMenu (bool rightGroup)
    {
        PopupMenu m;
        m.addSectionHeader ("Toolbar");
        PopupMenu views, tools;
        auto all = allTabs();
        for (int i = 0; i < all.size(); ++i)
        {
            auto* t = all[i];
            auto name = t->getButtonText().toLowerCase().replaceSection (0, 1, t->getButtonText().substring (0, 1).toUpperCase());
            views.addItem (100 + i, name, true, viewTabs.contains (t->id));
            tools.addItem (200 + i, name, true, toolTabs.contains (t->id));
        }
        m.addSubMenu ("Views group (big tabs)", views);
        m.addSubMenu ("Tools group", tools);

        PopupMenu sections;
        const StringArray ids { "views", "transport", "metronome", "counter", "meters", "vocal", "session", "tools" };
        for (int i = 0; i < ids.size(); ++i)
        {
            auto& id = ids[i];
            PopupMenu s;
            auto onRight = sectionOrder.indexOf (id) > sectionOrder.indexOf ("|");
            ignoreUnused (onRight);
            s.addItem (300 + i * 10, "Show", true, ! hiddenSections.contains (id));
            s.addItem (300 + i * 10 + 4, "In the playlist bar (next to S M L)", true, dockedSections.contains (id));
            sections.addSubMenu (sectionCaption (id).toLowerCase().replaceSection (0, 1, sectionCaption (id).substring (0, 1)), s);
        }
        m.addSubMenu ("Show / hide sections", sections);
        m.addItem (4, "Put the sections back in their usual places");
        m.addItem (3, "Toolbar at the bottom of the window", true, toolbarAtBottom);
        m.addSeparator();
        m.addItem (1, "Tip: drag a section by its frame to move it; it snaps to the centre, edges and other sections (Option: no snapping)", false);
        m.addItem (5, "Tip: drop a section on the empty part of the playlist bar (next to S M L) to keep it there", false);
        m.addItem (2, "Reset the toolbar");

        m.showMenuAsync (PopupMenu::Options().withMousePosition(), [this, all, rightGroup] (int r)
        {
            ignoreUnused (rightGroup);
            if (r == 4)
            {
                settings.removeValue ("toolbarPositions");
                settings.removeValue ("toolbarSections");
                settings.removeValue ("toolbarDocked");
                loadToolbar();
                resized();
                repaint();
                return;
            }
            if (r == 3)
            {
                toolbarAtBottom = ! toolbarAtBottom;
                saveToolbar();
                return;
            }
            if (r >= 300 && r < 400)
            {
                const StringArray ids { "views", "transport", "metronome", "counter", "meters", "vocal", "session", "tools" };
                auto id = ids[(r - 300) / 10];
                auto action = (r - 300) % 10;
                auto i = sectionOrder.indexOf (id);
                if (action == 0)
                {
                    if (hiddenSections.contains (id)) hiddenSections.removeString (id);
                    else                              hiddenSections.add (id);
                    saveToolbar();
                }
                if (action == 4) setDocked (id, ! dockedSections.contains (id));
                if (action == 1 && i > 0) moveSection (id, i - 1);
                if (action == 2 && i + 1 < sectionOrder.size()) moveSection (id, i + 2);
                if (action == 3)
                {
                    auto bar = sectionOrder.indexOf ("|");
                    moveSection (id, i > bar ? bar : bar + 1);
                }
                return;
            }
            if (r == 2)
            {
                settings.removeValue ("toolbarViews");
                settings.removeValue ("toolbarTools");
                settings.removeValue ("toolbarSections");
                settings.removeValue ("toolbarHidden");
                settings.removeValue ("toolbarBottom");
                settings.removeValue ("toolbarPositions");
                settings.removeValue ("toolbarDocked");
                loadToolbar();
                resized();
                repaint();
                return;
            }
            auto toViews = r >= 100 && r < 200;
            auto index = r % 100;
            if (r < 100 || ! isPositiveAndBelow (index, all.size()))
                return;
            auto id = all[index]->id;
            auto& list = toViews ? viewTabs : toolTabs;
            auto& other = toViews ? toolTabs : viewTabs;
            if (list.contains (id)) list.removeString (id);
            else                    { other.removeString (id); list.add (id); }
            saveToolbar();
        });
    }

    void MainComponent::reorderDrag (ToolbarTab& tab, const MouseEvent& e, bool finished)
    {
        auto& list = viewTabs.contains (tab.id) ? viewTabs : toolTabs;
        auto x = e.getEventRelativeTo (this).x;

        // Where would it go: before the first visible tab whose centre is to the right of the mouse.
        int target = 0;
        for (auto& id : list)
            if (auto* t = tabById (id); t != nullptr && t != &tab && x > t->getBounds().getCentreX())
                ++target;

        auto from = list.indexOf (tab.id);
        if (from >= 0 && target != from)
        {
            list.remove (from);
            list.insert (target, tab.id);
            resized();
        }

        if (finished)
        {
            suppressTabClick = false;
            saveToolbar();
        }
    }

    // Pushes sections apart so none overlap; the one being dragged stays put if it can.
    void MainComponent::resolveOverlaps (std::vector<PlacedSection>& v, int minX, int maxX, int gap, const String& pinned)
    {
        std::stable_sort (v.begin(), v.end(), [] (auto& a, auto& b) { return a.x < b.x; });
        auto n = (int) v.size();
        int pin = -1;
        for (int i = 0; i < n; ++i) if (v[(size_t) i].id == pinned) pin = i;
        for (auto& p : v) p.x = jlimit (minX, jmax (minX, maxX - p.w), p.x);

        // Left to right: push anything that overlaps to the right (around the pinned one)
        for (int i = 1; i < n; ++i)
        {
            auto& prev = v[(size_t) i - 1];
            auto& cur = v[(size_t) i];
            if (cur.x < prev.x + prev.w + gap)
            {
                if (i == pin) prev.x = cur.x - gap - prev.w;   // the dragged one wins: move the other
                else          cur.x = prev.x + prev.w + gap;
            }
        }
        // Right to left: pull back anything pushed past the end
        for (int i = n; --i >= 0;)
        {
            auto& cur = v[(size_t) i];
            auto limit = i + 1 < n ? v[(size_t) i + 1].x - gap : maxX;
            if (cur.x + cur.w > limit) cur.x = limit - cur.w;
        }
        // And once more from the left, in case the pinned one shoved things off the start
        for (int i = 0; i < n; ++i)
        {
            auto& cur = v[(size_t) i];
            auto limit = i > 0 ? v[(size_t) i - 1].x + v[(size_t) i - 1].w + gap : minX;
            if (cur.x < limit) cur.x = limit;
        }
    }

    void MainComponent::resized()
    {
        if (earBreak != nullptr && earBreak->isVisible()) earBreak->place();
        auto r = getLocalBounds();
        auto status = r.removeFromBottom (24);
        auto bar = toolbarAtBottom ? r.removeFromBottom (toolbarHeight) : r.removeFromTop (toolbarHeight);
        dividers.clear();
        wells.clear();

        const int wellTop = 6, wellH = 48;
        logoButton.setBounds (bar.getX() + 8, bar.getY() + 12, 100, toolbarHeight - 30);
        auto row = bar.withTrimmedLeft (130).withTrimmedRight (12).withY (bar.getY() + wellTop).withHeight (wellH);
        constexpr int transportW = 4 * 41 + 18 + 4 + 40 + 8 + 82 + 10, counterW = 330;

        auto shown = [this] (const String& id) { return ! hiddenSections.contains (id); };

        // Not everything fits (a laptop screen): the meters move to the playlist bar until there's room again,
        // so Save, Bounce, Plugins and the rest never fall off the end.
        autoDocked.clear();
        {
            std::map<String, int> least { { "views", viewTabs.isEmpty() ? 0 : viewTabs.size() * 58 + 8 }, { "transport", transportW }, { "metronome", 50 },
                                          { "counter", counterW }, { "meters", 100 }, { "vocal", 96 }, { "session", 214 },
                                          { "tools", toolTabs.isEmpty() ? 0 : toolTabs.size() * 34 + 8 } };
            auto needed = -5;
            for (auto& [id, w] : least)
                if (shown (id) && ! dockedSections.contains (id)) needed += w + 5;
            for (auto* id : { "meters", "vocal" })
                if (needed > row.getWidth() && shown (id) && ! dockedSections.contains (id))
                {
                    autoDocked.add (id);
                    needed -= least[id] + 5;
                }
        }
        auto isDocked = [this] (const String& id) { return dockedSections.contains (id) || autoDocked.contains (id); };
        auto bar_ = sectionOrder.indexOf ("|");
        StringArray left, right;
        for (int i = 0; i < sectionOrder.size(); ++i)
            if (sectionOrder[i] != "|" && shown (sectionOrder[i]) && ! isDocked (sectionOrder[i]))
                (i < bar_ ? left : right).add (sectionOrder[i]);

        // A narrow window: meters, tabs and gaps give up width first, so no button falls off the end.
        int gap = 10, viewW = 66, metersW = 170, vocalW = 150, sessionMin = 250, toolMin = 38;
        auto tightTotal = [&]
        {
            int total = -gap;
            for (auto* list : { &left, &right })
                for (auto& id : *list)
                    total += gap + (id == "views" ? (viewTabs.isEmpty() ? 0 : viewTabs.size() * viewW + 8) : id == "transport" ? transportW : id == "metronome" ? 50
                                    : id == "counter" ? counterW : id == "meters" ? metersW : id == "vocal" ? vocalW : id == "session" ? sessionMin
                                    : id == "tools" && ! toolTabs.isEmpty() ? toolTabs.size() * toolMin + 8 : 0);
            return total;
        };
        if (auto over = tightTotal() - row.getWidth(); over > 0)
        {
            metersW -= jmin (70, over);
            vocalW -= jlimit (0, 30, tightTotal() - row.getWidth());
            if (tightTotal() > row.getWidth()) { gap = 6; sessionMin = 230; }
            if (tightTotal() > row.getWidth()) { viewW = 58; toolMin = 36; }
            if (tightTotal() > row.getWidth()) { gap = 5; toolMin = 34; sessionMin = 214; }
            if (auto left_ = tightTotal() - row.getWidth(); left_ > 0) vocalW -= jmin (24, left_);
        }

        // Widths: fixed ones first; the session box takes what's left (150..300); tools squeeze if needed.
        auto fixedWidth = [&] (const String& id) -> int
        {
            if (id == "views")     return viewTabs.isEmpty() ? 0 : viewTabs.size() * viewW + 8;
            if (id == "transport") return transportW;
            if (id == "metronome") return 50;
            if (id == "counter")   return counterW;
            if (id == "meters")    return metersW;
            if (id == "vocal")     return vocalW;
            return 0;
        };
        int fixedTotal = 0, count = 0;
        for (auto& id : left)  { fixedTotal += fixedWidth (id); ++count; }
        for (auto& id : right) { fixedTotal += fixedWidth (id); ++count; }
        auto spare = row.getWidth() - fixedTotal - count * gap;
        auto hasTools = left.contains ("tools") || right.contains ("tools");
        auto hasSession = left.contains ("session") || right.contains ("session");
        // The session box gets room first (its name and Import stems must not be squeezed); tools squeeze.
        auto toolWidth = toolTabs.isEmpty() ? 52 : jlimit (toolMin, 52, (spare - (hasSession ? 320 : 0)) / toolTabs.size());
        auto toolsW = hasTools && ! toolTabs.isEmpty() ? toolTabs.size() * toolWidth + 8 : 0;
        auto sessionW = jlimit (sessionMin, 440, spare - toolsW);

        auto widthOf = [&] (const String& id)
        {
            if (id == "tools")   return toolsW;
            if (id == "session") return sessionW;
            return fixedWidth (id);
        };

        // Where each section goes: your saved spot (dragged there), else the default flow
        // (left group from the left, right group from the right). Then nothing may overlap.
        std::vector<PlacedSection> placed;
        {
            auto x = row.getX();
            for (auto& id : left)  { placed.push_back ({ id, x, widthOf (id) }); x += widthOf (id) + gap; }
            x = row.getRight();
            for (int i = right.size(); --i >= 0;) { x -= widthOf (right[i]); placed.push_back ({ right[i], x, widthOf (right[i]) }); x -= gap; }
        }
        for (auto& p : placed)
        {
            if (auto it = sectionPos.find (p.id); it != sectionPos.end())
                p.x = row.getX() + roundToInt (it->second * jmax (0, row.getWidth() - p.w));
            if (p.id == draggingSection && dragX != INT_MIN)
                p.x = dragX;
        }
        resolveOverlaps (placed, row.getX(), row.getRight(), gap, draggingSection);
        placedSections.clear();
        for (auto& p : placed)
            placedSections.add ({ Rectangle<int> (p.x, row.getY(), p.w, row.getHeight()), sectionCaption (p.id), p.id });
        toolbarRow = row;

        auto layout = [&] (const String& id, Rectangle<int> area, bool docked)
        {
            if (area.getWidth() <= 0) return;
            if (docked)
            {
                // A row in the playlist bar: same controls, laid out for a single line.
                auto inner = area.reduced (4, 2);
                if (id == "views" || id == "tools")
                {
                    auto w = id == "views" ? 66 : 46;
                    for (auto& tid : id == "views" ? viewTabs : toolTabs)
                        if (auto* t = tabById (tid)) t->setBounds (inner.removeFromLeft (w));
                }
                else if (id == "transport")
                {
                    for (auto* b : std::initializer_list<Button*> { &toStartButton, &playButton, &stopButton, &recordButton })
                    {
                        b->setBounds (inner.removeFromLeft (36));
                        inner.removeFromLeft (3);
                    }
                    recordOptionsButton.setBounds (inner.removeFromLeft (16).reduced (0, 6));
                    inner.removeFromLeft (4);
                    loopButton.setBounds (inner.removeFromLeft (36));
                    inner.removeFromLeft (8);
                    trackingButton.setBounds (inner.removeFromLeft (82).reduced (0, 2));
                }
                else if (id == "metronome") metronomeButton.setBounds (inner);
                else if (id == "counter")
                {
                    counterArea = {};
                    tapButton.setBounds (inner.removeFromRight (40).reduced (0, 2));
                    inner.removeFromRight (6);
                    positionLabel.setBounds (inner.removeFromLeft (150));
                    timeLabel.setBounds ({});
                    inner.removeFromLeft (6);
                    bpmLabel.setBounds (inner.removeFromLeft (80).withSizeKeepingCentre (80, 20));
                    keyLabel.setBounds (inner.withSizeKeepingCentre (inner.getWidth(), 16));
                }
                else if (id == "meters") { if (masterScope != nullptr) masterScope->setBounds (inner); }
                else if (id == "vocal")  { if (vocalMeter != nullptr) vocalMeter->setBounds (inner); }
                else if (id == "session")
                {
                    importStemsButton.setBounds (inner.removeFromRight (jlimit (104, 140, inner.getWidth() * 2 / 5)));
                    inner.removeFromRight (4);
                    sessionButton.setBounds (inner);
                }
                return;
            }
            if (id == "views" || id == "tools")
            {
                wells.add ({ area, sectionCaption (id), id });
                auto inner = area.reduced (4, 3);
                auto w = id == "views" ? viewW : toolWidth;
                for (auto& tid : id == "views" ? viewTabs : toolTabs)
                    if (auto* t = tabById (tid))
                        t->setBounds (inner.removeFromLeft (w));
            }
            else if (id == "transport")
            {
                wells.add ({ area, "TRANSPORT", id });
                auto t = area.reduced (6, 7);
                for (auto* b : std::initializer_list<Button*> { &toStartButton, &playButton, &stopButton, &recordButton })
                {
                    b->setBounds (t.removeFromLeft (38));
                    t.removeFromLeft (3);
                }
                recordOptionsButton.setBounds (t.removeFromLeft (18).reduced (0, 5));
                t.removeFromLeft (4);
                loopButton.setBounds (t.removeFromLeft (38));
                t.removeFromLeft (8);
                trackingButton.setBounds (t.removeFromLeft (82).reduced (0, 3));
            }
            else if (id == "metronome")
            {
                wells.add ({ area, "CLICK", id });
                metronomeButton.setBounds (area.reduced (6, 7));
            }
            else if (id == "counter")
            {
                // LCD: caption row on top, then the big time, then the small one. Nothing shares a line.
                wells.add ({ area, "COUNTER", id, false });
                counterArea = area;
                auto lcd = area.reduced (8, 0);
                tapButton.setBounds (lcd.removeFromRight (40).withSizeKeepingCentre (40, 30));
                lcd.removeFromRight (6);
                auto counters = lcd.removeFromLeft (172);
                counters.removeFromTop (13);
                positionLabel.setBounds (counters.removeFromTop (22));
                timeLabel.setBounds (counters.removeFromTop (12));
                lcd.removeFromLeft (14);
                counterDividerX = lcd.getX() - 7;
                lcd.removeFromTop (13);
                bpmLabel.setBounds (lcd.removeFromTop (20));
                keyLabel.setBounds (lcd.removeFromTop (13));
            }
            else if (id == "meters")
            {
                wells.add ({ area, "MASTER", id });
                if (masterScope != nullptr) masterScope->setBounds (area.reduced (6, 5));
            }
            else if (id == "vocal")
            {
                wells.add ({ area, "VOCAL", id });
                if (vocalMeter != nullptr) vocalMeter->setBounds (area.reduced (6, 5));
            }
            else if (id == "session")
            {
                wells.add ({ area, "SESSION", id });
                auto inner = area.reduced (4, 3);
                importStemsButton.setBounds (inner.removeFromRight (inner.getWidth() < 225 ? 88 : jlimit (104, 140, inner.getWidth() * 2 / 5)).reduced (0, 4));
                inner.removeFromRight (4);
                sessionButton.setBounds (inner);
            }
        };

        for (auto& p : placed)
            layout (p.id, Rectangle<int> (p.x, row.getY(), p.w, row.getHeight()), false);

        status = status.reduced (14, 0);
        deviceLabel.setBounds (status.removeFromRight (420));
        messageLabel.setBounds (status);

        if (page != nullptr)
            page->setBounds (r);

        // Sections placed in the playlist bar: shown only while the playlist is on screen.
        {
            auto dockWidth = [&] (const String& id) -> int
            {
                if (id == "views")     return viewTabs.size() * 66 + 8;
                if (id == "tools")     return toolTabs.size() * 46 + 8;
                if (id == "transport") return 4 * 39 + 20 + 44 + 82 + 8;
                if (id == "metronome") return 44;
                if (id == "counter")   return 340;
                if (id == "meters")    return 170;
                if (id == "vocal")     return 150;
                if (id == "session")   return 360;
                return 0;
            };
            StringArray docked;
            for (auto& id : sectionOrder)
                if (isDocked (id) && shown (id)) docked.add (id);

            auto* ev = dynamic_cast<EditView*> (page.get());
            dockDrop = {};
            if (ev != nullptr)
            {
                auto height = docked.isEmpty() ? 35 : 44;
                ev->setDockLayout (height, {}, {}, false);   // makes room first
                auto spare = getLocalArea (ev, ev->spareBarArea());
                dockDrop = spare;
                Array<Rectangle<int>> frames;
                StringArray ids;
                StringArray left_out;
                // Too many for the space: every section gives up width (down to what it needs) before any is left out.
                auto minWidth = [&] (const String& id) -> int
                {
                    if (id == "counter") return 250;
                    if (id == "meters")  return 100;
                    if (id == "vocal")   return 120;
                    if (id == "session") return 230;
                    return dockWidth (id);
                };
                std::map<String, int> widths;
                int want = 0, least = 0;
                for (auto& id : docked) { widths[id] = dockWidth (id); want += dockWidth (id) + 8; least += minWidth (id) + 8; }
                if (want > spare.getWidth() && want > least)
                {
                    auto t = jlimit (0.0, 1.0, (double) (spare.getWidth() - least) / (double) (want - least));
                    for (auto& id : docked) widths[id] = minWidth (id) + roundToInt ((dockWidth (id) - minWidth (id)) * t);
                }
                auto x = spare.getX();
                for (auto& id : docked)
                {
                    auto area = Rectangle<int> (x, spare.getY(), widths[id], spare.getHeight());
                    if (area.getRight() > spare.getRight())
                    {
                        for (auto* c : componentsOf (id)) c->setBounds ({});   // no room left in the bar
                        left_out.add (sectionCaption (id));
                        continue;
                    }
                    layout (id, area, true);
                    frames.add (ev->getLocalArea (this, area));
                    ids.add (id);
                    x = area.getRight() + 8;
                }
                ev->setDockLayout (height, frames, ids, overDock && draggingSection.isNotEmpty() && sectionMoved);
                if (left_out.joinIntoString (",") != lastLeftOut)
                {
                    lastLeftOut = left_out.joinIntoString (",");
                    if (left_out.size() > 0)
                        showMessage ("No room in the playlist bar for " + left_out.joinIntoString (", ") + ": widen the window, or right-click a section there to put it back in the toolbar.");
                }
                ev->onDockMenu = [this] (const String& id) { showDockMenu (id); };
            }
            else
                for (auto& id : docked)
                    for (auto* c : componentsOf (id)) c->setBounds ({});
            for (auto& id : docked)
                for (auto* c : componentsOf (id)) c->toFront (false);
        }

        if (startScreen != nullptr)
        {
            startScreen->setBounds (getLocalBounds());
            startScreen->toFront (false);
        }
        if (specialMenu != nullptr)
        {
            specialMenu->setBounds (getLocalBounds());
            specialMenu->toFront (false);
        }
        if (templateManager != nullptr)
        {
            templateManager->setBounds (getLocalBounds());
            templateManager->toFront (false);
        }
    }

    Array<Component*> MainComponent::componentsOf (const String& id)
    {
        Array<Component*> out;
        if (id == "views" || id == "tools")
            for (auto& tid : id == "views" ? viewTabs : toolTabs)
                if (auto* t = tabById (tid)) out.add (t);
        if (id == "transport")
            out.addArray (Array<Component*> { &toStartButton, &playButton, &stopButton, &recordButton, &recordOptionsButton, &loopButton, &trackingButton });
        if (id == "metronome") out.add (&metronomeButton);
        if (id == "counter")
            out.addArray (Array<Component*> { &positionLabel, &timeLabel, &bpmLabel, &keyLabel, &tapButton });
        if (id == "meters" && masterScope != nullptr) out.add (masterScope.get());
        if (id == "vocal" && vocalMeter != nullptr)   out.add (vocalMeter.get());
        if (id == "session") out.addArray (Array<Component*> { &sessionButton, &importStemsButton });
        return out;
    }

    void MainComponent::setDocked (const String& id, bool docked)
    {
        dockedSections.removeString (id);
        if (docked)
        {
            dockedSections.add (id);
            sectionPos.erase (id);
            hiddenSections.removeString (id);
            showMessage (sectionCaption (id).toLowerCase().replaceSection (0, 1, sectionCaption (id).substring (0, 1))
                         + " is in the playlist bar now. Right-click its frame there to put it back.");
        }
        saveToolbar();             // lays the toolbar out without it (or with it again)
        saveSectionPositions();    // and remembers where the others are now
    }

    void MainComponent::showDockMenu (const String& id)
    {
        PopupMenu m;
        m.addSectionHeader (sectionCaption (id));
        auto noRoom = autoDocked.contains (id);
        m.addItem (1, noRoom ? "Back to the toolbar (widen the window first)" : "Back to the toolbar", ! noRoom);
        m.addItem (2, "Hide it");
        m.showMenuAsync (PopupMenu::Options().withMousePosition(), [this, id] (int r)
        {
            if (r == 1) setDocked (id, false);
            if (r == 2) { dockedSections.removeString (id); hiddenSections.addIfNotAlreadyThere (id); saveToolbar(); }
        });
    }
}

namespace mixchive
{
    void MainComponent::showAudioPreferences (int section)
    {
        if (audioPreferences == nullptr)
            audioPreferences = std::make_unique<AudioPreferencesWindow> (ctx, settings, [this]
            {
                juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MainComponent> (this)]
                {
                    if (safe) safe->audioPreferences.reset();
                });
            });
        if (section >= 0)
            audioPreferences->getPreferences().showSection (section);
        audioPreferences->setVisible (true);
        audioPreferences->toFront (true);
    }
}

namespace mixchive
{
    void MainComponent::captureNow()
    {
        if (session.isRecording())
        {
            showMessage ("You're recording already.");
            return;
        }
        session.beginAction ("Capture");
        juce::String message;
        session.captureLastSeconds (30.0, "Captured", message);
        showMessage (message);
    }
}

namespace mixchive
{
    void MainComponent::writeWindowPreview (te::Engine& engine, PluginCatalog& catalog, const File& png, const StringArray& docked, int width)
    {
        if (auto guideTab = SystemStats::getEnvironmentVariable ("KORD_PREVIEW_GUIDE", {}); guideTab.isNotEmpty())
        {
            auto img = help::renderGuide (guideTab.getIntValue(), width, 760, SystemStats::getEnvironmentVariable ("KORD_PREVIEW_FILTER", {}));
            png.deleteFile();
            FileOutputStream os (png);
            PNGImageFormat().writeImageToStream (img, os);
            return;
        }
        auto real = PropertiesFile (settingsOptions()).getFile();
        auto temp = File::createTempFile ("kord-settings");
        temp.createDirectory();
        real.copyFileTo (temp.getChildFile ("Settings.xml"));
        settingsFolderOverride() = temp.getFullPathName();
        {
            MainComponent mc (engine, catalog);
            mc.startScreen.reset();
            // KORD_PREVIEW_NEWUSER=1: the toolbar as a new user gets it.
            if (SystemStats::getEnvironmentVariable ("KORD_PREVIEW_NEWUSER", {}).isNotEmpty())
            {
                mc.sectionPos.clear();
                mc.hiddenSections.clear();
                mc.sectionOrder = StringArray { "views", "transport", "metronome", "counter", "meters", "vocal", "|", "session", "tools" };
            }
            mc.dockedSections = docked;
            mc.showPage (editPage);
            mc.setSize (width, 640);
            mc.resized();
            // KORD_PREVIEW_LOCAL=<sample>: draw the first local tool (if this build has one) instead.
            if (auto sample = SystemStats::getEnvironmentVariable ("KORD_PREVIEW_LOCAL", {}); sample.isNotEmpty() && ! localTools().empty() && localTools()[0].preview)
            {
                localTools()[0].preview (mc.ctx, png, File (sample));
                return;
            }
            // KORD_PREVIEW_TEMPLATES=<kind>,<index>: the template manager.
            if (auto tm = SystemStats::getEnvironmentVariable ("KORD_PREVIEW_TEMPLATES", {}); tm.isNotEmpty())
            {
                mc.setSize (width, 780);
                mc.showTemplateManager (tm.upToFirstOccurrenceOf (",", false, false).getIntValue());
                mc.templateManager->select (tm.upToFirstOccurrenceOf (",", false, false).getIntValue(), tm.fromFirstOccurrenceOf (",", false, false).getIntValue());
                auto shot = mc.createComponentSnapshot (mc.getLocalBounds(), true, 1.0f);
                png.deleteFile();
                FileOutputStream os (png);
                PNGImageFormat().writeImageToStream (shot, os);
                return;
            }
            // KORD_PREVIEW_TIMEMACHINE=1: a throwaway session in a temp folder with a few versions, and the Time Machine.
            if (SystemStats::getEnvironmentVariable ("KORD_PREVIEW_TIMEMACHINE", {}).isNotEmpty())
            {
                auto dir = File::createTempFile ("kord-tm");
                dir.createDirectory();
                String error;
                mc.session.newBuiltInSession (1);
                mc.session.saveAs (dir.getChildFile ("Preview Song").getChildFile ("Preview Song.kdp"), error);
                auto tracks = mc.session.getMixerTracks();
                for (int step = 0; step < 6; ++step)
                {
                    if (auto* t = tracks[step % jmax (1, tracks.size())])
                    {
                        if (auto* vp = t->pluginList.template findFirstPluginOfType<te::VolumeAndPanPlugin>()) { vp->setVolumeDb (-2.0f - 2.5f * (float) step); vp->setPan (step % 2 ? 0.3f : -0.2f); }
                        if (step == 3) if (auto* at = dynamic_cast<te::AudioTrack*> (t)) at->setMute (true);
                        for (auto* p : t->pluginList.getPlugins())
                            if (p->getNumAutomatableParameters() > 0 && step % 2 == 0) { p->getAutomatableParameter (0)->setParameter (0.2f + 0.1f * (float) step, sendNotificationSync); break; }
                    }
                    mc.session.takeSnapshot ("(auto)");
                }
                auto img = renderTimeMachinePreview (mc.ctx, width, 940);
                png.deleteFile();
                FileOutputStream os (png);
                PNGImageFormat().writeImageToStream (img, os);
                dir.deleteRecursively();
                settingsFolderOverride() = {};
                temp.deleteRecursively();
                return;
            }
            // KORD_PREVIEW_SPECIAL=<tool id>|empty (a made-up vocal), or KORD_PREVIEW_SAVE=1: the save question.
            auto special = SystemStats::getEnvironmentVariable ("KORD_PREVIEW_SPECIAL", {});
            auto question = SystemStats::getEnvironmentVariable ("KORD_PREVIEW_SAVE", {}).isNotEmpty();
            if (special.isNotEmpty() || question)
            {
                Image img;
                if (question)
                {
                    SaveQuestion q ("NIGHT DRIVE", "You made changes since the last save at 16:07. If you don't save, they're lost.", [] (SaveQuestion::Answer) {});
                    img = q.createComponentSnapshot (q.getLocalBounds(), true, 2.0f);
                }
                else
                {
                    AudioBuffer<float> v;
                    if (special != "empty")
                    {
                        v.setSize (1, 48000 * 5);
                        v.clear();
                        Random rnd (7);
                        double at = 1.6;
                        while (at < 4.6)
                        {
                            auto len = 0.16 + 0.22 * rnd.nextDouble(); auto f = 170.0 + 90.0 * rnd.nextDouble();
                            for (int i = 0; i < (int) (len * 48000); ++i)
                            {
                                auto t = i / 48000.0, e = std::exp (-t * 7.0) * jmin (1.0, t * 60.0);
                                float y = 0; for (int h = 1; h < 12; ++h) y += (float) (std::sin (MathConstants<double>::twoPi * f * h * t) / h);
                                v.setSample (0, (int) (at * 48000) + i, 0.35f * (float) e * y);
                            }
                            at += len + 0.03 + 0.12 * rnd.nextDouble();
                        }
                    }
                    mc.session.setBpm (140.0);
                    auto previewTool = SpecialTool::reverseReverb;
                    for (auto& t : specialtools::tools()) if (t.id == special) previewTool = t.kind;
                    img = renderSpecialToolPreview (mc.ctx, previewTool, v, 48000.0);
                }
                png.deleteFile();
                FileOutputStream os (png);
                PNGImageFormat().writeImageToStream (img, os);
                return;
            }
            if (SystemStats::getEnvironmentVariable ("KORD_PREVIEW_SPECIALMENU", {}).isNotEmpty())   // the Special tools screen
            {
                mc.setSize (width, 780);
                mc.showSpecialMenu();
                auto shot = mc.createComponentSnapshot (mc.getLocalBounds(), true, 1.0f);
                png.deleteFile();
                FileOutputStream os (png);
                PNGImageFormat().writeImageToStream (shot, os);
                return;
            }
            // KORD_PREVIEW_TOUR=<step>: the whole window with the tour at that step.
            auto tourStep = SystemStats::getEnvironmentVariable ("KORD_PREVIEW_TOUR", {});
            if (tourStep.isNotEmpty())
            {
                mc.setSize (width, 860);
                mc.resized();
                mc.startTour();
                if (auto* t = dynamic_cast<help::TourOverlay*> (mc.tourOverlay.get()))
                    t->jumpTo (tourStep.getIntValue());
            }
            auto img = mc.createComponentSnapshot (tourStep.isNotEmpty() ? mc.getLocalBounds() : mc.getLocalBounds().withHeight (150), true, 1.0f);
            png.deleteFile();
            FileOutputStream os (png);
            PNGImageFormat().writeImageToStream (img, os);
        }
        settingsFolderOverride() = {};
        temp.deleteRecursively();
    }
}
