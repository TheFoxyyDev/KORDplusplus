#include "../Kord/KordPlugin.h"
#include "../Kord/PresetLibrary.h"
#include "ChannelStrip.h"
#include "Shared/PluginNaming.h"
#include "FLPresetImport.h"

namespace mixchive
{
    using namespace juce;

    //==========================================================================
    namespace
    {
        // Plugin picker: favourites and recently used first, then everything; type to search.
        // Click the star on a row to (un)favourite it.
        class PluginPicker : public Component, private ListBoxModel
        {
        public:
            PluginPicker (PluginCatalog& c, PluginPickerFilter f, std::function<void (const PluginDescription&)> chosen)
                : catalog (c), pickerFilter (f), onChosen (std::move (chosen))
            {
                search.setTextToShowWhenEmpty (f == PluginPickerFilter::instrumentsOnly ? "Search instruments or synths" : "Search plugins or vendors", theme::dim);
                search.onTextChange = [this] { filter(); };
                search.onReturnKey = [this] { choose (firstSelectable (list.getSelectedRow())); };
                search.onEscapeKey = [this] { if (auto* b = findParentComponentOfClass<CallOutBox>()) b->dismiss(); };
                addAndMakeVisible (search);
                list.setModel (this);
                list.setRowHeight (24);
                addAndMakeVisible (list);
                all = f == PluginPickerFilter::instrumentsOnly ? catalog.getInstruments()
                    : catalog.getPreferredPlugins (f == PluginPickerFilter::effectsOnly);
                filter();
                setSize (460, 520);
            }

            void visibilityChanged() override { if (isShowing()) search.grabKeyboardFocus(); }

            bool keyPressed (const KeyPress& k) override
            {
                if (k == KeyPress::downKey) { list.selectRow (firstSelectable (list.getSelectedRow() + 1)); return true; }
                if (k == KeyPress::upKey)
                {
                    auto r = list.getSelectedRow() - 1;
                    while (r > 0 && rows[(size_t) r].header) --r;
                    list.selectRow (jmax (0, r));
                    return true;
                }
                return false;
            }

            void resized() override
            {
                auto r = getLocalBounds().reduced (8);
                search.setBounds (r.removeFromTop (28));
                r.removeFromTop (6);
                list.setBounds (r);
            }

        private:
            struct Row { bool header = false; String title; PluginDescription desc; };

            int firstSelectable (int from) const
            {
                for (int i = jmax (0, from); i < (int) rows.size(); ++i)
                    if (! rows[(size_t) i].header) return i;
                return from;
            }

            void filter()
            {
                rows.clear();
                auto q = search.getText().trim();
                auto matches = [&q] (const PluginDescription& d)
                {
                    return q.isEmpty() || d.name.containsIgnoreCase (q) || naming::displayVendor (d).containsIgnoreCase (q);
                };
                auto usable = [this] (const PluginDescription& d) { return ! catalog.isBlocked (d.createIdentifierString()); };

                auto addSection = [this] (const String& title, const Array<PluginDescription>& items)
                {
                    if (items.isEmpty()) return;
                    rows.push_back ({ true, title, {} });
                    for (auto& d : items) rows.push_back ({ false, {}, d });
                };

                Array<PluginDescription> favs, recent, instruments, rest;
                for (auto& uid : catalog.getFavourites())
                    for (auto& d : all) if (d.createIdentifierString() == uid && matches (d) && usable (d)) favs.add (d);
                if (q.isEmpty())
                    for (auto& uid : catalog.getRecents())
                        for (auto& d : all) if (d.createIdentifierString() == uid && usable (d)) recent.add (d);
                for (auto& d : all)
                {
                    if (! matches (d) || ! usable (d)) continue;
                    if (q.isEmpty() && catalog.isFavourite (d.createIdentifierString())) continue;
                    if (pickerFilter == PluginPickerFilter::all && d.isInstrument)
                        instruments.add (d);
                    else
                        rest.add (d);
                }

                addSection (String (CharPointer_UTF8 ("\xe2\x98\x85  FAVOURITES")), favs);
                addSection ("RECENT", recent);
                addSection ("INSTRUMENTS", instruments);
                addSection (q.isNotEmpty() ? "RESULTS"
                            : (pickerFilter == PluginPickerFilter::instrumentsOnly ? "ALL INSTRUMENTS" : "ALL PLUGINS"), rest);

                list.updateContent();
                list.selectRow (firstSelectable (0));
                list.repaint();
            }

            void choose (int row)
            {
                if (! isPositiveAndBelow (row, (int) rows.size()) || rows[(size_t) row].header)
                    return;

                auto d = rows[(size_t) row].desc;
                auto cb = onChosen;
                if (auto* box = findParentComponentOfClass<CallOutBox>())
                    box->dismiss();
                MessageManager::callAsync ([cb, d] { cb (d); });
            }

            int getNumRows() override { return (int) rows.size(); }

            void paintListBoxItem (int row, Graphics& g, int w, int h, bool selected) override
            {
                if (! isPositiveAndBelow (row, (int) rows.size()))
                    return;

                auto& r = rows[(size_t) row];
                if (r.header)
                {
                    g.setColour (theme::dim);
                    g.setFont (theme::ui (10.5f, true));
                    g.drawText (r.title, 8, 0, w - 16, h, Justification::bottomLeft);
                    return;
                }

                if (selected)
                    g.fillAll (theme::accent.withAlpha (0.25f));

                auto fav = catalog.isFavourite (r.desc.createIdentifierString());
                g.setColour (fav ? theme::warn : theme::dim.withAlpha (0.5f));
                g.setFont (theme::ui (14.0f));
                g.drawText (String (CharPointer_UTF8 (fav ? "\xe2\x98\x85" : "\xe2\x98\x86")), w - 26, 0, 22, h, Justification::centred);

                g.setColour (theme::text);
                g.drawText (r.desc.name, 8, 0, w - 190, h, Justification::centredLeft, true);
                g.setColour (theme::dim);
                g.setFont (theme::ui (12.0f));
                g.drawText (naming::displayVendor (r.desc) + "  " + naming::formatLabel (r.desc.pluginFormatName),
                            w - 185, 0, 155, h, Justification::centredRight, true);
            }

            void listBoxItemClicked (int row, const MouseEvent& e) override
            {
                if (isPositiveAndBelow (row, (int) rows.size()) && ! rows[(size_t) row].header && e.x > list.getWidth() - 34)
                {
                    catalog.toggleFavourite (rows[(size_t) row].desc.createIdentifierString());
                    filter();
                }
            }

            void listBoxItemDoubleClicked (int row, const MouseEvent& e) override
            {
                if (e.x <= list.getWidth() - 34)
                    choose (row);
            }

            void returnKeyPressed (int row) override { choose (row); }

            PluginCatalog& catalog;
            PluginPickerFilter pickerFilter;
            std::function<void (const PluginDescription&)> onChosen;
            TextEditor search;
            ListBox list;
            Array<PluginDescription> all;
            std::vector<Row> rows;
        };
    }

    void showPluginPicker (AppContext& ctx, Component& anchor, std::function<void (const PluginDescription&)> chosen,
                           PluginPickerFilter filter)
    {
        if (ctx.catalog.getAllPlugins().isEmpty())
        {
            ctx.showMessage ("No plugins scanned yet. Open the Plugins tab and press \"Scan new & changed\".");
            return;
        }

        CallOutBox::launchAsynchronously (std::make_unique<PluginPicker> (ctx.catalog, filter, std::move (chosen)),
                                          anchor.getScreenBounds(), nullptr);
    }

    //==========================================================================
    LevelMeter::LevelMeter (ReferenceCountedObjectPtr<te::LevelMeterPlugin> p) : meterPlugin (std::move (p))
    {
        if (meterPlugin != nullptr)
        {
            measurer = &meterPlugin->measurer;
            measurer->addClient (client);
        }
        setOpaque (true);   // so a meter frame doesn't redraw the whole channel strip behind it
        startTimerHz (30);
    }

    LevelMeter::LevelMeter (te::Engine& e, std::function<te::LevelMeasurer*()> r) : engine (&e), resolve (std::move (r))
    {
        measurer = resolve();
        if (measurer != nullptr) measurer->addClient (client);
        setOpaque (true);
        startTimerHz (30);
    }

    // True when this measurer still belongs to one of the engine's input devices.
    bool LevelMeter::isLiveInput (te::LevelMeasurer* m) const
    {
        if (m == nullptr || engine == nullptr) return false;
        auto& dm = engine->getDeviceManager();
        for (int i = 0; i < dm.getNumInputDevices(); ++i)
            if (auto* d = dm.getInputDevice (i); d != nullptr && &d->levelMeasurer == m)
                return true;
        return false;
    }

    LevelMeter::~LevelMeter()
    {
        stopTimer();
        if (measurer == nullptr) return;
        if (resolve == nullptr || isLiveInput (measurer))   // an input that went away took our client with it
            measurer->removeClient (client);
    }

