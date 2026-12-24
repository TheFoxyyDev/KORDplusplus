#include "Views.h"
#include "Shared/PluginNaming.h"

namespace mixchive
{
    using namespace juce;

    enum AcceptanceColumns { aName = 1, aFormat, aResult, aLoad, aLatency, aProcess, aAutomation, aState, aNotes };

    const std::vector<AcceptanceView::MustHave>& AcceptanceView::mustHaves()
    {
        static const std::vector<MustHave> list {
            { "The God Particle (master)", "Cradle",   "The God Particle",   true  },
            { "Valhalla VintageVerb",      "Valhalla", "ValhallaVintageVerb", false },
            { "ROSSVERB",                  "",         "ROSSVERB",            false },
            { "Waves H-Delay Stereo",      "Waves",    "H-Delay Stereo",      false },
        };
        return list;
    }

    AcceptanceView::AcceptanceView (AppContext& c) : ctx (c)
    {
        intro.setText ("Each plugin is loaded in a separate helper process, fed 3 s of noise, checked for latency, "
                       "automated, then saved and recalled into a fresh copy. A crash or hang only stops the helper. "
                       "Then open each must-have plugin in the session to check its window by eye.",
                       dontSendNotification);
        intro.setColour (Label::textColourId, theme::dim);
        intro.setFont (theme::ui (13.0f));
        intro.setJustificationType (Justification::topLeft);

        summary.setFont (theme::ui (16.0f, true));
        progressLabel.setFont (theme::ui (13.0f));
        progressLabel.setColour (Label::textColourId, theme::dim);

        mustButton.onClick = [this]
        {
            Array<PluginDescription> list;
            for (auto& r : rows)
                if (r.mustHave && r.desc)
                    list.add (*r.desc);
            run (list);
        };
        wavesButton.onClick  = [this] { run (wavesPlugins()); };
        allButton.onClick    = [this] { run (ctx.catalog.getPreferredPlugins (true)); };
        cancelButton.onClick = [this] { ctx.acceptance.cancel(); };
        tryButton.onClick    = [this] { trySelectedInSession(); };
        recallButton.setTooltip ("Saves the open session, loads it into a second copy with fresh plugin instances, "
                                 "and compares every plugin's settings.");
        recallButton.onClick = [this]
        {
            bool ok = false;
            auto report = ctx.session.runRoundTripCheck (ok);
            AlertWindow::showMessageBoxAsync (ok ? MessageBoxIconType::InfoIcon : MessageBoxIconType::WarningIcon,
                                              ok ? "Save & recall: all passed" : "Save & recall: problems found",
                                              report, "OK", this);
        };

        auto& h = table.getHeader();
        h.addColumn ("Plugin", aName, 240, 120);
        h.addColumn ("Format", aFormat, 60);
        h.addColumn ("Result", aResult, 70);
        h.addColumn ("Load", aLoad, 70);
        h.addColumn ("Latency", aLatency, 110);
        h.addColumn ("Audio", aProcess, 60);
        h.addColumn ("Automation", aAutomation, 90);
        h.addColumn ("State recall", aState, 95);
        h.addColumn ("Notes", aNotes, 420, 100);
        table.setModel (this);
        table.setRowHeight (28);

        for (auto* comp : std::initializer_list<Component*> { &intro, &summary, &progressLabel, &mustButton, &wavesButton,
                                                             &allButton, &cancelButton, &tryButton, &recallButton, &progressBar, &table })
            addAndMakeVisible (comp);

        progressBar.setVisible (false);
        cancelButton.setEnabled (false);

        ctx.acceptance.onProgress = [this] (const String& msg, int done, int total)
        {
            progress = total > 0 ? (double) done / total : 0.0;
            progressLabel.setText (String (done) + " of " + String (total) + " tested. " + msg, dontSendNotification);
        };

        ctx.acceptance.onFinished = [this]
        {
            progressBar.setVisible (false);
            cancelButton.setEnabled (false);
            for (auto* b : { &mustButton, &wavesButton, &allButton })
                b->setEnabled (true);
            progressLabel.setText ("Finished.", dontSendNotification);
            rebuild();
        };

        ctx.catalog.addChangeListener (this);
        rebuild();
    }

    AcceptanceView::~AcceptanceView()
    {
        ctx.catalog.removeChangeListener (this);
        ctx.acceptance.onProgress = nullptr;
        ctx.acceptance.onFinished = nullptr;
    }

