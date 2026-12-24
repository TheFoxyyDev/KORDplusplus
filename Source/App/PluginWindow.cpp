#include "PluginWindow.h"
#include "CrashJournal.h"
#include "Theme.h"
#include "TransportKeys.h"

namespace mixchive
{
    using namespace juce;

    namespace
    {
        class PluginWindow final : public DocumentWindow
        {
        public:
            explicit PluginWindow (te::Plugin& p)
                : DocumentWindow (p.getName(), theme::panel, DocumentWindow::closeButton | DocumentWindow::minimiseButton, true),
                  plugin (p)
            {
                setUsingNativeTitleBar (true);
                getConstrainer()->setMinimumOnscreenAmounts (0x10000, 50, 30, 50);
                recreate();
                // A plugin opened for the first time: cascade from the others already open, so a new window
                // never lands exactly on top of another one and hides it.
                auto pos = plugin.windowState->choosePositionForPluginWindow();
                if (! plugin.windowState->lastWindowBounds)
                    pos += Point<int> (36, 36) * (int) te::PluginWindowState::getNumOpenWindows (plugin.edit);
                setBoundsConstrained (getLocalBounds() + pos);
                trackBounds = true;
            }

            ~PluginWindow() override
            {
                trackBounds = false;
                plugin.edit.flushPluginStateIfNeeded (plugin);
                clearContentComponent();
                editor.reset();
            }

            void recreate()
            {
                clearContentComponent();
                editor.reset();
                {
                    auto* ext = dynamic_cast<te::ExternalPlugin*> (&plugin);
                    CrashJournal::Scope journal (ext != nullptr ? te::createIdentifierString (ext->desc) : plugin.getIdentifierString(),
                                                 plugin.getName(), "opening its window");
                    editor = plugin.createEditor();
                }

                if (editor != nullptr)
                {
                    setContentNonOwned (editor.get(), true);
                    setResizable (editor->allowWindowResizing(), false);
                    if (editor->allowWindowResizing())
                        setConstrainer (editor->getBoundsConstrainer());
                }
            }

            bool hasEditor() const { return editor != nullptr; }

            void moved() override
            {
                if (trackBounds)
                {
                    plugin.windowState->lastWindowBounds = getBounds();
                    plugin.edit.pluginChanged (plugin);
                }
            }

            void closeButtonPressed() override  { plugin.windowState->closeWindowExplicitly(); }
            float getDesktopScaleFactor() const override { return 1.0f; }

        private:
            te::Plugin& plugin;
            std::unique_ptr<te::Plugin::EditorComponent> editor;
            bool trackBounds = false;
        };
    }

    bool isPluginWindow (Component* c)   { return dynamic_cast<PluginWindow*> (c) != nullptr; }

    std::unique_ptr<Component> MixchiveUIBehaviour::createPluginWindow (te::PluginWindowState& pws)
    {
        auto* ws = dynamic_cast<te::Plugin::WindowState*> (&pws);
        if (ws == nullptr)
            return {};

        if (auto* ext = dynamic_cast<te::ExternalPlugin*> (&ws->plugin))
            if (ext->getAudioPluginInstance() == nullptr)
                return {};

        auto w = std::make_unique<PluginWindow> (ws->plugin);
        if (! w->hasEditor())
            return {};

        w->setVisible (true);
        floatAboveMainWindow (*w);   // several can stay open over the playlist and mixer
        w->toFront (true);
        return w;
    }

    void MixchiveUIBehaviour::recreatePluginWindowContentAsync (te::Plugin& p)
    {
        if (auto* w = dynamic_cast<PluginWindow*> (p.windowState->pluginWindow.get()))
        {
            Component::SafePointer<PluginWindow> safe (w);
            Timer::callAfterDelay (50, [safe] { if (safe != nullptr) safe->recreate(); });
            return;
        }

        te::UIBehaviour::recreatePluginWindowContentAsync (p);
    }

    //==========================================================================
    void MixchiveUIBehaviour::runTaskWithProgressBar (te::ThreadPoolJobWithProgress& task)
    {
        // Run the render on a worker thread and keep the UI responsive until it's done.
        struct Runner : public Thread
        {
            explicit Runner (te::ThreadPoolJobWithProgress& t) : Thread ("Mixchive render"), job (t) {}
            void run() override
            {
                while (! threadShouldExit() && job.runJob() == ThreadPoolJob::jobNeedsRunningAgain) {}
            }
            te::ThreadPoolJobWithProgress& job;
        };

        Runner runner (task);
        runner.startThread();
        while (runner.isThreadRunning())
            if (! MessageManager::getInstance()->runDispatchLoopUntil (20))
                break;
        runner.stopThread (10000);
    }

    bool MixchiveEngineBehaviour::shouldLoadPlugin (te::ExternalPlugin& p)
    {
        auto uid = te::createIdentifierString (p.desc);

        if (catalog.isBlocked (uid))
            return false;

        if (! p.edit.shouldLoadPlugins())
            return false;

        CrashJournal::mark (uid, p.desc.name, "loading it");
        return true;
    }

    void MixchiveEngineBehaviour::doAdditionalInitialisation (te::ExternalPlugin&)
    {
        CrashJournal::clear();
    }
}
