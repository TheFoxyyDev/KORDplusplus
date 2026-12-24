#include "ChannelStrip.h"
#include "MasterMeters.h"
#include "Shared/PluginNaming.h"

namespace mixchive
{
    using namespace juce;

    //==========================================================================
    MixView::MixView (AppContext& c) : ctx (c)
    {
        panel = std::make_unique<MixPanel> (ctx, 10);
        addAndMakeVisible (*panel);

        addButton.setTooltip ("Add a track to the selected track's bus");
        addButton.onClick = [this]
        {
            te::FolderTrack* bus = nullptr;
            if (auto* sel = ctx.session.getSelected())
                bus = ctx.session.isBus (*sel) ? dynamic_cast<te::FolderTrack*> (sel) : sel->getParentFolderTrack();
            ctx.session.addTrack ({}, bus);
        };
        addBusButton.onClick = [this] { ctx.session.addBus ("BUS " + String (ctx.session.getBuses().size() + 1), theme::trackPalette()[theme::colours::indigo]); };

        addAndMakeVisible (addButton);
        addAndMakeVisible (addBusButton);
    }

    MixView::~MixView() = default;

    void MixView::paint (Graphics& g)
    {
        g.fillAll (theme::bg);
        g.setColour (theme::panel);
        g.fillRect (0, 0, getWidth(), 34);
        g.setColour (theme::line);
        g.drawHorizontalLine (34, 0.0f, (float) getWidth());
        g.setColour (theme::dim);
        g.setFont (theme::ui (11.0f, true));
        g.drawText ("MIX  " + String (ctx.session.getMixerTracks().size()) + " channels", 190, 0, 300, 34, Justification::centredLeft);
    }

    void MixView::resized()
    {
        auto r = getLocalBounds();
        auto bar = r.removeFromTop (35).reduced (10, 5).withTrimmedBottom (1);
        addButton.setBounds (bar.removeFromLeft (84));
        bar.removeFromLeft (6);
        addBusButton.setBounds (bar.removeFromLeft (70));
        panel->setBounds (r);
    }

    //==========================================================================
    // A big, readable row in the master chain (one per insert).
    class MasterView::ChainRow : public Component
    {
    public:
        ChainRow (AppContext& c, te::Plugin::Ptr p, int i) : ctx (c), plugin (std::move (p)), index (i)
        {
            bypass.setClickingTogglesState (true);
            bypass.setToggleState (! plugin->isEnabled(), dontSendNotification);
            bypass.setColour (TextButton::buttonOnColourId, theme::warn);
            bypass.onClick = [this] { ctx.session.insertToggledByUser (*plugin); plugin->setEnabled (! bypass.getToggleState()); ctx.session.notifyChanged(); };
            open.onClick = [this] { plugin->showWindowExplicitly(); };
            remove.onClick = [this] { auto p = plugin; auto& context = ctx; MessageManager::callAsync ([&context, p] { context.session.removePlugin (*p); }); };

            if (auto* ext = dynamic_cast<te::ExternalPlugin*> (plugin.get()))
                open.setEnabled (ext->getAudioPluginInstance() != nullptr);

            addAndMakeVisible (bypass);
            addAndMakeVisible (open);
            addAndMakeVisible (remove);
        }

        void paint (Graphics& g) override
        {
            auto r = getLocalBounds().toFloat().reduced (0.5f);
            g.setColour (theme::raised);
            g.fillRoundedRectangle (r, 4.0f);
            g.setColour (theme::line);
            g.drawRoundedRectangle (r, 4.0f, 1.0f);

            auto area = getLocalBounds().reduced (12, 0);
            g.setColour (theme::dim);
            g.setFont (theme::mono (12.0f));
            g.drawText (String::charToString ((juce_wchar) ('A' + index)), area.removeFromLeft (20), Justification::centredLeft);

            g.setColour (plugin->isEnabled() ? theme::good : theme::dim);
            g.fillEllipse (area.removeFromLeft (16).toFloat().withSizeKeepingCentre (8.0f, 8.0f));
            area.removeFromLeft (6);

            String vendor;
            if (auto* ext = dynamic_cast<te::ExternalPlugin*> (plugin.get()))
                vendor = naming::displayVendor (ext->desc);

            g.setColour (plugin->isEnabled() ? theme::text : theme::dim);
            g.setFont (theme::ui (15.0f, true));
            g.drawText (plugin->getName(), area.removeFromTop (getHeight() / 2 + 4).withTrimmedRight (260), Justification::bottomLeft, true);
            g.setColour (theme::dim);
            g.setFont (theme::ui (12.0f));
            auto smp = ctx.session.latencySamples (*plugin);
            g.drawText (vendor + "   " + String (smp) + " samples latency (" + String (1000.0 * smp / ctx.session.sampleRate(), 1) + " ms)",
                        area.withTrimmedRight (260), Justification::topLeft, true);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (12, 14);
            remove.setBounds (r.removeFromRight (70));
            r.removeFromRight (6);
            open.setBounds (r.removeFromRight (70));
            r.removeFromRight (6);
            bypass.setBounds (r.removeFromRight (80));
        }

