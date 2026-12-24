#include "Views.h"
#include "Shared/PluginNaming.h"

namespace mixchive
{
    using namespace juce;

    enum BrowserColumns { colName = 1, colFormat, colVersion, colTest, colLatency, colStatus };

    PluginBrowserView::PluginBrowserView (AppContext& c) : ctx (c)
    {
        search.setTextToShowWhenEmpty ("Search by plugin or vendor", theme::dim);
        search.onTextChange = [this] { rebuild(); };
        effectsOnly.setToggleState (true, dontSendNotification);
        effectsOnly.onClick = [this] { rebuild(); };
        problemsOnly.onClick = [this] { rebuild(); };

        scanButton.onClick      = [this] { startScan (false); };
        rescanAllButton.onClick = [this] { startScan (true); };
        rescanButton.onClick    = [this] { rescanSelected(); };
        blockButton.onClick     = [this] { toggleBlockSelected(); };
        addTrackButton.onClick  = [this] { addSelectedTo (SessionController::Target::track); };
        addMasterButton.onClick = [this] { addSelectedTo (SessionController::Target::master); };

        wavesLabel.setFont (theme::ui (13.0f));
        wavesLabel.setColour (Label::textColourId, theme::dim);
        progressLabel.setFont (theme::ui (13.0f));
        progressLabel.setColour (Label::textColourId, theme::dim);

        auto& h = table.getHeader();
        h.addColumn ("Plugin", colName, 300, 120);
        h.addColumn ("Format", colFormat, 70);
        h.addColumn ("Version", colVersion, 90);
        h.addColumn ("Test", colTest, 60);
        h.addColumn ("Latency", colLatency, 80);
        h.addColumn ("Status", colStatus, 420, 120);
        table.setModel (this);
        table.setRowHeight (26);
        table.setMultipleSelectionEnabled (false);

        for (auto* comp : std::initializer_list<Component*> { &search, &effectsOnly, &problemsOnly, &scanButton, &rescanAllButton,
                                                             &rescanButton, &blockButton, &addTrackButton, &addMasterButton,
                                                             &wavesLabel, &progressLabel, &progressBar, &table })
            addAndMakeVisible (comp);

        progressBar.setVisible (false);

        ctx.catalog.addChangeListener (this);
        rebuild();
    }

    PluginBrowserView::~PluginBrowserView()
    {
        ctx.catalog.removeChangeListener (this);
    }

    void PluginBrowserView::changeListenerCallback (ChangeBroadcaster*) { rebuild(); }

    void PluginBrowserView::scanProgress (const String& msg, int done, int total)
    {
        progressBar.setVisible (true);
        progress = total > 0 ? (double) done / total : 0.0;
        progressLabel.setText (String (done) + " of " + String (total) + " files. " + msg, dontSendNotification);
    }

    void PluginBrowserView::scanFinished (int problems)
    {
        progressBar.setVisible (false);
        progressLabel.setText (problems == 0 ? "Scan finished. No problems."
                                             : "Scan finished. " + String (problems) + " file(s) failed: tick \"Problems only\" to see why.",
                               dontSendNotification);
        updateButtons();
    }

    void PluginBrowserView::startScan (bool everything)
    {
        if (ctx.scanner.isScanning())
            return;

        auto work = ctx.catalog.findWork (everything, everything);

        if (work.empty())
        {
            progressLabel.setText ("Everything is up to date. " + String (ctx.catalog.getAllPlugins().size())
                                   + " plugins known.", dontSendNotification);
            return;
        }

        int waves = 0;
        for (auto& w : work)
            if (w.reason == "Waves update detected")
                ++waves;

        progress = 0.0;
        progressBar.setVisible (true);
        progressLabel.setText ((waves > 0 ? "Waves update detected. " : String())
                               + "Scanning " + String ((int) work.size()) + " file(s) in separate processes...",
                               dontSendNotification);
        ctx.scanner.start (std::move (work));
        updateButtons();
    }