    void LevelMeter::timerCallback()
    {
        // Input meters: follow the input when the device was reopened or rescanned.
        if (resolve != nullptr)
        {
            auto* now = resolve();
            if (now != measurer)
            {
                if (isLiveInput (measurer)) measurer->removeClient (client);
                measurer = now;
                if (measurer != nullptr) measurer->addClient (client);
            }
        }
        bool changed = false;
        auto wasClipped = clipped;

        for (int ch = 0; ch < 2; ++ch)
        {
            auto db = client.getAndClearAudioLevel (ch).dB;
            auto falling = levelDb[ch] - 1.2f;        // ~36 dB/s fall
            auto next = jmax (db, falling, -100.0f);

            if (db >= peakHoldDb[ch]) { peakHoldDb[ch] = db; holdFrames[ch] = 45; }
            else if (--holdFrames[ch] <= 0) peakHoldDb[ch] = jmax (-100.0f, peakHoldDb[ch] - 1.5f);

            if (db > -0.1f)
                clipped = true;

            changed |= std::abs (next - levelDb[ch]) > 0.05f;
            changed |= peakHoldDb[ch] > -99.0f && holdFrames[ch] <= 0;   // the hold line falling
            levelDb[ch] = next;
        }

        // Only redraw when something visible moved (a lit clip LED used to redraw 30x a second forever).
        if (changed || clipped != wasClipped)
            repaint();
    }

    void LevelMeter::paint (Graphics& g)
    {
        g.fillAll (theme::panel);
        auto r = getLocalBounds().toFloat();
        auto clipLed = r.removeFromTop (5.0f);
        g.setColour (clipped ? theme::bad : theme::raised);
        g.fillRect (clipLed.reduced (0.0f, 0.5f));
        r.removeFromTop (2.0f);

        auto toY = [&] (float db)
        {
            // 0 dB near the top, -60 dB at the bottom, slightly expanded at the top.
            auto norm = jlimit (0.0f, 1.0f, (db + 60.0f) / 66.0f);
            return r.getBottom() - std::pow (norm, 1.6f) * r.getHeight();
        };

        auto colW = (r.getWidth() - 1.0f) / 2.0f;
        for (int ch = 0; ch < 2; ++ch)
        {
            auto col = Rectangle<float> (r.getX() + ch * (colW + 1.0f), r.getY(), colW, r.getHeight());
            g.setColour (theme::bg);
            g.fillRect (col);

            auto top = toY (levelDb[ch]);
            auto fill = col.withTop (top);
            auto zeroY = toY (0.0f), warnY = toY (-6.0f);

            g.setColour (theme::good);
            g.fillRect (fill.withTop (jmax (top, warnY)));
            if (top < warnY) { g.setColour (theme::warn); g.fillRect (fill.withTop (jmax (top, zeroY)).withBottom (warnY)); }
            if (top < zeroY) { g.setColour (theme::bad);  g.fillRect (fill.withBottom (zeroY)); }

            g.setColour (theme::text.withAlpha (0.8f));
            g.fillRect (col.getX(), toY (peakHoldDb[ch]), colW, 1.5f);
        }
    }

    //==========================================================================
    InsertSlot::InsertSlot (AppContext& c, te::Track* t, te::Plugin::Ptr p, int i, char l)
        : ctx (c), track (t), plugin (std::move (p)), index (i), letter (l)
    {
        if (plugin != nullptr)
        {
            auto smp = ctx.session.latencySamples (*plugin);
            String tip = plugin->getName() + "\nLatency: " + String (smp) + " samples ("
                         + String (1000.0 * smp / ctx.session.sampleRate(), 2) + " ms)\n"
                         "Click: open    Click the dot: bypass    Right-click: more";
            if (auto* ext = dynamic_cast<te::ExternalPlugin*> (plugin.get()))
                if (ext->getAudioPluginInstance() == nullptr)
                    tip = plugin->getName() + " didn't load. " + ext->getLoadError();
            setTooltip (tip);
        }
        else
        {
            setTooltip ("Insert " + String::charToString ((juce_wchar) letter) + ": click to add a plugin");
        }

        if (plugin != nullptr)
            startTimerHz (6);   // clip LED
    }

    void InsertSlot::timerCallback()
    {
        auto clipping = plugin != nullptr && ctx.session.isClipping (*plugin);
        if (clipping != shownClipping)
        {
            shownClipping = clipping;
            repaint();
        }
    }

    bool InsertSlot::loaded() const
    {
        if (auto* ext = dynamic_cast<te::ExternalPlugin*> (plugin.get()))
            return ext->getAudioPluginInstance() != nullptr;
        return plugin != nullptr;
    }

    void InsertSlot::paint (Graphics& g)
    {
        if (dropHover)
        {
            // Where a dropped plugin lands: a line above a plugin (it goes before it), or the whole empty slot.
            ScopedValueSetter<bool> once (dropHover, false);
            paint (g);
            g.setColour (theme::accent);
            if (plugin != nullptr)  g.fillRect (0, 0, getWidth(), 2);
            else                    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 2.0f, 1.5f);
            return;
        }

        auto r = getLocalBounds().toFloat().reduced (0.5f, 0.5f);
        auto over = isMouseOver();

        if (plugin == nullptr)
        {
            g.setColour (over ? theme::raised.brighter (0.05f) : theme::bg.interpolatedWith (theme::panel, 0.5f));
            g.fillRoundedRectangle (r, 2.0f);
            g.setColour (theme::line.withAlpha (0.8f));
            g.drawRoundedRectangle (r, 2.0f, 1.0f);
            g.setColour (theme::dim.withAlpha (over ? 1.0f : 0.5f));
            g.setFont (theme::mono (9.5f));
            g.drawText (over ? "+" : String::charToString ((juce_wchar) letter), r.reduced (4.0f, 0.0f),
                        over ? Justification::centred : Justification::centredLeft);
            return;
        }

        auto enabled = plugin->isEnabled();
        auto ok = loaded();

        g.setColour (ok ? (enabled ? theme::raised.brighter (over ? 0.12f : 0.06f) : theme::raised.withAlpha (0.6f))
                        : theme::bad.withAlpha (0.18f));
        g.fillRoundedRectangle (r, 2.0f);
        g.setColour (ok ? theme::line.brighter (0.15f) : theme::bad);
        g.drawRoundedRectangle (r, 2.0f, 1.0f);

        // x on the right: one click removes the plugin (shown while the mouse is over the slot).
        removeArea = r.removeFromRight (14.0f);
        if (over)
        {
            auto overX = removeArea.contains (getMouseXYRelative().toFloat());
            auto box = removeArea.withSizeKeepingCentre (9.0f, 9.0f);
            g.setColour (overX ? theme::bad : theme::dim);
            g.drawLine (box.getX(), box.getY(), box.getRight(), box.getBottom(), overX ? 1.8f : 1.3f);
            g.drawLine (box.getX(), box.getBottom(), box.getRight(), box.getY(), overX ? 1.8f : 1.3f);
        }

        auto dot = r.removeFromLeft (14.0f).withSizeKeepingCentre (6.0f, 6.0f);
        g.setColour (! ok ? theme::bad : (enabled ? theme::good : theme::dim.withAlpha (0.4f)));
        g.fillEllipse (dot);

        auto smp = ctx.session.latencySamples (*plugin);
        if (smp > 0 && r.getWidth() > 90.0f)
        {
            g.setColour (theme::warn);
            g.setFont (theme::mono (9.0f));
            g.drawText (String (smp), r.removeFromRight (26.0f).withTrimmedRight (3.0f), Justification::centredRight);
        }

        if (plugin->isSynth() && r.getWidth() > 74.0f)
        {
            g.setColour (theme::accent);
            g.setFont (theme::ui (8.5f, true));
            g.drawText ("SYNTH", r.removeFromRight (32.0f), Justification::centred);
        }

        if (plugin->getSidechainSourceID().isValid())
        {
            g.setColour (theme::accent);
            g.setFont (theme::ui (8.5f, true));
            g.drawText ("SC", r.removeFromRight (16.0f), Justification::centred);
        }

        // Clip LED (input or output of this insert reached 0 dBFS; click it to reset)
        ledArea = r.removeFromRight (8.0f);
        auto led = ledArea.withSizeKeepingCentre (5.0f, 5.0f);
        g.setColour (ctx.session.isClipping (*plugin) ? theme::bad : theme::line);
        g.fillEllipse (led);

        auto inTrim = ctx.session.getTrimDb (*plugin, true), outTrim = ctx.session.getTrimDb (*plugin, false);
        if ((std::abs (inTrim) > 0.05f || std::abs (outTrim) > 0.05f) && r.getWidth() > 70.0f)
        {
            g.setColour (theme::dim);
            g.setFont (theme::mono (8.5f));
            g.drawText ("T", r.removeFromRight (10.0f), Justification::centred);
        }