    private:
        AppContext& ctx;
        te::Plugin::Ptr plugin;
        int index;
        TextButton bypass { "Bypass" }, open { "Open" }, remove { "Remove" };
    };

    //==========================================================================
    MasterView::MasterView (AppContext& c) : ctx (c)
    {
        chainTitle.setText ("MASTER CHAIN", dontSendNotification);
        chainTitle.setFont (theme::ui (12.0f, true));
        chainTitle.setColour (Label::textColourId, theme::dim);
        latencyLabel.setFont (theme::mono (12.0f));
        latencyLabel.setJustificationType (Justification::centredRight);

        addButton.onClick = [this]
        {
            showPluginPicker (ctx, addButton, [this] (const PluginDescription& d)
            {
                String error;
                auto p = ctx.session.addPluginTo (d, nullptr, -1, error);
                if (error.isNotEmpty())  ctx.showMessage (error);
                else if (p != nullptr)   p->showWindowExplicitly();
            });
        };

        godParticleButton.setTooltip ("Put The God Particle first on the master, as in your usual chain");
        godParticleButton.onClick = [this]
        {
            auto desc = ctx.catalog.findPreferred ("Cradle", "The God Particle");
            if (! desc)
            {
                ctx.showMessage ("The God Particle isn't in the plugin catalog. Scan your plugins first.");
                return;
            }
            String error;
            auto p = ctx.session.addPluginTo (*desc, nullptr, 0, error);
            if (error.isNotEmpty())  ctx.showMessage (error);
            else if (p != nullptr)   p->showWindowExplicitly();
        };

        for (auto* comp : std::initializer_list<Component*> { &chainTitle, &latencyLabel, &addButton, &godParticleButton })
            addAndMakeVisible (comp);
        meters = std::make_unique<MasterMeters> (ctx);
        addAndMakeVisible (*meters);

        ctx.session.addChangeListener (this);
        rebuild();
    }

    MasterView::~MasterView()
    {
        ctx.session.removeChangeListener (this);
    }

    void MasterView::changeListenerCallback (ChangeBroadcaster*) { rebuild(); }

    void MasterView::rebuild()
    {
        chainRows.clear();
        auto inserts = ctx.session.getInsertsFor (nullptr);
        bool hasGodParticle = false;

        for (int i = 0; i < inserts.size(); ++i)
        {
            addAndMakeVisible (chainRows.add (new ChainRow (ctx, inserts[i], i)));
            hasGodParticle |= inserts[i]->getName().containsIgnoreCase ("God Particle");
        }

        godParticleButton.setVisible (! hasGodParticle);

        auto smp = ctx.session.chainLatencySamples (nullptr);
        latencyLabel.setText ("Chain latency " + String (smp) + " smp  /  " + String (1000.0 * smp / ctx.session.sampleRate(), 1)
                              + " ms  (compensated)", dontSendNotification);
        latencyLabel.setColour (Label::textColourId, smp > 0 ? theme::warn : theme::dim);

        masterStrip = std::make_unique<ChannelStrip> (ctx, nullptr, 10);
        addAndMakeVisible (*masterStrip);
        resized();
        repaint();
    }

    void MasterView::paint (Graphics& g)
    {
        g.fillAll (theme::bg);

        if (chainRows.isEmpty())
        {
            g.setColour (theme::dim);
            g.setFont (theme::ui (14.0f));
            g.drawText ("No plugins on the master yet.", addButton.getX(), addButton.getY() - 60, 500, 30, Justification::centredLeft);
        }

    }

    void MasterView::resized()
    {
        auto r = getLocalBounds().reduced (24, 16);
        if (masterStrip != nullptr)
            masterStrip->setBounds (r.removeFromRight (ChannelStrip::width));
        r.removeFromRight (20);

        auto chain = r.removeFromLeft (jlimit (340, 560, r.getWidth() * 2 / 5));
        r.removeFromLeft (20);
        if (meters != nullptr)
            meters->setBounds (r);

        auto title = chain.removeFromTop (28);
        latencyLabel.setBounds (title.removeFromRight (jmin (300, title.getWidth() / 2 + 60)));
        chainTitle.setBounds (title);
        chain.removeFromTop (8);

        for (auto* row : chainRows)
        {
            row->setBounds (chain.removeFromTop (60));
            chain.removeFromTop (6);
        }

        chain.removeFromTop (chainRows.isEmpty() ? 60 : 8);
        auto buttons = chain.removeFromTop (34);
        addButton.setBounds (buttons.removeFromLeft (jmin (200, buttons.getWidth() / 2 - 4)));
        buttons.removeFromLeft (8);
        godParticleButton.setBounds (buttons.removeFromLeft (jmin (190, buttons.getWidth())));
    }
}