    Array<PluginDescription> AcceptanceView::wavesPlugins() const
    {
        // One entry per Waves plugin: the Stereo variant if there is one. Mono and
        // Mono/Stereo variants share the same code, so testing all three triples the time.
        std::map<String, PluginDescription> byBase;
        for (auto& d : ctx.catalog.getPreferredPlugins (true))
        {
            if (! naming::isWaves (d))
                continue;

            auto v = naming::splitWavesVariant (d.name);
            auto it = byBase.find (v.base);
            if (it == byBase.end() || v.variant == "Stereo")
                byBase[v.base] = d;
        }

        Array<PluginDescription> list;
        for (auto& [base, d] : byBase)
            list.add (d);
        return list;
    }

    void AcceptanceView::run (Array<PluginDescription> list)
    {
        if (list.isEmpty())
        {
            progressLabel.setText ("Nothing to test yet. Scan your plugins in the Plugins tab first.", dontSendNotification);
            return;
        }

        lastRun = list;
        progress = 0.0;
        progressBar.setVisible (true);
        cancelButton.setEnabled (true);
        for (auto* b : { &mustButton, &wavesButton, &allButton })
            b->setEnabled (false);

        progressLabel.setText ("Starting " + String (list.size()) + " test(s)...", dontSendNotification);
        ctx.acceptance.start (list, ctx.session.sampleRate(), 512);
        rebuild();
    }

    void AcceptanceView::changeListenerCallback (ChangeBroadcaster*) { rebuild(); }

    void AcceptanceView::rebuild()
    {
        rows.clear();
        StringArray seen;

        for (auto& m : mustHaves())
        {
            Row r { m.label, ctx.catalog.findPreferred (m.vendor, m.name), true, m.master };
            if (r.desc)
                seen.add (r.desc->createIdentifierString());
            rows.push_back (r);
        }

        for (auto& d : lastRun)
            if (! seen.contains (d.createIdentifierString()))
                rows.push_back ({ d.name, d, false, false });

        // Summary over must-haves and the last run.
        int pass = 0, warn = 0, fail = 0, untested = 0, mustOk = 0, mustTotal = 0;
        for (auto& r : rows)
        {
            const XmlElement* t = r.desc ? ctx.catalog.getTestResult (r.desc->createIdentifierString()) : nullptr;
            auto s = t != nullptr ? t->getStringAttribute ("overall") : String();

            if (r.mustHave)
            {
                ++mustTotal;
                if (s == "pass" || s == "warn") ++mustOk;
            }

            if      (s == "pass") ++pass;
            else if (s == "warn") ++warn;
            else if (s == "fail") ++fail;
            else                  ++untested;
        }

        summary.setText ("Must-have: " + String (mustOk) + "/" + String (mustTotal) + " passing     "
                         + String (pass) + " pass  " + String (warn) + " warn  " + String (fail) + " fail  "
                         + String (untested) + " untested", dontSendNotification);
        summary.setColour (Label::textColourId, fail > 0 ? theme::bad : (mustOk == mustTotal ? theme::good : theme::text));

        wavesButton.setButtonText ("Test all Waves (" + String (wavesPlugins().size()) + ")");
        table.updateContent();
        table.repaint();
    }

    void AcceptanceView::trySelectedInSession()
    {
        auto row = table.getSelectedRow();
        if (! isPositiveAndBelow (row, (int) rows.size()) || ! rows[(size_t) row].desc)
            return;

        auto& r = rows[(size_t) row];
        String error;
        auto target = r.master ? SessionController::Target::master : SessionController::Target::track;
        auto p = ctx.session.addPlugin (*r.desc, target, error);

        if (error.isNotEmpty())
        {
            ctx.showMessage (error);
            return;
        }

        if (p != nullptr)
            p->showWindowExplicitly();

        ctx.showMessage ("Opened " + r.desc->name + " on the " + String (r.master ? "master" : "track")
                         + ". Check its window, press Play, then use \"Check save & recall\".");
        ctx.showTab (0);
    }

    //==========================================================================
    int AcceptanceView::getNumRows() { return (int) rows.size(); }

    void AcceptanceView::paintRowBackground (Graphics& g, int row, int, int, bool selected)
    {
        if (selected)
            g.fillAll (theme::accent.withAlpha (0.22f));
        else if (isPositiveAndBelow (row, (int) rows.size()) && rows[(size_t) row].mustHave)
            g.fillAll (theme::raised);
        else if (row % 2)
            g.fillAll (theme::panel.brighter (0.02f));
    }

