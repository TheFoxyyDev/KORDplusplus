#include "VersionHistory.h"

namespace mixchive
{
    using namespace juce;

    String describeAge (Time then, Time now)
    {
        auto secs = (now - then).inSeconds();
        if (secs < 60.0)   return "just now";
        auto mins = (int) (secs / 60.0);
        if (mins < 60)     return String (mins) + " min ago";
        if (mins < 6 * 60) return String (mins / 60) + " h" + (mins % 60 >= 5 ? " " + String (mins % 60) + " min" : String()) + " ago";

        auto clock = then.formatted ("%H:%M");
        auto day = [] (Time t) { return t.getYear() * 400 + t.getDayOfYear(); };
        if (day (then) == day (now))                          return "today " + clock;
        if (day (then) == day (now - RelativeTime::days (1))) return "yesterday " + clock;
        if (secs < 6 * 86400.0)                               return then.formatted ("%A ") + clock;
        return then.formatted ("%e %b %Y ").trimStart() + clock;
    }

    namespace
    {
        using Version = SessionController::Version;

        String kindName (Version::Kind k)
        {
            switch (k)
            {
                case Version::Kind::saved:         return "Saved";
                case Version::Kind::snapshot:      return "Snapshot";
                case Version::Kind::beforeRestore: return "Before a restore";
                case Version::Kind::autosave:      return "Unsaved changes (autosave)";
                case Version::Kind::branch:        return "Branch";
            }
            return {};
        }

        class HistoryPanel : public Component, private ListBoxModel, private ChangeListener
        {
        public:
            explicit HistoryPanel (AppContext& c) : ctx (c)
            {
                title.setFont (theme::ui (16.0f, true));
                info.setFont (theme::ui (12.5f));
                info.setColour (Label::textColourId, theme::dim);
                info.setJustificationType (Justification::topLeft);
                info.setText ("A version is kept every time you save, every 10 minutes while you work, and the last minute is autosaved. "
                              "Restoring keeps what's there now as \"Before a restore\", so nothing is lost.", dontSendNotification);

                list.setModel (this);
                list.setRowHeight (30);
                list.setColour (ListBox::backgroundColourId, theme::bg);
                restore.onClick = [this] { restoreSelected(); };
                openCopy.onClick = [this] { openSelected(); };
                snapshotNow.onClick = [this]
                {
                    ctx.showMessage (ctx.session.takeSnapshot() ? "Snapshot taken." : "Nothing changed since the last version.");
                    refresh();
                };
                reveal.onClick = [this]
                {
                    auto dir = ctx.session.backupsFolderFor (ctx.session.getFile());
                    if (dir.isDirectory()) dir.revealToUser();
                    else ctx.showMessage ("No versions on disk yet: save once and they start appearing.");
                };
                restore.setColour (TextButton::buttonColourId, theme::accent.withAlpha (0.8f));

                for (auto* comp : std::initializer_list<Component*> { &title, &info, &list, &restore, &openCopy, &snapshotNow, &reveal })
                    addAndMakeVisible (comp);
                ctx.session.addChangeListener (this);
                refresh();
                setSize (620, 520);
            }

            ~HistoryPanel() override { ctx.session.removeChangeListener (this); }

            void refresh()
            {
                versions = ctx.session.listVersions();
                auto name = ctx.session.isUntitled() ? String ("Untitled session") : ctx.session.getFile().getFileNameWithoutExtension();
                title.setText ("Version history: " + name, dontSendNotification);
                list.updateContent();
                list.repaint();
                updateButtons();
            }

            void resized() override
            {
                auto r = getLocalBounds().reduced (18, 14);
                title.setBounds (r.removeFromTop (26));
                info.setBounds (r.removeFromTop (40));
                r.removeFromTop (6);
                auto bottom = r.removeFromBottom (32);
                r.removeFromBottom (10);
                list.setBounds (r);
                restore.setBounds (bottom.removeFromRight (150));
                bottom.removeFromRight (8);
                openCopy.setBounds (bottom.removeFromRight (130));
                snapshotNow.setBounds (bottom.removeFromLeft (120));
                bottom.removeFromLeft (8);
                reveal.setBounds (bottom.removeFromLeft (120));
            }

            void paint (Graphics& g) override { g.fillAll (theme::panel); }

        private:
            int getNumRows() override { return versions.size(); }