    void PluginBrowserView::rebuild()
    {
        rows.clear();
        auto q = search.getText().trim();

        if (problemsOnly.getToggleState())
        {
            for (auto& e : ctx.catalog.getEntries())
                if (e.isProblem() && (q.isEmpty() || e.displayName().containsIgnoreCase (q)))
                    rows.push_back ({ Row::problem, e.displayName(), {}, e });
        }
        else
        {
            String vendor;
            size_t headerIndex = 0;

            for (auto& d : ctx.catalog.getPreferredPlugins (effectsOnly.getToggleState()))
            {
                auto v = naming::displayVendor (d);
                if (q.isNotEmpty() && ! d.name.containsIgnoreCase (q) && ! v.containsIgnoreCase (q))
                    continue;

                if (v != vendor)
                {
                    vendor = v;
                    headerIndex = rows.size();
                    rows.push_back ({ Row::header, v });
                }

                rows[headerIndex].count++;
                rows.push_back ({ Row::plugin, d.name, d });
            }
        }

        auto shells = ctx.catalog.installedWaveShellVersions();
        wavesLabel.setText (shells.isEmpty() ? "Waves: no WaveShells scanned yet."
                                             : "Waves: " + String (ctx.catalog.countWavesPlugins()) + " plugins, newest shell "
                                               + shells[0] + " (installed: " + shells.joinIntoString (", ") + ")",
                            dontSendNotification);

        table.updateContent();
        table.repaint();
        updateButtons();
    }

    void PluginBrowserView::updateButtons()
    {
        auto row = table.getSelectedRow();
        auto valid = isPositiveAndBelow (row, (int) rows.size());
        auto isPlugin = valid && rows[(size_t) row].kind == Row::plugin;
        auto scanning = ctx.scanner.isScanning();

        scanButton.setEnabled (! scanning);
        rescanAllButton.setEnabled (! scanning);
        rescanButton.setEnabled (! scanning && valid && rows[(size_t) row].kind != Row::header);
        blockButton.setEnabled (isPlugin);
        addTrackButton.setEnabled (isPlugin);
        addMasterButton.setEnabled (isPlugin);

        if (isPlugin)
            blockButton.setButtonText (ctx.catalog.isBlocked (rows[(size_t) row].desc.createIdentifierString()) ? "Unblock" : "Block");
    }

    void PluginBrowserView::addSelectedTo (SessionController::Target target)
    {
        auto row = table.getSelectedRow();
        if (! isPositiveAndBelow (row, (int) rows.size()) || rows[(size_t) row].kind != Row::plugin)
            return;

        String error;
        auto p = ctx.session.addPlugin (rows[(size_t) row].desc, target, error);

        if (error.isNotEmpty())
        {
            ctx.showMessage (error);
            return;
        }

        ctx.showMessage ("Added " + rows[(size_t) row].desc.name + (target == SessionController::Target::master ? " to the master." : " to the track."));
        if (p != nullptr)
            p->showWindowExplicitly();
    }

    void PluginBrowserView::rescanSelected()
    {
        auto row = table.getSelectedRow();
        if (! isPositiveAndBelow (row, (int) rows.size()))
            return;

        auto& r = rows[(size_t) row];
        const PluginCatalog::FileEntry* entry = r.kind == Row::problem ? &r.entry : ctx.catalog.findEntryFor (r.desc);
        if (entry == nullptr)
            return;

        auto item = ctx.catalog.workItemFor (*entry);
        item.fingerprint = PluginCatalog::fingerprintFor (item.format, item.id, entry->fingerprint.fromFirstOccurrenceOf ("au:", false, false));
        progressBar.setVisible (true);
        progress = 0.0;
        ctx.scanner.start ({ item });
        updateButtons();
    }

    void PluginBrowserView::toggleBlockSelected()
    {
        auto row = table.getSelectedRow();
        if (! isPositiveAndBelow (row, (int) rows.size()) || rows[(size_t) row].kind != Row::plugin)
            return;

        auto uid = rows[(size_t) row].desc.createIdentifierString();
        ctx.catalog.setBlocked (uid, ! ctx.catalog.isBlocked (uid));
    }

    //==========================================================================
    int PluginBrowserView::getNumRows() { return (int) rows.size(); }

    void PluginBrowserView::paintRowBackground (Graphics& g, int row, int, int, bool selected)
    {
        if (! isPositiveAndBelow (row, (int) rows.size()))
            return;

        if (rows[(size_t) row].kind == Row::header)
            g.fillAll (theme::raised);
        else if (selected)
            g.fillAll (theme::accent.withAlpha (0.22f));
        else if (row % 2)
            g.fillAll (theme::panel.brighter (0.02f));
    }