    void AcceptanceView::paintCell (Graphics& g, int rowIndex, int col, int w, int h, bool)
    {
        if (! isPositiveAndBelow (rowIndex, (int) rows.size()))
            return;

        auto& r = rows[(size_t) rowIndex];
        auto area = Rectangle<int> (8, 0, w - 12, h);
        const XmlElement* t = r.desc ? ctx.catalog.getTestResult (r.desc->createIdentifierString()) : nullptr;

        auto status = [&] (const char* key) -> std::pair<String, Colour>
        {
            if (t == nullptr || ! t->hasAttribute (key)) return { "-", theme::dim };
            auto s = t->getStringAttribute (key);
            return { s.toUpperCase(), theme::forStatus (s) };
        };

        String text;
        Colour colour = theme::text;
        g.setFont (theme::ui (14.0f));

        switch (col)
        {
            case aName:
                text = r.label;
                g.setFont (theme::ui (14.0f, r.mustHave));
                break;
            case aFormat:
                text = r.desc ? naming::formatLabel (r.desc->pluginFormatName) : String();
                colour = theme::dim;
                break;
            case aResult:
                if (! r.desc) { text = "MISSING"; colour = theme::bad; }
                else std::tie (text, colour) = status ("overall");
                break;
            case aLoad:
                if (t != nullptr && t->hasAttribute ("loadMs"))
                    text = t->getStringAttribute ("loadMs") + " ms";
                colour = theme::dim;
                g.setFont (theme::mono (12.0f));
                break;
            case aLatency:
                if (t != nullptr && t->hasAttribute ("latencySamples"))
                {
                    auto smp = t->getIntAttribute ("latencySamples");
                    auto rate = t->getDoubleAttribute ("rate", 48000.0);
                    text = String (smp) + " / " + String (1000.0 * smp / rate, 1) + " ms";
                    colour = smp > 0 ? theme::warn : theme::dim;
                }
                g.setFont (theme::mono (12.0f));
                break;
            case aProcess:     std::tie (text, colour) = status ("process"); break;
            case aAutomation:  std::tie (text, colour) = status ("automation"); break;
            case aState:       std::tie (text, colour) = status ("state"); break;
            case aNotes:
                g.setFont (theme::ui (13.0f));
                colour = theme::dim;
                if (! r.desc)
                    text = "Not found in the plugin catalog. Scan plugins first; if it's installed, rescan its file.";
                else if (t == nullptr)
                    text = "Not tested yet.";
                else
                    for (auto key : { "loadNote", "processNote", "automationNote", "stateNote" })
                        if (t->getStringAttribute (key).isNotEmpty())
                            text << t->getStringAttribute (key) << " ";
                if (text.isEmpty() && t != nullptr)
                    text = "Sidechain inputs: " + String (t->getIntAttribute ("sidechainInputs"))
                           + ". Has its own UI: " + (t->getBoolAttribute ("hasEditor") ? "yes" : "no") + ".";
                break;
            default: break;
        }

        g.setColour (colour);
        g.drawText (text, area, Justification::centredLeft, true);
    }

    String AcceptanceView::getCellTooltip (int rowIndex, int)
    {
        if (! isPositiveAndBelow (rowIndex, (int) rows.size()) || ! rows[(size_t) rowIndex].desc)
            return {};

        auto& d = *rows[(size_t) rowIndex].desc;
        String tip = d.fileOrIdentifier;

        if (auto* t = ctx.catalog.getTestResult (d.createIdentifierString()))
            for (auto key : { "loadNote", "processNote", "automationNote", "stateNote" })
                if (t->getStringAttribute (key).isNotEmpty())
                    tip << "\n" << t->getStringAttribute (key);

        return tip;
    }

    void AcceptanceView::paint (Graphics& g) { g.fillAll (theme::bg); }

    void AcceptanceView::resized()
    {
        auto r = getLocalBounds().reduced (16);
        intro.setBounds (r.removeFromTop (40));
        r.removeFromTop (8);

        auto buttons = r.removeFromTop (32);
        mustButton.setBounds (buttons.removeFromLeft (190));
        buttons.removeFromLeft (8);
        wavesButton.setBounds (buttons.removeFromLeft (180));
        buttons.removeFromLeft (8);
        allButton.setBounds (buttons.removeFromLeft (150));
        buttons.removeFromLeft (8);
        cancelButton.setBounds (buttons.removeFromLeft (70));
        tryButton.setBounds (buttons.removeFromRight (150));
        buttons.removeFromRight (8);
        recallButton.setBounds (buttons.removeFromRight (220));

        r.removeFromTop (10);
        summary.setBounds (r.removeFromTop (26));
        r.removeFromTop (6);

        auto bottom = r.removeFromBottom (28);
        progressBar.setBounds (bottom.removeFromLeft (160).reduced (0, 6));
        bottom.removeFromLeft (8);
        progressLabel.setBounds (bottom);
        r.removeFromBottom (8);
        table.setBounds (r);
    }
}