            void paintListBoxItem (int row, Graphics& g, int w, int h, bool selected) override
            {
                if (! isPositiveAndBelow (row, versions.size())) return;
                auto& v = versions.getReference (row);
                if (selected)
                {
                    g.setColour (theme::accent.withAlpha (0.25f));
                    g.fillRect (0, 0, w, h);
                }
                auto r = Rectangle<int> (0, 0, w, h).reduced (10, 0);
                g.setColour (theme::text);
                g.setFont (theme::ui (14.0f, true));
                g.drawText (describeAge (v.time, Time::getCurrentTime()), r.removeFromLeft (170), Justification::centredLeft);
                g.setFont (theme::mono (11.0f));
                g.setColour (theme::dim);
                g.drawText (v.time.formatted ("%Y-%m-%d %H:%M:%S"), r.removeFromLeft (160), Justification::centredLeft);
                g.setFont (theme::ui (12.5f));
                g.setColour (v.kind == Version::Kind::saved ? theme::good : v.kind == Version::Kind::autosave ? theme::warn : theme::dim);
                g.drawText (kindName (v.kind), r, Justification::centredLeft);
            }

            void selectedRowsChanged (int) override        { updateButtons(); }
            void listBoxItemDoubleClicked (int, const MouseEvent&) override { openSelected(); }

            void updateButtons()
            {
                auto ok = isPositiveAndBelow (list.getSelectedRow(), versions.size());
                restore.setEnabled (ok);
                openCopy.setEnabled (ok);
            }

            const Version* selected() const
            {
                auto row = list.getSelectedRow();
                return isPositiveAndBelow (row, versions.size()) ? &versions.getReference (row) : nullptr;
            }

            void restoreSelected()
            {
                auto* v = selected();
                if (v == nullptr) return;
                auto file = v->file;
                auto when = describeAge (v->time, Time::getCurrentTime());
                auto opts = MessageBoxOptions().withIconType (MessageBoxIconType::QuestionIcon)
                                               .withTitle ("Restore this version?")
                                               .withMessage ("The session goes back to how it was " + when + ". What's there now is kept in the list "
                                                             "as \"Before a restore\", so you can come back to it.")
                                               .withButton ("Restore").withButton ("Cancel");
                SafePointer<HistoryPanel> safe (this);
                AlertWindow::showAsync (opts, [safe, file, when] (int result)
                {
                    if (safe == nullptr || result != 1) return;
                    String error;
                    if (safe->ctx.session.restoreVersion (file, error))
                        safe->ctx.showMessage ("Restored the version from " + when + ".");
                    else
                        safe->ctx.showMessage (error);
                    if (safe != nullptr) safe->refresh();
                });
            }

            void openSelected()
            {
                auto* v = selected();
                if (v == nullptr) return;
                if (ctx.session.hasUnsavedChanges())
                    ctx.session.takeSnapshot();   // keep the current work findable before switching away
                String error;
                auto when = describeAge (v->time, Time::getCurrentTime());
                if (ctx.session.openVersionAsCopy (v->file, error))
                    ctx.showMessage ("Opened the version from " + when + " as a copy: " + ctx.session.getFile().getFileName()
                                     + ". The original session is untouched.");
                else
                    ctx.showMessage (error);
            }

            void changeListenerCallback (ChangeBroadcaster*) override
            {
                // The session may have been saved or switched: the list follows.
                auto selectedFile = selected() != nullptr ? selected()->file : File();
                versions = ctx.session.listVersions();
                auto name = ctx.session.isUntitled() ? String ("Untitled session") : ctx.session.getFile().getFileNameWithoutExtension();
                title.setText ("Version history: " + name, dontSendNotification);
                list.updateContent();
                for (int i = 0; i < versions.size(); ++i)
                    if (versions.getReference (i).file == selectedFile)
                        list.selectRow (i);
                list.repaint();
                updateButtons();
            }

            AppContext& ctx;
            Array<Version> versions;
            Label title, info;
            ListBox list;
            TextButton restore { "Restore this version" }, openCopy { "Open as a copy" }, snapshotNow { "Snapshot now" }, reveal { "Show in Finder" };
        };
    }

    void showVersionHistory (AppContext& ctx)
    {
        DialogWindow::LaunchOptions o;
        o.dialogTitle = "Version history";
        o.dialogBackgroundColour = theme::panel;
        o.content.setOwned (new HistoryPanel (ctx));
        o.useNativeTitleBar = true;
        o.resizable = true;
        o.launchAsync();
    }
}