        g.setColour (enabled ? theme::text : theme::dim);
        g.setFont (theme::ui (11.5f, enabled));
        g.drawText (plugin->getName(), r.withTrimmedRight (2.0f), Justification::centredLeft, true);
    }

    void InsertSlot::mouseUp (const MouseEvent& e)
    {
        if (! getLocalBounds().contains (e.getPosition()) || e.mouseWasDraggedSinceMouseDown())
            return;

        if (plugin == nullptr)
        {
            if (e.mods.isPopupMenu()) showEmptyMenu();
            else                      pick (-1);
            return;
        }
        if (e.mods.isPopupMenu()) { showMenu(); return; }

        if (e.x < 15)
        {
            ctx.session.beginAction (plugin->isEnabled() ? "Bypass " + plugin->getName() : "Enable " + plugin->getName());
            ctx.session.insertToggledByUser (*plugin);
            plugin->setEnabled (! plugin->isEnabled());
            ctx.session.notifyChanged();
            return;
        }

        if (removeArea.contains (e.position))
        {
            auto p = plugin;
            auto& context = ctx;
            context.showMessage ("Removed " + p->getName() + ". Cmd+Z brings it back.");
            MessageManager::callAsync ([&context, p] { context.session.removePlugin (*p); });
            return;
        }

        if (ledArea.expanded (3.0f, 0.0f).contains (e.position) && ctx.session.isClipping (*plugin))
        {
            ctx.session.resetClip (*plugin);
            repaint();
            return;
        }

        if (loaded())
            plugin->showWindowExplicitly();
        else
            ctx.showMessage (getTooltip());
    }

    //== Drag and drop =========================================================
    namespace
    {
        const char* insertDragId = "mixchiveInsert";

        // Every channel a plugin can go to: the master first, then tracks, buses and returns.
        Array<te::Track::Ptr> pluginDestinations (SessionController& s)
        {
            Array<te::Track::Ptr> all;
            all.add (nullptr);
            for (auto* t : s.getMixerTracks())
                all.add (t);
            return all;
        }

        String destinationName (te::Track* t)   { return t == nullptr ? String ("Master") : t->getName(); }
    }

    void InsertSlot::mouseDrag (const MouseEvent& e)
    {
        if (plugin == nullptr || e.mods.isPopupMenu() || e.getDistanceFromDragStart() < 6)
            return;

        if (auto* container = DragAndDropContainer::findParentDragContainerFor (this))
        {
            if (! container->isDragAndDropActive())
            {
                container->startDragging (insertDragId, this, ScaledImage (createComponentSnapshot (getLocalBounds(), true, 2.0f), 2.0f));
                ctx.showMessage ("Drop " + plugin->getName() + " on a slot to move it there (before that plugin). Hold Option to duplicate.");
            }
        }
    }

    bool InsertSlot::isInterestedInDragSource (const SourceDetails& d)
    {
        return d.description == insertDragId && dynamic_cast<InsertSlot*> (d.sourceComponent.get()) != nullptr;
    }

    void InsertSlot::itemDragEnter (const SourceDetails&)   { dropHover = true;  repaint(); }
    void InsertSlot::itemDragExit (const SourceDetails&)    { dropHover = false; repaint(); }

    void InsertSlot::itemDropped (const SourceDetails& d)
    {
        dropHover = false;
        repaint();

        auto* from = dynamic_cast<InsertSlot*> (d.sourceComponent.get());
        if (from == nullptr || from->plugin == nullptr)
            return;

        auto duplicate = ModifierKeys::getCurrentModifiersRealtime().isAltDown();
        auto source = from->plugin;
        auto dest = track;
        auto slot = dropSlot();
        auto& context = ctx;

        // The columns get rebuilt by the change, so don't touch either slot after this.
        MessageManager::callAsync ([&context, source, dest, slot, duplicate]
        {
            String error;
            auto p = context.session.movePlugin (*source, dest.get(), slot, duplicate, error);
            if (error.isNotEmpty())  context.showMessage (error);
            else if (p != nullptr)   context.showMessage ((duplicate ? "Duplicated " : "Moved ") + p->getName()
                                                          + " to " + destinationName (dest.get()) + ".");
        });
    }

    //== Copy / paste / duplicate ==============================================
    void InsertSlot::paste()
    {
        if (! ctx.session.hasPluginOnClipboard())
        {
            ctx.showMessage ("No plugin copied yet. Hover a plugin and press Cmd+C, or right-click it > Copy.");
            return;
        }
        auto& context = ctx;
        auto dest = track;
        auto slot = dropSlot();
        MessageManager::callAsync ([&context, dest, slot]
        {
            String error;
            auto p = context.session.pastePlugin (dest.get(), slot, error);
            if (error.isNotEmpty())  context.showMessage (error);
            else if (p != nullptr)   context.showMessage ("Pasted " + p->getName() + " on " + destinationName (dest.get()) + ".");
        });
    }

    void InsertSlot::duplicateHere()
    {
        if (plugin == nullptr)
            return;
        auto& context = ctx;
        auto source = plugin;
        auto dest = track;
        auto slot = index + 1;
        MessageManager::callAsync ([&context, source, dest, slot]
        {
            String error;
            context.session.movePlugin (*source, dest.get(), slot, true, error);
            context.showMessage (error.isNotEmpty() ? error : "Duplicated " + source->getName() + ".");
        });
    }

    bool InsertSlot::handleKeyForHoveredSlot (const KeyPress& k)
    {
        auto* under = Desktop::getInstance().getMainMouseSource().getComponentUnderMouse();
        auto* slot = dynamic_cast<InsertSlot*> (under);
        if (slot == nullptr && under != nullptr)
            slot = under->findParentComponentOfClass<InsertSlot>();
        if (slot == nullptr)
            return false;

        // Delete / Backspace: remove the plugin under the mouse.
        if ((k.isKeyCode (KeyPress::deleteKey) || k.isKeyCode (KeyPress::backspaceKey)) && slot->plugin != nullptr
             && ! k.getModifiers().isAnyModifierKeyDown())
        {
            auto p = slot->plugin;
            auto& context = slot->ctx;
            context.showMessage ("Removed " + p->getName() + ". Cmd+Z brings it back.");
            MessageManager::callAsync ([&context, p] { context.session.removePlugin (*p); });
            return true;
        }

        if (! k.getModifiers().isCommandDown() || k.getModifiers().isShiftDown() || k.getModifiers().isAltDown())
            return false;

        auto key = CharacterFunctions::toLowerCase ((juce_wchar) k.getKeyCode());
        if (key == 'c' && slot->plugin != nullptr)
        {
            slot->ctx.session.copyPluginToClipboard (*slot->plugin);
            slot->ctx.showMessage ("Copied " + slot->plugin->getName() + " with its settings. Hover a slot and press Cmd+V to paste.");
            return true;
        }
        if (key == 'v') { slot->paste(); return true; }
        if (key == 'd' && slot->plugin != nullptr) { slot->duplicateHere(); return true; }
        return false;
    }

    void InsertSlot::showEmptyMenu()
    {
        PopupMenu m;
        m.addItem (1, "Add plugin...");
        auto& s = ctx.session;
        m.addItem (2, s.hasPluginOnClipboard() ? "Paste " + s.pluginClipboardName() + "  (Cmd+V)" : String ("Paste plugin (nothing copied)"),
                   s.hasPluginOnClipboard());
        auto count = s.getInsertsFor (track.get()).size();
        m.addItem (3, "Remove all plugins on this channel" + (count > 0 ? " (" + String (count) + ")" : String()), count > 0);
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (this), [safe = SafePointer<InsertSlot> (this)] (int r)
        {
            if (safe == nullptr) return;
            if (r == 1) safe->pick (-1);
            if (r == 2) safe->paste();
            if (r == 3) safe->removeAll();
        });
    }

    void InsertSlot::removeAll()
    {
        auto& context = ctx;
        auto t = track;
        MessageManager::callAsync ([&context, t]
        {
            auto n = context.session.removeAllInserts (t.get());
            context.showMessage ("Removed " + String (n) + " plugin" + (n == 1 ? "" : "s") + ". Cmd+Z brings them back.");
        });
    }

    void InsertSlot::pick (int insertIndex)
    {
        auto& context = ctx;
        auto t = track;
        auto replace = plugin;

        const bool allowInstruments = track != nullptr
            && dynamic_cast<te::AudioTrack*> (track.get()) != nullptr
            && ! ctx.session.isReturn (*track);
        const auto pickerFilter = (replace != nullptr && replace->isSynth())
            ? PluginPickerFilter::instrumentsOnly
            : (allowInstruments ? PluginPickerFilter::all : PluginPickerFilter::effectsOnly);

        showPluginPicker (ctx, *this, [&context, t, insertIndex, replace] (const PluginDescription& d)
        {
            if (replace != nullptr)
                context.session.removePlugin (*replace);

            String error;
            auto p = context.session.addPluginTo (d, t.get(), insertIndex, error);
            if (error.isNotEmpty())   context.showMessage (error);
            else if (p != nullptr)    p->showWindowExplicitly();
        }, pickerFilter);
    }

    void InsertSlot::showMenu()
    {
        PopupMenu m;
        m.addSectionHeader (plugin->getName());
        m.addItem (1, "Open", loaded());
        m.addItem (2, plugin->isEnabled() ? "Bypass" : "Enable");
        m.addItem (3, "Replace...");
        m.addItem (5, "Input / output trim...  (in " + String (ctx.session.getTrimDb (*plugin, true), 1) + " dB, out "
                        + String (ctx.session.getTrimDb (*plugin, false), 1) + " dB)");
        m.addItem (7, "Reset clip indicator", ctx.session.isClipping (*plugin));
        m.addItem (13, "Keep on in Tracking Mode", true, ctx.session.keepsOnInTracking (*plugin));

        auto sources = plugin->getSidechainSourceNames (true);
        auto current = plugin->getSidechainSourceName();
        if (plugin->canSidechain() && sources.size() > 0)
        {
            PopupMenu sc;
            for (int i = 0; i < sources.size(); ++i)
                sc.addItem (100 + i, sources[i], true, sources[i] == current || (i == 0 && current.isEmpty()));
            m.addSubMenu ("Sidechain input", sc);
        }
        else
        {
            m.addItem (6, "Sidechain input (this plugin has none)", false);
        }

        m.addSeparator();
        m.addItem (10, "Copy (with settings)  Cmd+C");
        m.addItem (11, ctx.session.hasPluginOnClipboard() ? "Paste " + ctx.session.pluginClipboardName() + " above  Cmd+V"
                                                          : String ("Paste (nothing copied)"),
                   ctx.session.hasPluginOnClipboard());
        m.addItem (12, "Duplicate  Cmd+D");

        auto destinations = pluginDestinations (ctx.session);
        PopupMenu moveTo, copyTo;
        for (int d = 0; d < destinations.size(); ++d)
        {
            auto here = destinations[d].get() == track.get();
            moveTo.addItem (1000 + d, destinationName (destinations[d].get()), ! here);
            copyTo.addItem (2000 + d, destinationName (destinations[d].get()) + (here ? "  (this channel)" : ""));
        }
        m.addSubMenu ("Move to", moveTo);
        m.addSubMenu ("Duplicate to", copyTo);

        m.addSeparator();
        m.addItem (4, "Remove  (Delete, or the x on the slot)");
        m.addItem (8, "Remove all plugins on this channel (" + String (ctx.session.getInsertsFor (track.get()).size()) + ")");

        m.showMenuAsync (PopupMenu::Options().withTargetComponent (this),
                         [safe = SafePointer<InsertSlot> (this), &context = ctx, p = plugin, i = index, sources, destinations] (int r)
        {
            if (r == 10) { context.session.copyPluginToClipboard (*p); context.showMessage ("Copied " + p->getName() + " with its settings."); }
            if (r == 11 && safe != nullptr) safe->paste();
            if (r == 12 && safe != nullptr) safe->duplicateHere();
            if (r >= 1000 && r < 3000 && isPositiveAndBelow (r % 1000, destinations.size()))
            {
                auto dest = destinations[r % 1000];
                auto duplicate = r >= 2000;
                MessageManager::callAsync ([&context, p, dest, duplicate]
                {
                    String error;
                    auto moved = context.session.movePlugin (*p, dest.get(), -1, duplicate, error);
                    if (error.isNotEmpty())   context.showMessage (error);
                    else if (moved != nullptr) context.showMessage ((duplicate ? "Duplicated " : "Moved ") + moved->getName()
                                                                     + " to " + destinationName (dest.get()) + ".");
                });
            }
            if (r == 1) p->showWindowExplicitly();
            if (r == 2) { context.session.beginAction(); context.session.insertToggledByUser (*p); p->setEnabled (! p->isEnabled()); context.session.notifyChanged(); }
            if (r == 3 && safe != nullptr) safe->pick (i);
            if (r == 4) MessageManager::callAsync ([&context, p] { context.session.removePlugin (*p); });
            if (r == 8 && safe != nullptr) safe->removeAll();
            if (r >= 100 && r - 100 < sources.size())
            {
                context.session.beginAction();
                p->setSidechainSourceByName (sources[r - 100]);
                // KRD compressors: listen to the sidechain as soon as one is picked, and back when it's removed.
                if (auto* ext = dynamic_cast<te::ExternalPlugin*> (p.get()))
                    if (auto* kp = dynamic_cast<kord::KordProcessor*> (ext->getAudioPluginInstance()))
                        if (auto* key = kp->param ("key"))
                            key->setValueNotifyingHost (p->getSidechainSourceID().isValid() ? 1.0f : 0.0f);
                context.session.notifyChanged();
                context.showMessage ("Sidechain for " + p->getName() + ": " + sources[r - 100]);
            }
            if (r == 7) { context.session.resetClip (*p); if (safe != nullptr) safe->repaint(); }
            if (r == 13)
            {
                auto keep = ! context.session.keepsOnInTracking (*p);
                context.session.setKeepOnInTracking (*p, keep);
                context.showMessage (p->getName() + (keep ? " stays on in Tracking Mode." : " is bypassed in Tracking Mode (its level is made up)."));
            }
            if (r == 5 && safe != nullptr)
            {
                // Two sliders: input trim (before the plugin) and output trim (after it).
                struct TrimPanel : public Component
                {
                    TrimPanel (AppContext& c, te::Plugin::Ptr pl) : ctx (c), plugin (std::move (pl))
                    {
                        for (auto input : { true, false })
                        {
                            auto& s = input ? in : out;
                            auto& l = input ? inLabel : outLabel;
                            l.setText (input ? "Input trim" : "Output trim", dontSendNotification);
                            l.setFont (theme::ui (12.0f));
                            s.setSliderStyle (Slider::LinearHorizontal);
                            s.setTextBoxStyle (Slider::TextBoxRight, false, 64, 20);
                            theme::dragOnly (s);
                            s.setRange (-24.0, 24.0, 0.1);
                            s.setTextValueSuffix (" dB");
                            s.setDoubleClickReturnValue (true, 0.0);
                            s.setValue (ctx.session.getTrimDb (*plugin, input), dontSendNotification);
                            s.onDragStart = [this] { ctx.session.beginAction ("Trim " + plugin->getName()); };
                            s.onValueChange = [this, input, &s] { ctx.session.setTrimDb (*plugin, input, (float) s.getValue()); };
                            addAndMakeVisible (l);
                            addAndMakeVisible (s);
                        }
                        setSize (300, 70);
                    }
                    void resized() override
                    {
                        auto r = getLocalBounds().reduced (6);
                        auto a = r.removeFromTop (28), b = r.removeFromTop (28);
                        inLabel.setBounds (a.removeFromLeft (80));  in.setBounds (a);
                        outLabel.setBounds (b.removeFromLeft (80)); out.setBounds (b);
                    }
                    AppContext& ctx;
                    te::Plugin::Ptr plugin;
                    Slider in, out;
                    Label inLabel, outLabel;
                };

                CallOutBox::launchAsynchronously (std::make_unique<TrimPanel> (context, p), safe->getScreenBounds(), nullptr);
            }
        });
    }

    //==========================================================================
    InsertColumn::InsertColumn (AppContext& ctx, te::Track* t, int maxSlots)
    {
        auto inserts = ctx.session.getInsertsFor (t);
        for (int i = 0; i < jmax (maxSlots, inserts.size() + 1); ++i)
        {
            auto p = i < inserts.size() ? inserts[i] : nullptr;
            addAndMakeVisible (slots.add (new InsertSlot (ctx, t, p, i, (char) ('A' + i))));
        }
    }

    void InsertColumn::resized()
    {
        auto r = getLocalBounds();
        for (auto* s : slots)
        {
            auto fits = r.getHeight() >= slotHeight;
            s->setVisible (fits);
            if (fits)
            {
                s->setBounds (r.removeFromTop (slotHeight - 1));
                r.removeFromTop (1);
            }
        }
    }

    //==========================================================================
    SendSlot::SendSlot (AppContext& c, te::Track* t, te::AuxSendPlugin* s, char l, te::AuxSendPlugin* a)
        : ctx (c), track (t), send (s), letter (l), above (a)
    {
        fedByAbove = s != nullptr && a != nullptr && ctx.session.returnFeeds (a->getBusNumber(), s->getBusNumber());
        setTooltip (send != nullptr ? "Send to " + ctx.session.busName (s->getBusNumber())
                                      + (fedByAbove ? ". " + ctx.session.busName (a->getBusNumber()) + " plays into it too" : String())
                                      + ". Drag left/right for level, up/down to change the order, double-click for 0 dB, right-click for more."
                                    : "Send " + String::charToString ((juce_wchar) letter) + ": click to send to a return");
    }

    void SendSlot::paint (Graphics& g)
    {
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        auto over = isMouseOver();
        auto* s = dynamic_cast<te::AuxSendPlugin*> (send.get());

        if (s == nullptr)
        {
            g.setColour (over ? theme::raised.brighter (0.05f) : theme::bg.interpolatedWith (theme::panel, 0.5f));
            g.fillRoundedRectangle (r, 2.0f);
            g.setColour (theme::line.withAlpha (0.8f));
            g.drawRoundedRectangle (r, 2.0f, 1.0f);
            g.setColour (theme::dim.withAlpha (over ? 1.0f : 0.5f));
            g.setFont (theme::mono (9.5f));
            g.drawText (over ? "+ send" : String::charToString ((juce_wchar) letter), r.reduced (4.0f, 0.0f),
                        over ? Justification::centred : Justification::centredLeft);
            return;
        }

        // Level as a filled bar behind the name (fader-position scale)
        auto pos = te::decibelsToVolumeFaderPosition (s->getGainDb());
        g.setColour (theme::raised);
        g.fillRoundedRectangle (r, 2.0f);
        g.setColour (theme::accent.withAlpha (s->isEnabled() ? 0.35f : 0.12f));
        g.fillRoundedRectangle (r.withWidth (r.getWidth() * jlimit (0.0f, 1.0f, pos)), 2.0f);
        g.setColour (dropHere ? theme::accent : theme::line.brighter (0.15f));
        g.drawRoundedRectangle (r, 2.0f, dropHere ? 2.0f : 1.0f);

        auto inner = r.reduced (4.0f, 0.0f);
        if (fedByAbove)   // an arrow down from the effect above: that one plays into this one
        {
            auto a = inner.removeFromLeft (11.0f);
            Path p;
            p.startNewSubPath (a.getX() + 1.0f, a.getY());
            p.lineTo (a.getX() + 1.0f, a.getCentreY());
            p.lineTo (a.getX() + 7.5f, a.getCentreY());
            p.startNewSubPath (a.getX() + 4.8f, a.getCentreY() - 2.7f);
            p.lineTo (a.getX() + 7.5f, a.getCentreY());
            p.lineTo (a.getX() + 4.8f, a.getCentreY() + 2.7f);
            g.setColour (theme::accent.brighter (0.2f));
            g.strokePath (p, PathStrokeType (1.4f));
        }
        g.setColour (theme::text);
        g.setFont (theme::mono (9.0f));
        auto db = s->getGainDb();
        g.drawText (db <= -60.0f ? String ("-inf") : String (db, 1), inner.removeFromRight (30.0f), Justification::centredRight);
        g.setFont (theme::ui (11.0f, true));
        g.drawText (ctx.session.busName (s->getBusNumber()), inner, Justification::centredLeft, true);
    }

    void SendSlot::mouseDown (const MouseEvent& e)
    {
        dragged = reordering = false;
        if (auto* s = dynamic_cast<te::AuxSendPlugin*> (send.get()))
        {
            if (! e.mods.isPopupMenu())
            {
                ctx.session.beginAction();
                dragStartDb = s->getGainDb();
            }
        }
    }

    void SendSlot::mouseDrag (const MouseEvent& e)
    {
        if (auto* s = dynamic_cast<te::AuxSendPlugin*> (send.get()))
        {
            if (e.mods.isPopupMenu())
                return;
            auto dx = std::abs (e.getDistanceFromDragStartX()), dy = std::abs (e.getDistanceFromDragStartY());
            auto* column = findParentComponentOfClass<SendColumn>();
            if (! dragged && ! reordering && column != nullptr && dy > 7 && dy > dx)
            {
                reordering = true;
                setMouseCursor (MouseCursor::DraggingHandCursor);
                ctx.showMessage ("Drop " + ctx.session.busName (s->getBusNumber()) + " on another send to swap which effect comes first.");
            }
            if (reordering)
            {
                auto* over = column->slotAt (e.getEventRelativeTo (column).getPosition());
                column->showDrop (over == this ? nullptr : over);
                return;
            }
            if (! dragged && dx < 3)
                return;
            dragged = true;
            auto startPos = te::decibelsToVolumeFaderPosition (dragStartDb);
            auto scale = e.mods.isShiftDown() ? 0.15f : 1.0f;
            auto newPos = jlimit (0.0f, 1.0f, startPos + scale * (float) e.getDistanceFromDragStartX() / (float) jmax (40, getWidth()));
            s->setGainDb (te::volumeFaderPositionToDB (newPos));
            repaint();
        }
    }

    void SendSlot::mouseDoubleClick (const MouseEvent&)
    {
        if (auto* s = dynamic_cast<te::AuxSendPlugin*> (send.get()))
        {
            ctx.session.beginAction();
            s->setGainDb (0.0f);
            repaint();
        }
    }

    // `first` comes before `second`, and plays into it.
    static void orderSends (AppContext& ctx, te::Track::Ptr track, te::Plugin::Ptr first, te::Plugin::Ptr second)
    {
        MessageManager::callAsync ([&ctx, track, first, second]
        {
            auto* a = dynamic_cast<te::AuxSendPlugin*> (first.get());
            auto* b = dynamic_cast<te::AuxSendPlugin*> (second.get());
            if (a == nullptr || b == nullptr || track == nullptr) return;
            auto na = ctx.session.busName (a->getBusNumber()), nb = ctx.session.busName (b->getBusNumber());
            ctx.session.putSendBefore (*track, *a, *b);
            ctx.showMessage (na + " comes first now and plays into " + nb + ", for every track that uses them. How much: the send on "
                             + na + "'s own channel. Cmd+Z undoes it.");
        });
    }

    void SendSlot::mouseUp (const MouseEvent& e)
    {
        if (reordering)
        {
            reordering = false;
            setMouseCursor (MouseCursor::NormalCursor);
            auto* column = findParentComponentOfClass<SendColumn>();
            if (column == nullptr) return;
            column->showDrop (nullptr);
            auto* over = column->slotAt (e.getEventRelativeTo (column).getPosition());
            if (over == nullptr || over == this) return;
            if (over->getY() < getY()) orderSends (ctx, track, send, over->send);
            else                       orderSends (ctx, track, over->send, send);
            return;
        }
        if (dragged || ! getLocalBounds().contains (e.getPosition()))
            return;

        if (send == nullptr) { chooseReturn(); return; }
        if (! e.mods.isPopupMenu()) return;

        PopupMenu m;
        m.addItem (1, send->isEnabled() ? "Mute send" : "Unmute send");
        m.addItem (2, "Set to 0 dB");
        m.addSeparator();
        auto mine = getSend()->getBusNumber();
        auto others = ctx.session.getSends (track.get());
        others.removeIf ([mine] (te::AuxSendPlugin* o) { return o->getBusNumber() == mine; });
        Array<te::Plugin::Ptr> keep;
        for (int i = 0; i < others.size(); ++i)
        {
            auto bus = others[i]->getBusNumber();
            auto me = ctx.session.busName (mine), other = ctx.session.busName (bus);
            auto into = ctx.session.returnFeeds (mine, bus), from = ctx.session.returnFeeds (bus, mine);
            m.addItem (100 + i, me + " first, into " + other, true, into);
            m.addItem (200 + i, other + " first, into " + me, true, from);
            m.addItem (300 + i, me + " and " + other + " side by side", true, ! into && ! from);
            m.addSeparator();
            keep.add (others[i]);
        }
        m.addItem (3, "Remove send");
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (this), [&context = ctx, p = send, t = track, keep] (int r)
        {
            auto* s = dynamic_cast<te::AuxSendPlugin*> (p.get());
            if (s == nullptr || r == 0) return;
            if (r >= 100)
            {
                auto other = keep[r % 100];
                if (r < 200)      orderSends (context, t, p, other);
                else if (r < 300) orderSends (context, t, other, p);
                else if (auto* o = dynamic_cast<te::AuxSendPlugin*> (other.get()))
                    MessageManager::callAsync ([&context, a = s->getBusNumber(), b = o->getBusNumber()]
                    {
                        context.session.separateSends (a, b);
                        context.showMessage (context.session.busName (a) + " and " + context.session.busName (b) + " are side by side: neither plays into the other.");
                    });
                return;
            }
            context.session.beginAction();
            if (r == 1) p->setEnabled (! p->isEnabled());
            if (r == 2) s->setGainDb (0.0f);
            if (r == 3) { MessageManager::callAsync ([&context, p] { context.session.removePlugin (*p); }); return; }
            context.session.notifyChanged();
        });
    }

    void SendSlot::chooseReturn()
    {
        PopupMenu m;
        m.addSectionHeader ("Send to");
        auto returns = ctx.session.getReturns();
        for (int i = 0; i < returns.size(); ++i)
            if (returns[i] != track.get())
                m.addItem (10 + i, returns[i]->getName());
        m.addSeparator();
        m.addItem (1, "New return...");

        m.showMenuAsync (PopupMenu::Options().withTargetComponent (this),
                         [&context = ctx, t = track, returns] (int r)
        {
            if (r >= 10 && r - 10 < returns.size())
            {
                if (context.session.addSend (t.get(), context.session.returnBusFor (*returns[r - 10])) == nullptr)
                    context.showMessage (returns[r - 10]->getName() + " already plays into " + t->getName() + ": sending back would be a feedback loop.");
            }
            else if (r == 1)
            {
                // Pick the effect for the new return, then route this track to it.
                auto& c = context;
                auto anchor = Desktop::getInstance().getMainMouseSource().getScreenPosition().toInt();
                ignoreUnused (anchor);
                if (auto* top = TopLevelWindow::getActiveTopLevelWindow())
                    showPluginPicker (c, *top, [&c, t] (const PluginDescription& d)
                    {
                        if (auto* ret = c.session.addReturn (d.name.toUpperCase(), &d))
                            c.session.addSend (t.get(), c.session.returnBusFor (*ret));
                    });
            }
        });
    }

    SendColumn::SendColumn (AppContext& ctx, te::Track* t, int minSlots)
    {
        auto sends = ctx.session.getSends (t);
        for (int i = 0; i < jmax (minSlots, sends.size() + 1); ++i)
            addAndMakeVisible (slots.add (new SendSlot (ctx, t, i < sends.size() ? sends[i] : nullptr, (char) ('A' + i),
                                                         i > 0 && i < sends.size() ? sends[i - 1] : nullptr)));
    }

    SendSlot* SendColumn::slotAt (Point<int> p) const
    {
        for (auto* s : slots)
            if (s->isVisible() && s->getSend() != nullptr && p.y >= s->getY() && p.y <= s->getBottom()) return s;
        return nullptr;
    }

    void SendColumn::resized()
    {
        auto r = getLocalBounds();
        for (auto* s : slots)
        {
            auto fits = r.getHeight() >= InsertColumn::slotHeight;
            s->setVisible (fits);
            if (fits)
            {
                s->setBounds (r.removeFromTop (InsertColumn::slotHeight - 1));
                r.removeFromTop (1);
            }
        }
    }

    //==========================================================================
    void addChainPresetItems (PopupMenu& m, AppContext&)
    {
        PopupMenu load;
        auto files = SessionController::chainsFolder().findChildFiles (File::findFiles, false, "*.mixchain");
        files.sort();
        for (int i = 0; i < files.size() && i < 90; ++i)
            load.addItem (910 + i, files[i].getFileNameWithoutExtension());
        if (files.isEmpty())
            load.addItem (909, "No saved chains yet", false);

        PopupMenu vocal;
        auto& chains = kord::presets::vocalChains();
        for (size_t i = 0; i < chains.size(); ++i)
            vocal.addItem (1100 + (int) i, chains[i].name + "   (" + chains[i].description + ")");
        m.addSubMenu ("Vocal chain template (KRD plugins)", vocal);
        m.addItem (900, "Save chain preset...");
        m.addSubMenu ("Load chain preset", load);
        m.addItem (901, "Import FL Studio mixer preset...");
    }

    void handleChainPresetItem (int r, AppContext& ctx, te::Track* t)
    {
        ReferenceCountedObjectPtr<te::Track> track (t);

        if (r >= 1100 && r < 1100 + (int) kord::presets::vocalChains().size())
        {
            String message;
            ctx.session.applyVocalChain (t, r - 1100, message);
            ctx.showMessage (message);
            return;
        }

        if (r == 900)
        {
            auto* w = new AlertWindow ("Save chain preset", "Saves this channel's plugins (with their settings) and sends.",
                                       MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", t != nullptr ? t->getName() + " chain" : "Master chain", "Name:");
            w->addButton ("Save", 1, KeyPress (KeyPress::returnKey));
            w->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
            w->enterModalState (true, ModalCallbackFunction::create ([w, &ctx, track] (int result)
            {
                if (result == 1)
                {
                    auto name = w->getTextEditorContents ("name").trim();
                    String error;
                    if (name.isNotEmpty() && ctx.session.saveChainPreset (track.get(), name, error))
                        ctx.showMessage ("Saved chain preset \"" + name + "\".");
                    else if (error.isNotEmpty())
                        ctx.showMessage (error);
                }
            }), true);
        }
        else if (r == 901)
        {
            auto folder = flstudio::defaultPresetFolder();
            auto chooser = std::make_shared<FileChooser> ("Import an FL Studio mixer preset onto " + (t != nullptr ? t->getName() : String ("the master")),
                                                          folder.isDirectory() ? folder : File::getSpecialLocation (File::userDocumentsDirectory),
                                                          "*.fst");
            chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                                  [chooser, &ctx, track] (const FileChooser& fc)
            {
                auto file = fc.getResult();
                if (! file.existsAsFile())
                    return;

                ctx.showMessage ("Loading " + file.getFileNameWithoutExtension() + "...");
                MessageManager::callAsync ([&ctx, track, file]
                {
                    SessionController::FLImportResult result;
                    String error;
                    auto ok = ctx.session.importFLPreset (track.get(), file, result, error);
                    ctx.showMessage (ok ? "\"" + file.getFileNameWithoutExtension() + "\": " + result.summary()
                                          + " Right-click the channel > Save chain preset to keep it."
                                        : error);
                });
            });
        }
        else if (r >= 910)
        {
            auto files = SessionController::chainsFolder().findChildFiles (File::findFiles, false, "*.mixchain");
            files.sort();
            if (isPositiveAndBelow (r - 910, files.size()))
            {
                String error;
                auto ok = ctx.session.loadChainPreset (track.get(), files[r - 910], error);
                ctx.showMessage (error.isNotEmpty() ? error : (ok ? "Loaded \"" + files[r - 910].getFileNameWithoutExtension() + "\"." : String()));
            }
        }
    }

    //==========================================================================
    namespace
    {
        // BYP: every plugin on the channel off, and back on the way they were.
        struct ChainBypass : Button
        {
            ChainBypass (AppContext& c, te::Track::Ptr t) : Button ("Bypass all plugins"), ctx (c), track (std::move (t))
            {
                auto state = ctx.session.chainState (track.get());
                off = state == SessionController::ChainState::off;
                auto* at = dynamic_cast<te::AudioTrack*> (track.get());
                auto frozen = at != nullptr && ctx.session.isFrozen (*at);
                setEnabled (state != SessionController::ChainState::empty && ! frozen);
                setTooltip (frozen ? "This track is frozen: unfreeze it first"
                                   : off ? "The plugins on this channel are off. Click to bring them back."
                                         : "Bypass every plugin on this channel. Click again to bring back the ones that were on.");
                onClick = [this]
                {
                    MessageManager::callAsync ([&context = ctx, t = track]   // the strips are rebuilt by the change
                    {
                        auto name = t != nullptr ? t->getName() : String ("the master");
                        auto n = context.session.toggleChain (t.get());
                        auto nowOff = context.session.chainState (t.get()) == SessionController::ChainState::off;
                        context.showMessage (String (n) + (n == 1 ? " plugin" : " plugins") + (nowOff ? " bypassed on " : " back on: ") + name + ".");
                    });
                };
            }

            void paintButton (Graphics& g, bool over, bool down) override
            {
                auto r = getLocalBounds().toFloat().reduced (0.5f);
                auto fill = off ? theme::warn : theme::raised.brighter (over ? 0.15f : 0.04f);
                g.setColour (isEnabled() ? (down ? fill.darker (0.2f) : fill) : theme::panel);
                g.fillRoundedRectangle (r, 3.0f);
                g.setColour (off ? theme::warn.brighter (0.2f) : theme::line.brighter (0.15f));
                g.drawRoundedRectangle (r, 3.0f, 1.0f);
                g.setColour (off ? Colours::black.withAlpha (0.85f) : theme::text.withAlpha (isEnabled() ? 0.85f : 0.25f));
                g.setFont (theme::ui (9.0f, true));
                g.drawText ("BYP", r, Justification::centred);
            }

            AppContext& ctx;
            te::Track::Ptr track;
            bool off = false;
        };
    }

    ChannelStrip::ChannelStrip (AppContext& c, te::Track* t, int numSlots)
        : ctx (c), track (t)
    {
        isBus = track != nullptr && ctx.session.isBus (*track);
        volume = ctx.session.volumeFor (track.get());
        outputName = ctx.session.outputNameFor (track.get());
        latency = ctx.session.chainLatencySamples (track.get());

        inserts = std::make_unique<InsertColumn> (ctx, track.get(), numSlots);
        addAndMakeVisible (*inserts);

        if (track != nullptr)   // returns too: a delay can play into the reverb
        {
            sends = std::make_unique<SendColumn> (ctx, track.get(), numSlots >= 8 ? 4 : 2);
            addAndMakeVisible (*sends);
        }

        if (numSlots >= 8)   // the Mix tab
        {
            bypass = std::make_unique<ChainBypass> (ctx, track);
            addAndMakeVisible (*bypass);
        }

        meter = std::make_unique<LevelMeter> (ctx.session.meterFor (track.get()));
        addAndMakeVisible (*meter);

        dbLabel.setFont (theme::mono (11.0f));
        dbLabel.setJustificationType (Justification::centred);
        dbLabel.setColour (Label::textColourId, theme::text);
        dbLabel.setColour (Label::backgroundColourId, theme::bg);
        dbLabel.setEditable (false, true);
        dbLabel.setTooltip ("Double-click to type a level in dB");
        dbLabel.onTextChange = [this]
        {
            if (volume != nullptr)
                volume->setVolumeDb (jlimit (-100.0f, 6.0f, dbLabel.getText().retainCharacters ("-0123456789.").getFloatValue()));
            updateFromModel();
        };

        theme::dragOnly (pan);
        theme::dragOnly (fader);
        pan.setRange (-1.0, 1.0);
        pan.setDoubleClickReturnValue (true, 0.0);
        pan.setTooltip ("Pan (double-click to centre)");
        pan.onValueChange = [this]
        {
            if (volume != nullptr) volume->setPan ((float) pan.getValue());
            repaint();
        };

        fader.setRange (0.0, 1.0);
        fader.setDoubleClickReturnValue (true, te::decibelsToVolumeFaderPosition (0.0f));
        fader.setTooltip ("Volume (double-click for 0 dB)");
        fader.setColour (Slider::trackColourId, track != nullptr ? track->getColour() : theme::accent);
        fader.onValueChange = [this]
        {
            if (volume != nullptr)
                volume->setVolumeDb (te::volumeFaderPositionToDB ((float) fader.getValue()));
            dbLabel.setText (volume != nullptr ? String (volume->getVolumeDb(), 1) : String(), dontSendNotification);
        };

        mute.setClickingTogglesState (true);
        solo.setClickingTogglesState (true);
        mute.setColour (TextButton::buttonOnColourId, theme::warn);
        solo.setColour (TextButton::buttonOnColourId, theme::good);
        mute.onClick = [this] { if (track != nullptr) track->setMute (mute.getToggleState()); };
        solo.onClick = [this] { if (track != nullptr) track->setSolo (solo.getToggleState()); };
        mute.setVisible (track != nullptr);
        solo.setVisible (track != nullptr);

        for (auto* comp : std::initializer_list<Component*> { &dbLabel, &pan, &fader, &mute, &solo })
            addAndMakeVisible (comp);

        updateFromModel();
    }

    ChannelStrip::~ChannelStrip() = default;

    String ChannelStrip::panText() const
    {
        auto v = roundToInt (pan.getValue() * 100.0);
        if (v == 0) return "C";
        return v < 0 ? "<" + String (-v) : String (v) + ">";
    }

    void ChannelStrip::updateFromModel()
    {
        if (volume != nullptr)
        {
            fader.setValue (te::decibelsToVolumeFaderPosition (volume->getVolumeDb()), dontSendNotification);
            pan.setValue (volume->getPan(), dontSendNotification);
            dbLabel.setText (String (volume->getVolumeDb(), 1), dontSendNotification);
        }

        if (track != nullptr)
        {
            mute.setToggleState (track->isMuted (false), dontSendNotification);
            solo.setToggleState (track->isSolo (false), dontSendNotification);
        }
    }

    void ChannelStrip::showOutputMenu()
    {
        if (track == nullptr) return;
        PopupMenu m;
        m.addSectionHeader (track->getName() + " plays into");
        auto* parent = track->getParentTrack();
        m.addItem (PopupMenu::Item ("Master (no bus)").setID (1).setTicked (parent == nullptr));
        auto buses = ctx.session.getBuses();
        for (int i = 0; i < buses.size(); ++i)
            if (buses[i] != track.get())
                m.addItem (PopupMenu::Item (buses[i]->getName() + " bus").setID (10 + i).setTicked (parent == buses[i]));
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (this), [&context = ctx, t = track, buses] (int r)
        {
            if (r == 1)
                MessageManager::callAsync ([&context, t] { if (context.session.routeToMaster (*t)) context.showMessage (t->getName() + " now plays straight into the master."); });
            if (r >= 10 && r - 10 < buses.size())
                MessageManager::callAsync ([&context, t, b = buses[r - 10]] { if (context.session.routeToBus (*t, *b)) context.showMessage (t->getName() + " now goes through " + b->getName() + "."); });
        });
    }

    void ChannelStrip::mouseDrag (const MouseEvent& e)
    {
        if (track == nullptr || e.mods.isPopupMenu() || e.getMouseDownY() <= getHeight() - 30)
            return;
        if (! movingStrip && e.getDistanceFromDragStart() < 6)
            return;
        movingStrip = true;
        setMouseCursor (MouseCursor::DraggingHandCursor);
        if (auto* panel = findParentComponentOfClass<MixPanel>())
            panel->dragStrip (*track, e.getEventRelativeTo (panel).getPosition(), false);
    }

    void ChannelStrip::mouseUp (const MouseEvent& e)
    {
        if (! movingStrip) return;
        movingStrip = false;
        setMouseCursor (MouseCursor::NormalCursor);
        if (auto* panel = findParentComponentOfClass<MixPanel>())
            panel->dragStrip (*track, e.getEventRelativeTo (panel).getPosition(), true);
    }

    void ChannelStrip::mouseDown (const MouseEvent& e)
    {
        if (track != nullptr && e.y >= outputTop + 15 && e.y <= outputTop + 36 && ! e.mods.isPopupMenu())
        {
            showOutputMenu();
            return;
        }

        if (e.y <= getHeight() - 30)
            return;

        if (track != nullptr)
            ctx.session.selectTrack (track.get());

        if (e.mods.isPopupMenu())
        {
            PopupMenu m;
            addChainPresetItems (m, ctx);
            if (track != nullptr)
            {
                m.addSeparator();
                m.addItem (5001, "Output to...");
                m.addItem (5002, "Move left");
                m.addItem (5003, "Move right");
                m.addSeparator();
                if (ctx.session.isRecTrack (*track))            m.addItem (5004, "Remove the REC track", ! ctx.session.isRecording());
                else if (ctx.session.getRecTrack() == nullptr)  m.addItem (5005, "Add a REC track");
            }
            m.showMenuAsync (PopupMenu::Options().withTargetComponent (this),
                             [safe = SafePointer<ChannelStrip> (this), &context = ctx, t = track] (int r)
            {
                if (r == 5001 && safe != nullptr) { safe->showOutputMenu(); return; }
                if (r == 5004 || r == 5005)
                {
                    MessageManager::callAsync ([&context, t, r]
                    {
                        if (r == 5004) context.session.deleteTrack (t.get());
                        else           context.session.addRecTrack();
                        context.showMessage (r == 5004 ? "REC removed. + Track > REC track brings one back, Cmd+Z undoes it." : "REC track added.");
                    });
                    return;
                }
                if ((r == 5002 || r == 5003) && t != nullptr)
                {
                    MessageManager::callAsync ([&context, t, left = r == 5002]
                    {
                        Array<te::Track*> all;   // neighbours in the same bus (or the top level)
                        for (auto* s : context.session.getMixerTracks())
                            if (s->getParentTrack() == t->getParentTrack())
                                all.add (s);
                        auto i = all.indexOf (t.get());
                        auto j = left ? i - 1 : i + 1;
                        if (i < 0 || ! isPositiveAndBelow (j, all.size())) return;
                        auto* other = all[j];
                        context.session.moveTrack (*t, *other, left ? SessionController::Placement::before : SessionController::Placement::after);
                    });
                    return;
                }
                if (r > 0) handleChainPresetItem (r, context, t.get());
            });
        }
    }

    void ChannelStrip::paint (Graphics& g)
    {
        auto r = getLocalBounds().toFloat();
        auto colour = track != nullptr ? track->getColour() : theme::text;
        auto selected = track != nullptr && ctx.session.isSelected (*track);

        // Body
        g.setColour (isBus ? theme::panel.interpolatedWith (colour, 0.07f) : theme::panel);
        g.fillRect (r);
        g.setColour (theme::line);
        g.drawVerticalLine (getWidth() - 1, 0.0f, (float) getHeight());

        // Top colour bar
        g.setColour (colour);
        g.fillRect (r.removeFromTop (4.0f));

        auto section = [&] (int y, const String& label, const String& right = {})
        {
            g.setColour (theme::dim);
            g.setFont (theme::ui (9.5f, true));
            g.drawText (label, 6, y, getWidth() - 12, 14, Justification::centredLeft);
            if (right.isNotEmpty())
            {
                g.setColour (theme::warn);
                g.setFont (theme::mono (9.0f));
                g.drawText (right, 6, y, getWidth() - 12, 14, Justification::centredRight);
            }
        };

        section (6, "INSERTS", latency > 0 && bypass == nullptr ? String (latency) + " smp" : String());
        if (latency > 0 && bypass != nullptr)
        {
            g.setColour (theme::warn);
            g.setFont (theme::mono (9.0f));
            g.drawText (String (latency), 48, 6, bypass->getX() - 52, 14, Justification::centredRight);
        }
        if (sends != nullptr)
            section (sends->getY() - 16, "SENDS");
        section (outputTop + 2, "OUTPUT");

        // Output box
        auto out = Rectangle<float> (6.0f, (float) outputTop + 17.0f, (float) getWidth() - 12.0f, 17.0f);
        g.setColour (theme::bg);
        g.fillRoundedRectangle (out, 2.0f);
        g.setColour (theme::line);
        g.drawRoundedRectangle (out.reduced (0.5f), 2.0f, 1.0f);
        g.setColour (track == nullptr ? theme::dim : theme::text);
        g.setFont (theme::ui (10.5f));
        g.drawText (outputName, out.reduced (5.0f, 0.0f), Justification::centredLeft, true);

        // Pan readout
        g.setColour (theme::dim);
        g.setFont (theme::mono (10.0f));
        g.drawText (panText(), pan.getBounds().translated (0, pan.getHeight() - 4).withHeight (12), Justification::centred);

        // dB scale beside the fader
        g.setFont (theme::mono (8.5f));
        for (auto db : { 6.0f, 0.0f, -6.0f, -12.0f, -24.0f, -48.0f })
        {
            auto pos = te::decibelsToVolumeFaderPosition (db);
            auto y = fader.getY() + 9 + (1.0f - pos) * (fader.getHeight() - 18);
            g.setColour (db == 0.0f ? theme::text.withAlpha (0.7f) : theme::dim.withAlpha (0.7f));
            g.drawText (db > 0 ? "+" + String ((int) db) : String ((int) db), fader.getX() - 22, (int) y - 5, 18, 10, Justification::centredRight);
        }

        // Name plate (bottom), coloured like the track
        auto plate = getLocalBounds().removeFromBottom (26).toFloat().reduced (3.0f, 3.0f);
        // A lit label strip: shadow, a gradient lit from above, a bright top lip and a dark rim.
        auto plateColour = track == nullptr ? theme::raised.brighter (0.15f) : colour;
        g.setColour (Colours::black.withAlpha (0.55f));
        g.fillRoundedRectangle (plate.translated (0.0f, 1.5f), 3.0f);
        g.setGradientFill (ColourGradient (plateColour.brighter (0.18f), 0.0f, plate.getY(), plateColour.darker (0.35f), 0.0f, plate.getBottom(), false));
        g.fillRoundedRectangle (plate, 3.0f);
        g.setColour (Colours::white.withAlpha (0.25f));
        g.drawLine (plate.getX() + 3.0f, plate.getY() + 1.0f, plate.getRight() - 3.0f, plate.getY() + 1.0f, 1.0f);
        g.setColour (Colours::black.withAlpha (0.8f));
        g.drawRoundedRectangle (plate, 3.0f, 1.0f);
        if (selected)
        {
            g.setColour (theme::text);
            g.drawRoundedRectangle (plate.reduced (0.5f), 3.0f, 1.5f);
        }
        auto plateText = track == nullptr ? theme::text
                                          : (colour.getPerceivedBrightness() > 0.55f ? Colour (0xff111316) : Colours::white);
        g.setColour (plateText);
        g.setFont (theme::ui (11.5f, true));
        g.drawText (track != nullptr ? track->getName() : String ("MASTER"), plate.reduced (4.0f, 0.0f), Justification::centred, true);
    }

    void ChannelStrip::resized()
    {
        auto r = getLocalBounds().reduced (6, 0);
        auto head = r.removeFromTop (22);
        if (bypass != nullptr) bypass->setBounds (head.removeFromRight (28).withTrimmedTop (6).withHeight (14));

        r.removeFromBottom (26);   // name plate

        auto buttons = r.removeFromBottom (22);
        mute.setBounds (buttons.removeFromLeft (buttons.getWidth() / 2).reduced (1, 0));
        solo.setBounds (buttons.reduced (1, 0));
        r.removeFromBottom (5);
        dbLabel.setBounds (r.removeFromBottom (18).reduced (8, 0));
        r.removeFromBottom (4);

        // Inserts take a fixed number of slots; fader gets the rest.
        auto insertsHeight = jmin (r.getHeight() / 2, inserts->getNumChildComponents() * InsertColumn::slotHeight);
        inserts->setBounds (r.removeFromTop (insertsHeight));

        if (sends != nullptr)
        {
            r.removeFromTop (18);
            sends->setBounds (r.removeFromTop (jmin (sends->numSlots(), 4) * InsertColumn::slotHeight));
        }

        outputTop = r.getY();
        r.removeFromTop (42);   // output section

        pan.setBounds (r.removeFromTop (40).withSizeKeepingCentre (38, 38));
        r.removeFromTop (12);

        auto meterArea = r.removeFromRight (14);
        meter->setBounds (meterArea.reduced (0, 4));
        r.removeFromRight (4);
        fader.setBounds (r.withTrimmedLeft (22));
    }

    //==========================================================================
    MixPanel::MixPanel (AppContext& c, int slots) : ctx (c), numSlots (slots)
    {
        viewport.setViewedComponent (&holder, false);
        viewport.setScrollBarsShown (false, true);
        viewport.setScrollBarThickness (10);
        addAndMakeVisible (viewport);
        ctx.session.addChangeListener (this);
        rebuild();
    }

    MixPanel::~MixPanel()
    {
        ctx.session.removeChangeListener (this);
        viewport.setViewedComponent (nullptr, false);
    }

    void MixPanel::changeListenerCallback (ChangeBroadcaster*) { rebuild(); }

    namespace
    {
        struct DropMarker : Component
        {
            DropMarker() { setInterceptsMouseClicks (false, false); }
            void paint (Graphics& g) override { g.fillAll (theme::accent); }
        };
    }

    void MixPanel::dragStrip (te::Track& moving, Point<int> p, bool drop)
    {
        if (dropMarker == nullptr)
        {
            dropMarker = std::make_unique<DropMarker>();
            holder.addChildComponent (*dropMarker);
        }

        auto x = p.x - viewport.getX() + viewport.getViewPositionX();
        te::Track* target = nullptr;
        bool after = false;
        int lineX = 0;
        for (auto* c : strips)
            if (auto* s = dynamic_cast<ChannelStrip*> (c); s != nullptr && x >= s->getX() && x < s->getRight())
            {
                target = s->getTrack();
                after = x > s->getX() + s->getWidth() / 2;
                lineX = after ? s->getRight() : s->getX();
            }
        if (target == nullptr && ! strips.isEmpty() && x >= strips.getLast()->getRight())
            if (auto* s = dynamic_cast<ChannelStrip*> (strips.getLast()))
            {
                target = s->getTrack();
                after = true;
                lineX = s->getRight();
            }

        for (auto* t = target; t != nullptr; t = t->getParentTrack())
            if (t == &moving) target = nullptr;

        if (! drop)
        {
            dropMarker->setVisible (target != nullptr);
            dropMarker->setBounds (lineX - 2, 0, 4, holder.getHeight());
            dropMarker->toFront (false);
            // Scroll when dragging near the edges.
            if (p.x < viewport.getX() + 30)          viewport.setViewPosition (viewport.getViewPositionX() - 20, 0);
            else if (p.x > viewport.getRight() - 30) viewport.setViewPosition (viewport.getViewPositionX() + 20, 0);
            return;
        }

        dropMarker->setVisible (false);
        if (target != nullptr)
            MessageManager::callAsync ([&context = ctx, m = te::Track::Ptr (&moving), t = te::Track::Ptr (target), after]
            {
                context.session.moveTrack (*m, *t, after ? SessionController::Placement::after : SessionController::Placement::before);
            });
    }

    void MixPanel::rebuild()
    {
        if (dropMarker != nullptr) dropMarker->setVisible (false);
        strips.clear();
        for (auto* t : ctx.session.getMixerTracks())
            holder.addAndMakeVisible (strips.add (new ChannelStrip (ctx, t, numSlots)));

        masterStrip = std::make_unique<ChannelStrip> (ctx, nullptr, numSlots);
        addAndMakeVisible (*masterStrip);
        resized();
    }

    void MixPanel::paint (Graphics& g)
    {
        g.fillAll (theme::bg);
        if (masterStrip != nullptr)
        {
            g.setColour (theme::line);
            g.fillRect (masterStrip->getX() - 3, 0, 2, getHeight());
        }
    }

    void MixPanel::resized()
    {
        auto r = getLocalBounds();
        if (masterStrip != nullptr)
            masterStrip->setBounds (r.removeFromRight (ChannelStrip::width + 8).withTrimmedLeft (8));
        viewport.setBounds (r);

        auto h = viewport.getHeight() - viewport.getScrollBarThickness();
        int x = 0;
        for (auto* s : strips)
        {
            s->setBounds (x, 0, ChannelStrip::width, h);
            x += ChannelStrip::width;
        }
        holder.setSize (jmax (x, 1), h);
    }
}