    void PluginBrowserView::paintCell (Graphics& g, int rowIndex, int col, int w, int h, bool)
    {
        if (! isPositiveAndBelow (rowIndex, (int) rows.size()))
            return;

        auto& row = rows[(size_t) rowIndex];
        auto area = Rectangle<int> (8, 0, w - 12, h);

        if (row.kind == Row::header)
        {
            if (col == colName)
            {
                g.setColour (theme::text);
                g.setFont (theme::ui (13.0f, true));
                g.drawText (row.title.toUpperCase() + "   " + String (row.count), area, Justification::centredLeft, false);
            }
            return;
        }

        String text;
        Colour colour = theme::text;
        g.setFont (theme::ui (14.0f));

        if (row.kind == Row::problem)
        {
            auto& e = row.entry;
            switch (col)
            {
                case colName:    text = e.displayName(); break;
                case colFormat:  text = naming::formatLabel (e.format); break;
                case colVersion: text = naming::waveShellVersion (e.id); break;
                case colTest:    text = e.status.toUpperCase(); colour = theme::forStatus (e.status); break;
                case colStatus:  text = e.message; colour = theme::dim; g.setFont (theme::ui (13.0f)); break;
                default: break;
            }
        }
        else
        {
            auto& d = row.desc;
            auto uid = d.createIdentifierString();
            auto* test = ctx.catalog.getTestResult (uid);
            auto blocked = ctx.catalog.isBlocked (uid);

            switch (col)
            {
                case colName:
                    text = d.name;
                    colour = blocked ? theme::dim : theme::text;
                    break;
                case colFormat:  text = naming::formatLabel (d.pluginFormatName); colour = theme::dim; break;
                case colVersion: text = naming::rankingVersion (d); colour = theme::dim; break;
                case colTest:
                    if (test != nullptr)
                    {
                        auto s = test->getStringAttribute ("overall");
                        text = s.toUpperCase();
                        colour = theme::forStatus (s);
                    }
                    else
                    {
                        text = "-"; colour = theme::dim;
                    }
                    break;
                case colLatency:
                    if (test != nullptr && test->hasAttribute ("latencySamples"))
                        text = test->getStringAttribute ("latencySamples") + " smp";
                    g.setFont (theme::mono (12.0f));
                    colour = theme::dim;
                    break;
                case colStatus:
                    g.setFont (theme::ui (13.0f));
                    colour = theme::dim;
                    if (blocked)
                    {
                        text = "Blocked: won't load in sessions";
                        colour = theme::bad;
                    }
                    else if (test != nullptr && test->getStringAttribute ("overall") != "pass")
                    {
                        for (auto key : { "loadNote", "processNote", "stateNote", "automationNote" })
                            if (test->getStringAttribute (key).isNotEmpty())
                                text << test->getStringAttribute (key) << " ";
                    }
                    else if (d.isInstrument)
                    {
                        text = "Instrument";
                    }
                    break;
                default: break;
            }
        }

        g.setColour (colour);
        g.drawText (text, area, Justification::centredLeft, true);
    }

    String PluginBrowserView::getCellTooltip (int rowIndex, int)
    {
        if (! isPositiveAndBelow (rowIndex, (int) rows.size()))
            return {};

        auto& row = rows[(size_t) rowIndex];
        if (row.kind == Row::problem)
            return row.entry.id + "\n" + row.entry.message;
        if (row.kind == Row::plugin)
            return row.desc.fileOrIdentifier;
        return {};
    }

    void PluginBrowserView::selectedRowsChanged (int) { updateButtons(); }

    void PluginBrowserView::cellDoubleClicked (int, int, const MouseEvent&)
    {
        addSelectedTo (SessionController::Target::track);
    }

    void PluginBrowserView::paint (Graphics& g) { g.fillAll (theme::bg); }

    void PluginBrowserView::resized()
    {
        auto r = getLocalBounds().reduced (16);

        auto top = r.removeFromTop (32);
        search.setBounds (top.removeFromLeft (jmin (320, top.getWidth() / 3)));
        top.removeFromLeft (12);
        effectsOnly.setBounds (top.removeFromLeft (120));
        problemsOnly.setBounds (top.removeFromLeft (130));
        rescanAllButton.setBounds (top.removeFromRight (150));
        top.removeFromRight (8);
        scanButton.setBounds (top.removeFromRight (170));

        r.removeFromTop (8);
        wavesLabel.setBounds (r.removeFromTop (22));
        r.removeFromTop (6);

        auto bottom = r.removeFromBottom (32);
        addMasterButton.setBounds (bottom.removeFromRight (130));
        bottom.removeFromRight (8);
        addTrackButton.setBounds (bottom.removeFromRight (120));
        bottom.removeFromRight (8);
        blockButton.setBounds (bottom.removeFromRight (90));
        bottom.removeFromRight (8);
        rescanButton.setBounds (bottom.removeFromRight (150));
        bottom.removeFromRight (12);
        progressBar.setBounds (bottom.removeFromLeft (160).reduced (0, 8));
        bottom.removeFromLeft (8);
        progressLabel.setBounds (bottom);

        r.removeFromBottom (8);
        table.setBounds (r);
    }
}
