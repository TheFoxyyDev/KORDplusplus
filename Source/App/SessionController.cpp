#include "MasterGuard.h"
#include "VocalSense.h"
#include "SessionController.h"
#include "FLPresetImport.h"
#include "CrashJournal.h"
#include "Shared/PluginNaming.h"
#include <map>
#include <set>
#include "Theme.h"
#include "GainStage.h"
#include "PianoSynth.h"
#include "../Kord/KordPlugin.h"

namespace mixchive
{
    using namespace juce;

    SessionController::SessionController (te::Engine& e, PluginCatalog& c, File folder, bool startBlank)
        : engine (e), catalog (c),
          untitledFolder (folder != File() ? folder : paths::appSupport().getChildFile ("Untitled Session"))
    {
        prepareInputs();
        if (startBlank) newBlankSession();
        else            newSession();
        startTimer (250);
    }

    struct SessionController::TweakWatcher : public te::ParameterChangeHandler::Listener
    {
        TweakWatcher (SessionController& s, te::Edit& e) : owner (s), edit (e) { edit.getParameterChangeHandler().addListener (*this); }
        ~TweakWatcher() override { edit.getParameterChangeHandler().removeListener (*this); }

        void pluginParameterChanged (te::AutomatableParameter& p, bool fromAutomation) override
        {
            if (fromAutomation || ! MessageManager::getInstance()->isThisTheMessageThread())
                return;
            if (p.isAutomationActive() && owner.isPlaying())
                return;   // a plugin echoing its own automation back
            owner.noteTweaked (p);
        }

        SessionController& owner;
        te::Edit& edit;
    };

    void SessionController::noteTweaked (te::AutomatableParameter& p)
    {
        auto* plugin = p.getPlugin();
        if (plugin == nullptr) return;
        auto type = plugin->getPluginType();
        if (type == te::LevelMeterPlugin::xmlTypeName || type == "mixchiveMasterGuard" || type == "mixchiveVocalSense")
            return;
        lastTweaked = &p;
    }

    te::AutomatableParameter::Ptr SessionController::getLastTweaked()
    {
        if (lastTweaked == nullptr || edit == nullptr)
            return {};
        auto* plugin = lastTweaked->getPlugin();
        if (plugin == nullptr || &plugin->edit != edit.get() || te::findPluginForID (*edit, plugin->itemID) != plugin)
            return {};   // its plugin was removed
        return lastTweaked;
    }

    String SessionController::describeParameter (te::AutomatableParameter& p)
    {
        String s;
        if (auto* plugin = p.getPlugin())
        {
            if (dynamic_cast<te::VolumeAndPanPlugin*> (plugin) != nullptr)      s << "Mixer: ";
            else if (dynamic_cast<GainStagePlugin*> (plugin) != nullptr)       s << "Trim: ";
            else                                                              s << plugin->getName() << ": ";
        }
        s << p.getParameterName();
        if (auto* t = p.getTrack())
            s << " on " << t->getName();
        else
            s << " on the master";
        return s;
    }

    SessionController::~SessionController()
    {
        alive->store (false);
        stopTimer();
        tweakWatcher.reset();
        lastTweaked = nullptr;

        if (edit != nullptr)
            edit->getTransport().stop (false, true);
    }

    //==========================================================================
    // Audio files are stored by absolute path: relative paths that leave the session folder
    // ("../../Downloads/beat.wav") can't be opened by Tracktion's renderer (bounce/commit/freeze).
    void SessionController::makeClipPathsAbsolute()
    {
        for (auto* t : getTracks())
            for (auto* c : t->getClips())
                if (auto* w = dynamic_cast<te::WaveAudioClip*> (c))
                {
                    auto f = w->getOriginalFile();
                    if (f.existsAsFile() && ! File::isAbsolutePath (w->getSourceFileReference().source.get()))
                        w->getSourceFileReference().setToDirectFileReference (f, false);
                }
    }

    void SessionController::attachEdit (std::unique_ptr<te::Edit> newEdit)
    {
        stopShootout (false);   // it belongs to the old session's REC track

        if (onBeforeSessionChange)
            onBeforeSessionChange();

        if (edit != nullptr)
        {
            edit->getTransport().stop (false, true);
            // Tracking Mode belongs to the session it was switched on in: leaving it here puts your
            // normal buffer size back too.
            if (trackingMode) setTrackingMode (false);
        }

        // Keep the old session alive until every view has let go of its tracks and plugins.
        tweakWatcher.reset();
        lastTweaked = nullptr;
        auto previous = std::move (edit);
        edit = std::move (newEdit);
        tweakWatcher = std::make_unique<TweakWatcher> (*this, *edit);

        preRoll.active = false;
        if (take.active)
            engine.getDeviceManager().setCpuLimitBeforeMuting (take.cpuLimit);
        take = {};
        selectedTrackID = {};

        // The master bus gets a level meter at the end of its chain (after all inserts).
        if (edit->getMasterPluginList().getPluginsOfType<te::LevelMeterPlugin>().isEmpty())
            edit->getMasterPluginList().insertPlugin (edit->getPluginCache().createNewPlugin (te::LevelMeterPlugin::xmlTypeName, {}), -1, nullptr);
        ensureMasterGuard();

        ensureAllStages();
        healTracking();   // a session written while Tracking Mode was on: its plugins come back on
        makeClipPathsAbsolute();
        edit->getTransport().ensureContextAllocated();
        ensureRecTrack();
        edit->setCountInMode (te::Edit::CountIn::none);   // count-in is applied only when recording starts
        CrashJournal::clear();   // every plugin in the session finished loading
        sendSynchronousChangeMessage();
        previous.reset();
    }

    Array<File> SessionController::listUnsaved() const
    {
        auto files = untitledFolder.getChildFile ("Unsaved").findChildFiles (File::findFiles, false, projectWildcard());
        std::sort (files.begin(), files.end(), [] (const File& a, const File& b)
                   { return a.getLastModificationTime() > b.getLastModificationTime(); });
        return files;
    }

    void SessionController::stashUntitled()
    {
        auto f = untitledFolder.getChildFile ("Untitled.kdp");
        if (! f.existsAsFile() && untitledFolder.getChildFile ("Untitled.mixchive").existsAsFile())   // left by an older KORD
            f = untitledFolder.getChildFile ("Untitled.mixchive");
        auto autosave = autosaveFileFor (f);

        // Only untitled work with something in it: changed this run, or left over from the last run.
        // (Tracktion flags a change a moment later; anything you can undo counts too.)
        auto changed = edit != nullptr && untitled && (edit->hasChangedSinceSaved() || edit->getUndoManager().canUndo());
        if (! changed && edit != nullptr)
        {
            autosave.deleteFile();
            return;
        }

        auto dir = untitledFolder.getChildFile ("Unsaved");
        auto dest = dir.getChildFile ("Unsaved " + Time::getCurrentTime().formatted ("%Y-%m-%d %H.%M.%S") + ".kdp")
                        .getNonexistentSibling (false);

        if (changed && f == projectFile)
        {
            makeClipPathsAbsolute();
            String error;
            dir.createDirectory();
            writeTo (dest, error);
        }
        else if (f.existsAsFile() && defaultTemplate().existsAsFile() && f.hasIdenticalContentTo (defaultTemplate()))
        {
            // an untouched copy of your template: nothing to keep
        }
        else
        {
            auto newest = autosave.existsAsFile() && (! f.existsAsFile() || autosave.getLastModificationTime() > f.getLastModificationTime())
                              ? autosave : f;
            if (newest.existsAsFile() && newest.getSize() > 0)
            {
                dir.createDirectory();
                newest.copyFileTo (dest);
            }
        }
        autosave.deleteFile();

        auto all = listUnsaved();
        for (int i = 12; i < all.size(); ++i)
            all[i].moveToTrash();
    }

    void SessionController::newSession (std::optional<File> templateToUse)
    {
        stashUntitled();
        untitledFolder.createDirectory();
        projectFile = untitledFolder.getChildFile ("Untitled.kdp");
        projectFile.deleteFile();
        untitled = true;
        editingTemplate = File();

        // Your chosen template, your default template, or the built-in vocal template.
        // (Test sessions never pick up your templates.)
        auto isRealSession = untitledFolder == paths::appSupport().getChildFile ("Untitled Session");
        auto tmpl = templateToUse.has_value() ? *templateToUse : (isRealSession ? defaultTemplate() : File());
        // Which built-in to build when there's no template file: the one asked for, else your default built-in.
        auto builtIn = pendingBuiltIn >= 0 ? pendingBuiltIn : ((templateToUse.has_value() || ! isRealSession) ? 0 : defaultBuiltIn());
        pendingBuiltIn = -1;

        std::unique_ptr<te::Edit> fresh;
        if (tmpl.existsAsFile())
        {
            tmpl.copyFileTo (projectFile);
            fresh = te::loadEditFromFile (engine, projectFile);
        }

        if (fresh != nullptr)
        {
            attachEdit (std::move (fresh));
        }
        else
        {
            attachEdit (te::createEmptyEdit (engine, projectFile));
            if (builtIn == mixingTemplate)          buildMixingTemplate();
            else if (builtIn == masteringTemplate)  buildMasteringTemplate();
            else                                    buildTemplate();
        }

        selectedTrackID = {};
        if (auto* first = getTracks().getFirst())
            selectedTrackID = first->itemID;

        lastTweaked = nullptr;   // the template's own preset settings aren't "your" last tweak
        edit->getUndoManager().clearUndoHistory();
        edit->resetChangedStatus();
        sendSynchronousChangeMessage();
    }

    void SessionController::newBlankSession()
    {
        editingTemplate = File();
        stashUntitled();
        untitledFolder.createDirectory();
        projectFile = untitledFolder.getChildFile ("Untitled.kdp");
        projectFile.deleteFile();
        untitled = true;

        attachEdit (te::createEmptyEdit (engine, projectFile));

        // Tracktion's empty edit has one plain track; keep one, named, beside REC.
        int n = 0;
        for (auto* t : getTracks())
            if (! isRecTrack (*t))
            {
                if (n++ == 0) t->setName ("Track 1");
                else          edit->deleteTrack (t);
            }

        selectedTrackID = {};
        if (auto* first = getTracks().getFirst())
            selectedTrackID = first->itemID;

        edit->getUndoManager().clearUndoHistory();
        edit->resetChangedStatus();
        sendSynchronousChangeMessage();
    }

    File SessionController::projectFileFor (const File& chosen)
    {
        auto f = asProjectFile (chosen);
        auto name = f.getFileNameWithoutExtension();
        if (f.getParentDirectory().getFileName() == name)
            return f;   // already in its own folder
        auto folder = f.getParentDirectory().getChildFile (name);
        // A folder of that name that holds something else: use "My Song (2)" instead of mixing them.
        if (folder.exists() && ! folder.getChildFile (name + f.getFileExtension()).existsAsFile()
             && folder.getNumberOfChildFiles (File::findFilesAndDirectories) > 0)
            folder = folder.getNonexistentSibling (true);
        return folder.getChildFile (folder.getFileName() + f.getFileExtension());
    }

    void SessionController::buildTemplate()
    {
        Array<te::AudioTrack*> defaults;   // Tracktion starts with one plain track; the template replaces it
        for (auto* t : getTracks())
            if (! isRecTrack (*t))
                defaults.add (t);

        // Vocal session template: every track feeds a mixing bus, every bus feeds the master.
        struct BusSpec { const char* name; int colour; std::vector<const char*> tracks; };
        const BusSpec layout[] = {
            { "INSTRUMENTAL", theme::colours::green,  { "Instrumental" } },
            { "LEAD VOCALS",  theme::colours::orange, { "Main Vocal 1", "Main Vocal 2" } },
            { "DOUBLES",      theme::colours::amber,  { "Double 1", "Double 2" } },
            { "ADLIBS",       theme::colours::purple, { "Adlib 1", "Adlib 2" } },
        };

        for (auto& spec : layout)
        {
            auto colour = theme::trackPalette()[spec.colour];
            auto* bus = addBus (spec.name, colour);
            for (auto* name : spec.tracks)
                if (auto* t = addTrack (name, bus))
                    t->setColour (colour);
        }

        placeRecTrack();   // Instrumental first, then REC, then the vocal buses

        // Effect returns with KORD's own reverb and delay (no third-party plugins in built-in templates).
        addKrdReturns();

        for (auto* t : defaults)
            edit->deleteTrack (t);
    }

    bool SessionController::openSession (const File& f, String& error)
    {
        editingTemplate = File();
        if (! f.existsAsFile())
        {
            error = "File not found: " + f.getFullPathName();
            return false;
        }

        if (XmlDocument::parse (f) == nullptr)
        {
            error = f.getFileName() + " isn't a readable KORD session.";
            return false;
        }

        auto loaded = te::loadEditFromFile (engine, f);
        if (loaded == nullptr)
        {
            error = "Couldn't open " + f.getFileName() + ".";
            return false;
        }

        projectFile = f;
        untitled = f.isAChildOf (untitledFolder);
        attachEdit (std::move (loaded));
        return true;
    }

    bool SessionController::hasUnsavedChanges() const
    {
        return edit != nullptr && edit->hasChangedSinceSaved();
    }

    File SessionController::autosaveFileFor (const File& f) const
    {
        return f.getSiblingFile (f.getFileName() + ".autosave");
    }

    File SessionController::backupsFolderFor (const File& f) const
    {
        return f.getSiblingFile (f.getFileNameWithoutExtension() + " Backups");
    }

    bool SessionController::writeTo (const File& f, String& error)
    {
        edit->flushState();

        auto tmp = f.getSiblingFile (f.getFileName() + ".writing");
        auto written = te::EditFileOperations (*edit).writeToFile (tmp, false);

        // Tracking Mode is a way of working, not part of the song: files always hold the plugins switched on.
        if (written && trackingMode)
            if (auto xml = XmlDocument::parse (tmp))
            {
                std::function<void (XmlElement&)> clean = [&] (XmlElement& e)
                {
                    if (e.getIntAttribute ("mixchiveTrackingBypass") > 0)
                    {
                        e.removeAttribute ("mixchiveTrackingBypass");
                        e.setAttribute (te::IDs::enabled, 1);
                    }
                    for (auto* c : e.getChildIterator()) clean (*c);
                };
                clean (*xml);
                written = xml->writeTo (tmp);
            }

        if (! written || ! tmp.moveFileTo (f))
        {
            tmp.deleteFile();
            error = "Couldn't write " + f.getFullPathName() + ". Check the drive is connected and has space.";
            return false;
        }

        return true;
    }

    namespace
    {
        SessionController::Version::Kind kindOfBackup (const File& f)
        {
            auto name = f.getFileNameWithoutExtension();
            if (name.endsWith ("(auto)"))           return SessionController::Version::Kind::snapshot;
            if (name.endsWith (")") && name.contains ("(branch "))   return SessionController::Version::Kind::branch;
            if (name.endsWith ("(before restore)")) return SessionController::Version::Kind::beforeRestore;
            return SessionController::Version::Kind::saved;
        }

        // What's kept, so you can go back days, not just hours, without the folder growing forever:
        //   snapshots: all of the last 12 hours, then the newest per hour for a week, then one per day (max 400)
        //   saves: the newest 50, then one per day (max 400)
        //   before-restore copies: the newest 20.   Branches are never removed.
        void pruneVersions (const File& dir)
        {
            using Kind = SessionController::Version::Kind;
            auto files = dir.findChildFiles (File::findFiles, false, SessionController::projectWildcard());
            std::sort (files.begin(), files.end(), [] (const File& a, const File& b)
                       { return a.getLastModificationTime() > b.getLastModificationTime(); });
            auto now = Time::getCurrentTime();
            std::set<String> seenSlots;
            int saved = 0, snapshots = 0, restores = 0;
            for (auto& f : files)
            {
                auto k = kindOfBackup (f);
                if (k == Kind::branch)
                    continue;
                auto t = f.getLastModificationTime();
                auto age = now - t;
                bool keep = true;
                if (k == Kind::beforeRestore)
                {
                    keep = ++restores <= 20;
                }
                else if (k == Kind::snapshot)
                {
                    if (age.inHours() >= 12.0)
                    {
                        auto slot = "s" + t.formatted (age.inDays() < 7.0 ? "%Y%m%d%H" : "%Y%m%d");
                        keep = seenSlots.insert (slot).second;
                    }
                    keep = keep && ++snapshots <= 400;
                }
                else
                {
                    if (++saved > 50)
                        keep = seenSlots.insert ("d" + t.formatted ("%Y%m%d")).second && saved <= 400;
                }
                if (! keep)
                    f.deleteFile();
            }
        }
    }

    void SessionController::makeBackupOf (const File& f)
    {
        if (! f.existsAsFile())
            return;

        auto dir = backupsFolderFor (f);
        dir.createDirectory();
        auto stamp = Time::getCurrentTime().formatted ("%Y-%m-%d %H.%M.%S");
        f.copyFileTo (dir.getChildFile (f.getFileNameWithoutExtension() + " " + stamp + f.getFileExtension()));

        pruneVersions (dir);
    }

    Array<SessionController::Version> SessionController::listVersions() const
    {
        Array<Version> versions;
        for (auto& f : backupsFolderFor (projectFile).findChildFiles (File::findFiles, false, projectWildcard()))
        {
            Version v { f, f.getLastModificationTime(), kindOfBackup (f), {} };
            if (v.kind == Version::Kind::branch)
                v.branchName = f.getFileNameWithoutExtension().fromLastOccurrenceOf ("(branch ", false, false).dropLastCharacters (1);
            versions.add (v);
        }

        auto autosave = autosaveFileFor (projectFile);
        if (autosave.existsAsFile() && autosave.getLastModificationTime() > projectFile.getLastModificationTime())
            versions.add ({ autosave, autosave.getLastModificationTime(), Version::Kind::autosave, {} });

        std::sort (versions.begin(), versions.end(), [] (const Version& a, const Version& b) { return a.time > b.time; });
        return versions;
    }

    bool SessionController::takeSnapshot (const String& suffix)
    {
        if (edit == nullptr)
            return false;

        auto dir = backupsFolderFor (projectFile);
        dir.createDirectory();
        auto pending = dir.getChildFile (".snapshot.pending");
        String ignored;
        if (! writeTo (pending, ignored))
            return false;

        // Nothing new since the newest version (or the saved file)? Don't keep a duplicate.
        if (suffix == "(auto)")
        {
            File newest;
            for (auto& f : dir.findChildFiles (File::findFiles, false, projectWildcard()))
                if (newest == File() || f.getLastModificationTime() > newest.getLastModificationTime())
                    newest = f;
            for (auto& same : { newest, projectFile })
                if (same.existsAsFile() && same.hasIdenticalContentTo (pending))
                {
                    pending.deleteFile();
                    return false;
                }
        }

        auto stamp = Time::getCurrentTime().formatted ("%Y-%m-%d %H.%M.%S");
        File target;
        for (int n = 1; target == File() || target.exists(); ++n)   // the kind stays at the end of the name
            target = dir.getChildFile (projectFile.getFileNameWithoutExtension() + " " + stamp + (n > 1 ? "-" + String (n) : String())
                                       + " " + suffix + projectFile.getFileExtension());
        if (! pending.moveFileTo (target))
        {
            pending.deleteFile();
            return false;
        }
        pruneVersions (dir);
        return true;
    }

    bool SessionController::restoreVersion (const File& version, String& error)
    {
        if (! version.existsAsFile() || XmlDocument::parse (version) == nullptr)
        {
            error = version.getFileName() + " can't be read.";
            return false;
        }

        // Keep what's there now (saved or not), so a restore can itself be undone from the list.
        auto tmp = projectFile.getSiblingFile (projectFile.getFileName() + ".restoring");
        if (! version.copyFileTo (tmp))
        {
            error = "Couldn't copy " + version.getFileName() + ". Check the drive has space.";
            return false;
        }
        takeSnapshot ("(before restore)");

        if (! tmp.moveFileTo (projectFile))
        {
            tmp.deleteFile();
            error = "Couldn't replace " + projectFile.getFileName() + ".";
            return false;
        }
        autosaveFileFor (projectFile).deleteFile();
        return openSession (projectFile, error);
    }

    bool SessionController::openVersionAsCopy (const File& version, String& error)
    {
        // Next to the session, so the audio paths resolve the same way.
        auto stamp = version.getLastModificationTime().formatted ("%Y-%m-%d %H.%M");
        auto copy = projectFile.getSiblingFile (projectFile.getFileNameWithoutExtension() + " (version " + stamp + ")" + projectFile.getFileExtension())
                               .getNonexistentSibling (false);
        if (! version.copyFileTo (copy))
        {
            error = "Couldn't copy " + version.getFileName() + ".";
            return false;
        }
        return openSession (copy, error);
    }

    bool SessionController::save (String& error)
    {
        makeBackupOf (projectFile);

        if (! writeTo (projectFile, error))
            return false;

        autosaveFileFor (projectFile).deleteFile();
        edit->resetChangedStatus();
        sendChangeMessage();
        return true;
    }

    bool SessionController::saveAs (const File& f, String& error, bool copyAudioIn)
    {
        editingTemplate = File();   // "Save as" makes it a song, not the template
        auto target = asProjectFile (f);
        if (copyAudioIn && ! target.getParentDirectory().createDirectory())
        {
            error = "Couldn't make the folder " + target.getParentDirectory().getFullPathName() + ".";
            return false;
        }

        // Audio is referenced relative to the session file. Resolve every clip's (and take's) real file
        // with the old location first, then re-point them from the new location, so nothing goes missing.
        struct ClipRef { te::WaveAudioClip::Ptr clip; File file; };
        struct TakeRef { juce::ValueTree tree; File file; };
        std::vector<ClipRef> clips;
        std::vector<TakeRef> takes;
        for (auto* t : getTracks())
            for (auto* c : t->getClips())
                if (auto* w = dynamic_cast<te::WaveAudioClip*> (c))
                {
                    clips.push_back ({ w, w->getOriginalFile() });
                    auto takeTree = w->state.getChildWithName (te::IDs::TAKES);
                    for (int i = 0; i < takeTree.getNumChildren(); ++i)
                    {
                        auto take = takeTree.getChild (i);
                        takes.push_back ({ take, te::SourceFileReference (*edit, take, te::IDs::source).getFile() });
                    }
                }

        // Copy audio that lives outside the new project folder into its Audio Files folder.
        if (copyAudioIn)
        {
            auto projectDir = target.getParentDirectory();
            auto audioDir = projectDir.getChildFile ("Audio Files");
            std::map<String, File> copied;   // one copy per source file (takes and comp pieces share files)
            int failed = 0;

            auto bringIn = [&] (File& file)
            {
                if (! file.existsAsFile() || file.isAChildOf (projectDir))
                    return;
                auto key = file.getFullPathName();
                if (auto it = copied.find (key); it != copied.end()) { file = it->second; return; }

                audioDir.createDirectory();
                auto dest = audioDir.getChildFile (file.getFileName());
                if (dest.existsAsFile() && dest.getSize() != file.getSize())
                    dest = dest.getNonexistentSibling (true);
                if (dest.existsAsFile() || file.copyFileTo (dest))
                {
                    copied[key] = dest;
                    file = dest;
                }
                else
                {
                    ++failed;
                }
            };

            for (auto& r : clips) bringIn (r.file);
            for (auto& r : takes) bringIn (r.file);
            if (failed > 0)
                error = String (failed) + " audio file(s) couldn't be copied into the project folder; they stay where they were.";
        }

        edit->editFileRetriever = [target] { return target; };
        projectFile = target;
        untitled = false;

        // Through each clip's own reference, so Tracktion's audio cache follows the change.
        for (auto& r : clips)
            if (r.file.existsAsFile())
                r.clip->getSourceFileReference().setToDirectFileReference (r.file, false);

        for (auto& r : takes)
            if (r.file.existsAsFile())
            {
                te::SourceFileReference ref (*edit, r.tree, te::IDs::source);
                if (ref.getFile() != r.file)
                    ref.setToDirectFileReference (r.file, false);
            }

        return save (error);
    }

    bool SessionController::renameSession (const String& newName, String& error)
    {
        auto name = File::createLegalFileName (newName.trim()).trim();
        if (name.isEmpty() || name.startsWithChar ('.'))   { error = "Type a name for the session."; return false; }
        if (untitled || editingTemplate != File())         { error = "Save this session first."; return false; }
        if (edit->getTransport().isRecording())            { error = "Stop recording first, then rename."; return false; }

        auto from = projectFile;
        if (name == from.getFileNameWithoutExtension())
            return true;
        auto to = from.getSiblingFile (name + from.getFileExtension());
        auto oldBackups = backupsFolderFor (from), newBackups = backupsFolderFor (to);
        auto onlyCase = name.equalsIgnoreCase (from.getFileNameWithoutExtension());   // the same file to the disk
        if (! onlyCase && (to.exists() || newBackups.exists()))
        {
            error = "There's already a session called \"" + name + "\" in this folder.";
            return false;
        }
        if (! save (error))
            return false;

        auto move = [] (const File& a, const File& b)
        {
            auto between = a.getSiblingFile (a.getFileName() + ".renaming");   // so "song" to "Song" works too
            if (! a.moveFileTo (between)) return false;
            if (between.moveFileTo (b))   return true;
            between.moveFileTo (a);
            return false;
        };
        if (! move (from, to))
        {
            error = "Couldn't rename " + from.getFileName() + ". Check the drive is connected.";
            return false;
        }
        if (oldBackups.isDirectory() && ! move (oldBackups, newBackups))
        {
            move (to, from);
            error = "Couldn't rename the Backups folder, so the session keeps its name.";
            return false;
        }

        projectFile = to;
        edit->editFileRetriever = [to] { return to; };
        sendChangeMessage();
        return true;
    }

    void SessionController::timerCallback()
    {
        if (edit == nullptr)
            return;

        // When a recording ends (however it was stopped), undo the temporary pre-roll punch range.
        auto recording = edit->getTransport().isRecording();

        // A detected tempo waits until playback stops, so it never jumps the playhead mid-song.
        if (pendingBpm > 0.0 && ! edit->getTransport().isPlaying())
        {
            auto bpm = pendingBpm;
            pendingBpm = 0.0;
            beginAction ("Detected tempo");
            setBpm (bpm);
            if (onMessage) onMessage (pendingBpmMessage);
        }

        if (wasRecording && ! recording)
        {
            finishTakes();
            autosaveTicks = jmax (autosaveTicks, 112);   // the new takes are in the autosave within ~2 s
            if (preRoll.active)
            {
                auto& transport = edit->getTransport();
                transport.setLoopRange (preRoll.loop);
                transport.looping = preRoll.looping;
                edit->recordingPunchInOut = preRoll.punch;
                preRoll.active = false;
            }
            sendChangeMessage();   // new clips appeared
        }
        wasRecording = recording;

        // Autosave every 30 seconds (and right after a recording)
        if (++autosaveTicks >= 120)
        {
            autosaveTicks = 0;
            if (edit->hasChangedSinceSaved() && ! recording)
            {
                String ignored;
                writeTo (autosaveFileFor (projectFile), ignored);
            }
        }

        // A snapshot for the version history every 10 minutes of work (skipped when nothing changed).
        if (++snapshotTicks >= 2400)
        {
            snapshotTicks = 0;
            if (edit->hasChangedSinceSaved() && ! recording)
                takeSnapshot();
        }
    }

    //==========================================================================
    Array<te::AudioTrack*> SessionController::getTracks()
    {
        return te::getAudioTracks (*edit);
    }

    static bool isBusTrack (te::Track& t)
    {
        if (auto* f = dynamic_cast<te::FolderTrack*> (&t))
            return f->isSubmixFolder();
        return false;
    }

    bool SessionController::isBus (te::Track& t) const    { return isBusTrack (t); }

    Array<te::Track*> SessionController::getMixerTracks()
    {
        Array<te::Track*> result;
        for (auto* t : te::getAllTracks (*edit))
            if (t->isAudioTrack() || isBusTrack (*t))
                result.add (t);
        return result;
    }

    Array<te::FolderTrack*> SessionController::getBuses()
    {
        Array<te::FolderTrack*> result;
        for (auto* t : getMixerTracks())
            if (auto* f = dynamic_cast<te::FolderTrack*> (t))
                result.add (f);
        return result;
    }

    te::Track* SessionController::getSelected()
    {
        for (auto* t : getMixerTracks())
            if (t->itemID == selectedTrackID)
                return t;
        auto tracks = getTracks();
        return tracks.isEmpty() ? nullptr : tracks.getFirst();
    }

    te::AudioTrack* SessionController::getTrack()
    {
        if (auto* at = dynamic_cast<te::AudioTrack*> (getSelected()))
            return at;
        auto tracks = getTracks();
        return tracks.isEmpty() ? nullptr : tracks.getFirst();
    }

    bool SessionController::isSelected (te::Track& t)
    {
        return getSelected() == &t;
    }

    void SessionController::selectTrack (te::Track* t)
    {
        auto id = t != nullptr ? t->itemID : te::EditItemID();
        if (id == selectedTrackID)
            return;
        selectedTrackID = id;
        sendChangeMessage();
    }

    static Array<te::Track*> childrenOf (te::Edit& edit, te::Track* parent)
    {
        Array<te::Track*> result;
        for (auto* t : te::getAllTracks (edit))
            if (t->getParentTrack() == parent && (t->isAudioTrack() || t->isFolderTrack()))
                result.add (t);
        return result;
    }

    te::FolderTrack* SessionController::addBus (const String& name, Colour colour)
    {
        auto top = childrenOf (*edit, nullptr);
        auto bus = edit->insertNewFolderTrack (te::TrackInsertPoint (nullptr, top.isEmpty() ? nullptr : top.getLast()), nullptr, true);
        if (bus == nullptr)
            return nullptr;

        bus->setName (name);
        bus->setColour (colour);
        sendChangeMessage();
        return bus.get();
    }

    te::AudioTrack* SessionController::addTrack (const String& name, te::FolderTrack* bus)
    {
        auto siblings = childrenOf (*edit, bus);
        auto track = edit->insertNewAudioTrack (te::TrackInsertPoint (bus, siblings.isEmpty() ? nullptr : siblings.getLast()), nullptr);
        if (track == nullptr)
            return nullptr;

        auto index = getTracks().indexOf (track.get());
        track->setName (name.isNotEmpty() ? name : "Audio " + String (index + 1));
        track->setColour (bus != nullptr ? bus->getColour() : theme::trackPalette()[index % theme::trackPalette().size()]);
        selectedTrackID = track->itemID;
        sendChangeMessage();
        return track.get();
    }

    bool SessionController::moveTrack (te::Track& t, te::Track& target, Placement where)
    {
        if (&t == &target)
            return false;

        auto into = where == Placement::intoStart || where == Placement::intoEnd;
        if (into && ! isBusTrack (target))
            return false;

        te::Track* parent = into ? &target : target.getParentTrack();
        for (auto* p = parent; p != nullptr; p = p->getParentTrack())
            if (p == &t)
                return false;   // a bus can't go inside itself

        Array<te::Track*> siblings;
        for (auto* s : te::getAllTracks (*edit))
            if (s != &t && s->getParentTrack() == parent)
                siblings.add (s);

        te::Track* preceding = nullptr;
        switch (where)
        {
            case Placement::intoStart: preceding = nullptr; break;
            case Placement::intoEnd:   preceding = siblings.getLast(); break;
            case Placement::after:     preceding = &target; break;
            case Placement::before:
            {
                auto i = siblings.indexOf (&target);
                preceding = i > 0 ? siblings[i - 1] : nullptr;
                break;
            }
        }

        if (t.getParentTrack() == parent)
        {
            Array<te::Track*> current;
            for (auto* s : te::getAllTracks (*edit))
                if (s->getParentTrack() == parent)
                    current.add (s);
            auto i = current.indexOf (&t);
            if ((i > 0 ? current[i - 1] : nullptr) == preceding)
                return false;   // already there
        }

        beginAction ("Move " + t.getName());
        edit->moveTrack (&t, te::TrackInsertPoint (parent, preceding));
        selectedTrackID = t.itemID;
        sendSynchronousChangeMessage();
        return true;
    }

    bool SessionController::routeToMaster (te::Track& t)
    {
        auto* bus = t.getParentTrack();
        if (bus == nullptr)
            return false;
        while (bus->getParentTrack() != nullptr)
            bus = bus->getParentTrack();
        return moveTrack (t, *bus, Placement::after);
    }

    bool SessionController::routeToBus (te::Track& t, te::FolderTrack& bus)
    {
        if (t.getParentTrack() == &bus)
            return false;
        return moveTrack (t, bus, Placement::intoEnd);
    }

    static const Identifier noRecProp ("kordNoRec");

    te::AudioTrack* SessionController::addRecTrack()
    {
        if (auto* there = getRecTrack()) return there;
        beginAction ("Add a REC track");
        edit->state.removeProperty (noRecProp, &edit->getUndoManager());
        createRecTrack();
        sendSynchronousChangeMessage();
        return getRecTrack();
    }

    void SessionController::deleteTrack (te::Track* t)
    {
        if (t == nullptr)
            return;
        auto rec = isRecTrack (*t);
        if (rec && isRecording())
            return;

        beginAction (rec ? "Remove the REC track" : "");
        if (rec)   // it stays away when the session is opened again
            edit->state.setProperty (noRecProp, true, &edit->getUndoManager());
        if (t->itemID == selectedTrackID)
            selectedTrackID = {};
        collapsed.removeAllInstancesOf (t->itemID.getRawID());
        edit->deleteTrack (t);
        sendSynchronousChangeMessage();
    }

    String SessionController::outputNameFor (te::Track* t)
    {
        if (t == nullptr)
            return "Output 1-2";
        if (auto* parent = t->getParentFolderTrack())
            if (parent->isSubmixFolder())
                return parent->getName();
        return "Master";
    }

    bool SessionController::isCollapsed (te::Track& t) const    { return collapsed.contains (t.itemID.getRawID()); }

    void SessionController::setCollapsed (te::Track& t, bool shouldCollapse)
    {
        if (shouldCollapse) collapsed.addIfNotAlreadyThere (t.itemID.getRawID());
        else                collapsed.removeAllInstancesOf (t.itemID.getRawID());
        sendChangeMessage();
    }

    bool SessionController::addAudioFile (const File& f, te::AudioTrack* track, double startSeconds, String& error,
                                          te::FolderTrack* busForNewTrack)
    {
        te::AudioFile audioFile (engine, f);
        if (! audioFile.isValid())
        {
            error = f.getFileName() + " isn't an audio file KORD can read (WAV, AIFF, FLAC, MP3, OGG).";
            return false;
        }

        if (track == nullptr)
            track = addTrack (f.getFileNameWithoutExtension(), busForNewTrack);

        if (track == nullptr)
        {
            error = "Couldn't create a track for " + f.getFileName() + ".";
            return false;
        }

        beginAction();
        auto start = te::TimePosition::fromSeconds (jmax (0.0, startSeconds));
        auto clip = track->insertWaveClip (f.getFileNameWithoutExtension(), f,
                                           { { start, te::TimeDuration::fromSeconds (audioFile.getLength()) }, {} }, false);
        if (clip == nullptr)
        {
            error = "Couldn't add " + f.getFileName() + ".";
            return false;
        }

        if (auto* w = dynamic_cast<te::WaveAudioClip*> (clip.get()))
            w->getSourceFileReference().setToDirectFileReference (f, false);
        cutUnder ({ te::Clip::Ptr (clip.get()) });

        // First audio in the session (usually the beat): guess its tempo.
        int clipCount = 0;
        for (auto* t : getTracks())
            clipCount += t->getClips().size();
        auto looksLikeBeat = [&]
        {
            auto name = f.getFileNameWithoutExtension().toLowerCase();
            for (auto* p = static_cast<te::Track*> (track); p != nullptr; p = p->getParentTrack())
                if (p->getName().containsIgnoreCase ("instrumental") || p->getName().containsIgnoreCase ("beat"))
                    return true;
            return name.contains ("beat") || name.contains ("instrumental") || name.contains ("inst") || name.contains ("prod");
        };

        if (clipCount == 1 && ! isRecTrack (*track) && looksLikeBeat())
        {
            auto done = setUpBeat (*clip, f);
            if (onMessage && done.isNotEmpty()) onMessage (done);
        }

        selectedTrackID = track->itemID;
        sendChangeMessage();
        return true;
    }

    double SessionController::getBpm()
    {
        return edit->tempoSequence.getBpmAt (te::TimePosition());
    }

    void SessionController::setBpm (double bpm)
    {
        if (auto* t = edit->tempoSequence.getTempo (0))
        {
            // Normally only the grid changes: moving every clip to the same bar in the new tempo (what
            // Tracktion does) pulls takes away from the beat they were sung to, and moves the loop you
            // are hearing. Once a clip follows the tempo the song itself changes speed, so then they move.
            auto songFollows = false;
            for (auto* track : getTracks())
                for (auto* c : track->getClips())
                    songFollows = songFollows || clipFollowsTempo (*c) || dynamic_cast<te::MidiClip*> (c) != nullptr;
            te::EditPlaybackContext::keepTimeOnTempoChange = ! songFollows;
            t->set (t->startBeatNumber, jlimit (40.0, 300.0, bpm), t->curve, songFollows);
        }
        sendChangeMessage();
    }

    bool SessionController::setTrackAudio (const File& f, String& error)
    {
        auto* track = getTrack();
        te::AudioFile audioFile (engine, f);

        if (track == nullptr || ! audioFile.isValid())
        {
            error = f.getFileName() + " isn't an audio file KORD can read (WAV, AIFF, FLAC, MP3, OGG).";
            return false;
        }

        auto length = te::TimeDuration::fromSeconds (audioFile.getLength());
        auto clip = track->insertWaveClip (f.getFileNameWithoutExtension(), f,
                                           { { {}, length }, {} }, true);

        if (clip == nullptr)
        {
            error = "Couldn't add " + f.getFileName() + " to the track.";
            return false;
        }

        auto& transport = edit->getTransport();
        transport.setLoopRange (clip->getEditTimeRange());
        transport.looping = true;
        transport.setPosition (te::TimePosition());
        sendChangeMessage();
        return true;
    }

    String SessionController::getTrackAudioName()
    {
        if (auto* t = getTrack())
            if (auto* c = t->getClips().getFirst())
                return c->getName();

        return "No audio";
    }

    void SessionController::togglePlay()
    {
        auto& transport = edit->getTransport();

        if (transport.isPlaying())
        {
            stopTransport();
            return;
        }

        playStartPosition = transport.getPosition();
        transport.play (false);
        sendChangeMessage();
    }

    bool SessionController::isPlaying() const
    {
        return edit->getTransport().isPlaying();
    }

    //==========================================================================
    static bool isUserInsert (te::Plugin& p)
    {
        return dynamic_cast<te::VolumeAndPanPlugin*> (&p) == nullptr
            && dynamic_cast<te::LevelMeterPlugin*> (&p) == nullptr
            && dynamic_cast<te::AuxSendPlugin*> (&p) == nullptr
            && dynamic_cast<te::AuxReturnPlugin*> (&p) == nullptr
            && dynamic_cast<GainStagePlugin*> (&p) == nullptr
            && dynamic_cast<MasterGuardPlugin*> (&p) == nullptr
            && dynamic_cast<VocalSensePlugin*> (&p) == nullptr
            && dynamic_cast<PianoSynthPlugin*> (&p) == nullptr
            && dynamic_cast<te::FreezePointPlugin*> (&p) == nullptr;
    }

    te::Plugin::Ptr SessionController::addPlugin (const PluginDescription& desc, Target target, String& error)
    {
        return addPluginTo (desc, target == Target::master ? nullptr : getSelected(), -1, error);
    }

    te::PluginList& SessionController::pluginListFor (te::Track* t)
    {
        return t == nullptr ? edit->getMasterPluginList() : t->pluginList;
    }

    te::Plugin::Ptr SessionController::addPluginTo (const PluginDescription& desc, te::Track* target, int slot, String& error)
    {
        if (catalog.isBlocked (desc.createIdentifierString()))
        {
            error = desc.name + " is blocked. Unblock it in Plugins first.";
            return {};
        }

        te::Plugin::Ptr plugin;
        beginAction();

        {
            CrashJournal::Scope journal (desc.createIdentifierString(), desc.name, "adding it to the session");
            plugin = edit->getPluginCache().createNewPlugin (te::ExternalPlugin::xmlTypeName, desc);

            if (plugin == nullptr)
            {
                error = "Couldn't create " + desc.name + ".";
                return {};
            }

            // Instruments sit at slot 0 ahead of audio FX inserts and replace any hidden preview synth.
            auto effectiveSlot = slot;
            if (desc.isInstrument && target != nullptr)
            {
                if (auto* at = dynamic_cast<te::AudioTrack*> (target))
                    if (auto* prev = findPianoSynth (*at))
                        prev->deleteFromParent();
                if (effectiveSlot < 0)
                    effectiveSlot = 0;
            }

            // Inserts sit before the channel's fader and meter (and after a return's input), as on any console.
            pluginListFor (target).insertPlugin (plugin, insertPositionFor (target, effectiveSlot), nullptr);
            if (plugin->getOwnerList() == nullptr)
            {
                error = "This channel can't take more plugins.";
                return {};
            }
            ensureStages (target);
            catalog.noteUsed (desc.createIdentifierString());
        }

        if (auto* ext = dynamic_cast<te::ExternalPlugin*> (plugin.get()))
        {
            if (ext->getAudioPluginInstance() == nullptr)
            {
                error = desc.name + " didn't load";
                auto why = ext->getLoadError();
                error << (why.isNotEmpty() ? ": " + why : String ("."));
                if (naming::isWaves (desc))
                    error << " Check it's activated in Waves Central.";
            }
        }

        sendChangeMessage();
        return plugin;
    }

    int SessionController::insertPositionFor (te::Track* target, int slot)
    {
        auto all = pluginListFor (target).getPlugins();
        auto inserts = getInsertsFor (target);

        // Before insert `slot` (and before its input trim), or after the last insert's output trim.
        if (isPositiveAndBelow (slot, inserts.size()))
        {
            if (auto* in = stageFor (*inserts[slot], true))
                return all.indexOf (in);
            return all.indexOf (inserts[slot]);
        }
        if (! inserts.isEmpty())
        {
            auto& last = *inserts.getLast();
            if (auto* out = stageFor (last, false))
                return all.indexOf (out) + 1;
            return all.indexOf (&last) + 1;
        }

        for (int i = 0; i < all.size(); ++i)
            if (dynamic_cast<te::VolumeAndPanPlugin*> (all[i].get()) != nullptr || dynamic_cast<te::LevelMeterPlugin*> (all[i].get()) != nullptr
                 || dynamic_cast<MasterGuardPlugin*> (all[i].get()) != nullptr
                 || dynamic_cast<VocalSensePlugin*> (all[i].get()) != nullptr
                 || dynamic_cast<te::FreezePointPlugin*> (all[i].get()) != nullptr)
                return i;

        return all.size();
    }

    te::Plugin::Array SessionController::getInserts (Target target)
    {
        return getInsertsFor (target == Target::master ? nullptr : getSelected());
    }

    te::Plugin::Array SessionController::getInsertsFor (te::Track* t)
    {
        te::Plugin::Array result;
        for (auto p : pluginListFor (t).getPlugins())
            if (isUserInsert (*p))
                result.add (p);
        return result;
    }

    int SessionController::chainLatencySamples (te::Track* t)
    {
        int total = 0;
        for (auto p : getInsertsFor (t))
            if (p->isEnabled())
                total += latencySamples (*p);
        return total;
    }

    te::VolumeAndPanPlugin* SessionController::volumeFor (te::Track* t)
    {
        if (t == nullptr)                                       return edit->getMasterVolumePlugin().get();
        if (auto* at = dynamic_cast<te::AudioTrack*> (t))       return at->getVolumePlugin();
        if (auto* ft = dynamic_cast<te::FolderTrack*> (t))      return ft->getVolumePlugin();
        return nullptr;
    }

    ReferenceCountedObjectPtr<te::LevelMeterPlugin> SessionController::meterFor (te::Track* t)
    {
        for (auto p : pluginListFor (t).getPluginsOfType<te::LevelMeterPlugin>())
            return p;
        return {};
    }

    void SessionController::removePlugin (te::Plugin& p)
    {
        beginAction ("Remove " + p.getName());
        deleteInsert (p);
        sendChangeMessage();
    }

    int SessionController::removeAllInserts (te::Track* t)
    {
        auto inserts = getInsertsFor (t);
        if (inserts.isEmpty())
            return 0;
        beginAction ("Remove all plugins");
        for (auto p : inserts)
            deleteInsert (*p);
        sendChangeMessage();
        return inserts.size();
    }

    void SessionController::deleteInsert (te::Plugin& p)
    {
        for (auto input : { true, false })
            if (auto* stage = stageFor (p, input))
                stage->deleteFromParent();
        p.deleteFromParent();
    }

    te::Track* SessionController::ownerTrackOf (te::Plugin& p)
    {
        if (edit->getMasterPluginList().getPlugins().contains (&p))
            return nullptr;
        return p.getOwnerTrack();
    }

    ValueTree SessionController::pluginSnapshot (te::Plugin& p)
    {
        p.flushPluginStateToValueTree();
        ValueTree copy ("MIXCHIVE_PLUGIN_COPY");
        copy.setProperty ("name", p.getName(), nullptr);
        copy.setProperty ("inTrim", getTrimDb (p, true), nullptr);
        copy.setProperty ("outTrim", getTrimDb (p, false), nullptr);
        copy.appendChild (p.state.createCopy(), nullptr);
        return copy;
    }

    te::Plugin::Ptr SessionController::insertFromSnapshot (const ValueTree& snapshot, te::Track* dest, int slot, String& error)
    {
        auto state = snapshot.getChild (0).createCopy();
        if (! state.isValid())
            return {};

        te::EditItemID::remapIDs (state, nullptr, *edit);   // new plugin + parameter IDs, so both copies live side by side
        auto p = edit->getPluginCache().createNewPlugin (state);
        if (p == nullptr)
        {
            error = "Couldn't create " + snapshot["name"].toString() + ".";
            return {};
        }

        pluginListFor (dest).insertPlugin (p, insertPositionFor (dest, slot), nullptr);
        if (p->getOwnerList() == nullptr)
        {
            error = "This channel can't take more plugins.";
            return {};
        }
        ensureStages (dest);
        setTrimDb (*p, true, (float) snapshot["inTrim"]);
        setTrimDb (*p, false, (float) snapshot["outTrim"]);

        if (auto* ext = dynamic_cast<te::ExternalPlugin*> (p.get()))
            if (ext->getAudioPluginInstance() == nullptr)
                error = p->getName() + " didn't load. " + ext->getLoadError();
        return p;
    }

    te::Plugin::Ptr SessionController::movePlugin (te::Plugin& source, te::Track* dest, int slot, bool duplicate, String& error)
    {
        te::Plugin::Ptr keepAlive (&source);
        auto* from = ownerTrackOf (source);
        auto inserts = getInsertsFor (dest);
        if (! isPositiveAndBelow (slot, inserts.size()))
            slot = -1;

        if (! duplicate && from == dest)
        {
            // Dropped onto itself, or just below itself: nothing moves.
            auto at = inserts.indexOf (&source);
            if (slot == at || (slot == -1 && at == inserts.size() - 1) || (slot >= 0 && slot == at + 1))
                return keepAlive;
        }

        auto wasOpen = source.windowState != nullptr && source.windowState->isWindowShowing();
        beginAction ((duplicate ? "Duplicate " : "Move ") + source.getName());

        auto p = insertFromSnapshot (pluginSnapshot (source), dest, slot, error);
        if (p == nullptr)
            return {};

        p->setEnabled (source.isEnabled());
        if (! duplicate)
        {
            deleteInsert (source);   // the copy carries all its settings
            if (wasOpen)
                MessageManager::callAsync ([p] { p->showWindowExplicitly(); });
        }

        sendChangeMessage();
        return p;
    }

    String SessionController::FLImportResult::summary() const
    {
        String s;
        s << "Loaded " << loaded << " plugin" << (loaded == 1 ? "" : "s") << " with their FL settings.";
        if (! skipped.isEmpty()) s << " Skipped: " << skipped.joinIntoString (", ") << ".";
        if (! notes.isEmpty())   s << " " << notes.joinIntoString (" ");
        return s;
    }

    bool SessionController::importFLPreset (te::Track* dest, const File& file, FLImportResult& result, String& error)
    {
        auto preset = flstudio::readPreset (file, error);
        if (! preset)
            return false;

        auto all = catalog.getAllPlugins();
        beginAction ("Import FL preset " + file.getFileNameWithoutExtension());

        for (auto& fp : preset->plugins)
        {
            if (fp.isFLNative)
            {
                result.skipped.add (fp.displayName + " (FL-only plugin)");
                continue;
            }

            auto desc = flstudio::findInstalled (fp, all);
            if (! desc)
            {
                result.skipped.add (fp.displayName + " (not installed)");
                continue;
            }
            if (catalog.isBlocked (desc->createIdentifierString()))
            {
                result.skipped.add (fp.displayName + " (blocked in Plugins)");
                continue;
            }

            te::Plugin::Ptr plugin;
            {
                CrashJournal::Scope journal (desc->createIdentifierString(), desc->name, "importing an FL Studio preset");
                plugin = edit->getPluginCache().createNewPlugin (te::ExternalPlugin::xmlTypeName, *desc);
                if (plugin == nullptr)
                {
                    result.skipped.add (fp.displayName + " (couldn't be created)");
                    continue;
                }
                pluginListFor (dest).insertPlugin (plugin, insertPositionFor (dest, -1), nullptr);
                if (plugin->getOwnerList() == nullptr)
                {
                    result.skipped.add (fp.displayName + " (channel full)");
                    continue;
                }
                ensureStages (dest);
            }

            auto* ext = dynamic_cast<te::ExternalPlugin*> (plugin.get());
            auto* instance = ext != nullptr ? ext->getAudioPluginInstance() : nullptr;
            if (instance == nullptr)
            {
                result.skipped.add (fp.displayName + " (didn't load" + (naming::isWaves (*desc) ? ", check Waves Central)" : ")"));
                deleteInsert (*plugin);
                continue;
            }

            auto sameFormat = (fp.format == flstudio::Plugin::Format::vst3) == (desc->pluginFormatName == "VST3");
            auto state = fp.juceState();
            if (state.isEmpty())
                result.notes.add (fp.displayName + " had no saved settings in the preset.");
            else if (! sameFormat)
                result.notes.add (fp.displayName + " was " + (fp.format == flstudio::Plugin::Format::vst3 ? "VST3" : "AU")
                                  + " in FL but only the other format is installed here, so it starts at its default settings.");
            else
            {
                CrashJournal::Scope journal (desc->createIdentifierString(), desc->name, "restoring settings from an FL Studio preset");
                instance->setStateInformation (state.getData(), (int) state.getSize());
                plugin->flushPluginStateToValueTree();
            }

            if (! fp.enabled)
                plugin->setEnabled (false);
            if (fp.mix < 0.995f)
                result.notes.add (fp.displayName + " had FL's slot mix at " + String (roundToInt (fp.mix * 100.0f))
                                  + "%; set its own mix/dry-wet to match.");

            catalog.noteUsed (desc->createIdentifierString());
            ++result.loaded;
        }

        sendChangeMessage();
        if (result.loaded == 0 && error.isEmpty())
            error = "Nothing could be loaded from " + file.getFileName() + ". " + result.summary();
        return result.loaded > 0;
    }

    void SessionController::copyPluginToClipboard (te::Plugin& p)
    {
        pluginClipboard = pluginSnapshot (p);
    }

    te::Plugin::Ptr SessionController::pastePlugin (te::Track* dest, int slot, String& error)
    {
        if (! pluginClipboard.isValid())
            return {};
        beginAction ("Paste " + pluginClipboardName());
        auto p = insertFromSnapshot (pluginClipboard, dest, slot, error);
        sendChangeMessage();
        return p;
    }

    double SessionController::sampleRate() const
    {
        auto sr = engine.getDeviceManager().getSampleRate();
        return sr > 0 ? sr : 48000.0;
    }

    double SessionController::renderSampleRate() const
    {
        // Bounces and freezes follow the interface (44.1/48/96 kHz), except for headset-mode
        // Bluetooth devices (AirPods with their mic on run at 8-24 kHz): those render at 48 kHz.
        auto sr = sampleRate();
        return sr >= 44100.0 ? sr : 48000.0;
    }

    int SessionController::latencySamples (te::Plugin& p) const
    {
        return roundToInt (p.getLatencySeconds() * sampleRate());
    }

    int SessionController::totalLatencySamples (Target t)
    {
        return chainLatencySamples (t == Target::master ? nullptr : getSelected());
    }

    //==========================================================================
    String SessionController::runRoundTripCheck (bool& allPassed)
    {
        allPassed = true;
        StringArray report;
        auto tmp = paths::scratchDir().getChildFile ("RoundTrip.kdp");

        String error;
        if (! writeTo (tmp, error))
        {
            allPassed = false;
            return "FAIL  " + error;
        }

        std::unique_ptr<te::Edit> copy;
        {
            CrashJournal::Scope journal ({}, "a plugin in the reloaded session", "the save/recall check");
            copy = te::loadEditFromFile (engine, tmp);

            // Let the reloaded plugins be prepared and process audio, as they would in a real session,
            // so settings they apply on the audio thread are in place before we compare.
            if (copy != nullptr)
            {
                copy->getTransport().ensureContextAllocated();
                MessageManager::getInstance()->runDispatchLoopUntil (1500);
            }
        }

        if (copy == nullptr)
        {
            allPassed = false;
            return "FAIL  The saved session couldn't be loaded back.";
        }

        auto original = te::getAllPlugins (*edit, false);
        auto reloaded = te::getAllPlugins (*copy, false);
        int checked = 0;

        for (auto p : original)
        {
            auto* a = dynamic_cast<te::ExternalPlugin*> (p);
            if (a == nullptr)
                continue;

            ++checked;
            te::ExternalPlugin* b = nullptr;
            for (auto q : reloaded)
                if (q->itemID == a->itemID)
                    b = dynamic_cast<te::ExternalPlugin*> (q);

            auto label = a->getName() + " (" + naming::formatLabel (a->desc.pluginFormatName) + ")";

            if (b == nullptr || b->getAudioPluginInstance() == nullptr)
            {
                allPassed = false;
                report.add ("FAIL  " + label + ": didn't load in the reloaded session"
                            + (b != nullptr && b->getLoadError().isNotEmpty() ? ": " + b->getLoadError() : String()));
                continue;
            }

            auto* ia = a->getAudioPluginInstance();
            if (ia == nullptr)
            {
                report.add ("SKIP  " + label + ": not loaded in this session either");
                continue;
            }

            auto& pa = ia->getParameters();
            auto& pb = b->getAudioPluginInstance()->getParameters();
            int compared = 0, matched = 0;
            StringArray differing;

            for (int i = 0; i < jmin (pa.size(), pb.size()); ++i)
            {
                if (! pa[i]->isAutomatable())
                    continue;

                ++compared;
                if (std::abs (pa[i]->getValue() - pb[i]->getValue()) <= 0.001f)
                    ++matched;
                else if (differing.size() < 3)
                    differing.add (pa[i]->getName (32));
            }

            a->flushPluginStateToValueTree();
            b->flushPluginStateToValueTree();
            auto sameBlob = a->state[te::IDs::state].toString() == b->state[te::IDs::state].toString();

            // A readout may differ when the plugin snapped a value to its own steps; if its saved
            // state is byte-identical, both copies are running exactly the same settings.
            auto ok = (matched == compared || sameBlob) && pa.size() == pb.size();
            if (! ok)
                allPassed = false;

            report.add (String (ok ? "PASS  " : "FAIL  ") + label + ": " + String (matched) + "/" + String (compared)
                        + " parameters recalled"
                        + (differing.isEmpty() ? String() : " (differs: " + differing.joinIntoString (", ") + ")")
                        + (sameBlob ? ", state data identical" : ", state data re-encoded (normal for some plugins)"));
        }

        auto trackCount = te::getAudioTracks (*edit).size();
        auto trackCountCopy = te::getAudioTracks (*copy).size();
        if (trackCount != trackCountCopy)
        {
            allPassed = false;
            report.add ("FAIL  Track count changed: " + String (trackCount) + " -> " + String (trackCountCopy));
        }

        copy.reset();
        tmp.deleteFile();

        if (checked == 0)
            report.add ("Nothing to check yet: add plugins to the track or master first.");

        return report.joinIntoString ("\n");
    }

    //==========================================================================
    bool SessionController::writeTestSignal (const File& f, double sr)
    {
        // 16 seconds: noise burst, sweep, a sung-like tone with vibrato, transients,
        // with gaps between so reverb and delay tails are easy to hear.
        const int n = (int) (sr * 16.0);
        AudioBuffer<float> buf (2, n);
        buf.clear();
        Random rng (7);
        float pink = 0;

        auto seconds = [sr] (double s) { return (int) (s * sr); };

        for (int i = seconds (0.0); i < seconds (2.0); ++i)
        {
            pink = 0.97f * pink + 0.03f * (rng.nextFloat() * 2 - 1);
            auto v = 0.9f * pink + 0.05f * (rng.nextFloat() * 2 - 1);
            buf.setSample (0, i, v);
            buf.setSample (1, i, v);
        }

        double phase = 0;
        for (int i = seconds (3.0); i < seconds (5.0); ++i)
        {
            auto t = (i - seconds (3.0)) / (2.0 * sr);
            auto freq = 50.0 * std::pow (300.0, t);           // 50 Hz -> 15 kHz
            phase += MathConstants<double>::twoPi * freq / sr;
            auto v = (float) (0.25 * std::sin (phase));
            buf.setSample (0, i, v);
            buf.setSample (1, i, v);
        }

        phase = 0;
        for (int i = seconds (6.0); i < seconds (9.0); ++i)
        {
            auto t = (i - seconds (6.0)) / sr;
            auto freq = 220.0 * (1.0 + 0.012 * std::sin (MathConstants<double>::twoPi * 5.5 * t));
            phase += MathConstants<double>::twoPi * freq / sr;
            auto env = jmin (1.0, t * 8.0) * jmin (1.0, (3.0 - t) * 4.0);
            double v = 0;
            for (int h = 1; h <= 8; ++h)
                v += std::sin (phase * h) / (h * h * 0.8);
            buf.setSample (0, i, (float) (0.22 * env * v));
            buf.setSample (1, i, (float) (0.22 * env * v));
        }

        for (int hit = 0; hit < 12; ++hit)
        {
            auto start = seconds (10.5 + hit * 0.25);
            for (int j = 0; j < seconds (0.12); ++j)
            {
                auto env = std::exp (-j / (sr * 0.025));
                auto v = (float) (0.6 * env * (rng.nextFloat() * 2 - 1));
                buf.setSample (0, start + j, v);
                buf.setSample (1, start + j, v * 0.8f);
            }
        }

        f.deleteFile();
        WavAudioFormat wav;
        std::unique_ptr<OutputStream> out (f.createOutputStream().release());
        if (out == nullptr)
            return false;

        std::unique_ptr<AudioFormatWriter> writer (wav.createWriterFor (out.get(), sr, 2, 24, {}, 0));
        if (writer == nullptr)
            return false;

        out.release();
        return writer->writeFromAudioSampleBuffer (buf, 0, n);
    }
}

namespace mixchive
{
    void SessionController::ensureMasterGuard()
    {
        // Guard, then the master meter, both after the master fader (engine patch), so the meter
        // shows what you hear and the limiter catches the fader too.
        auto& list = edit->getMasterPluginList();
        if (list.getPluginsOfType<MasterGuardPlugin>().isEmpty())
            list.insertPlugin (edit->getPluginCache().createNewPlugin (MasterGuardPlugin::xmlTypeName, {}), -1, nullptr);

        for (auto m : list.getPluginsOfType<te::LevelMeterPlugin>())
        {
            m->state.setProperty ("mixchivePostFader", true, nullptr);
            auto plugins = list.getPlugins();
            if (auto guard = masterGuard(); guard != nullptr && plugins.indexOf (m) < plugins.indexOf (guard))
            {
                te::Plugin::Ptr keep (m);
                m->removeFromParent();
                list.insertPlugin (keep, -1, nullptr);
            }
        }
    }

    MasterGuardPlugin* SessionController::masterGuard()
    {
        if (edit == nullptr) return nullptr;
        auto guards = edit->getMasterPluginList().getPluginsOfType<MasterGuardPlugin>();
        return guards.isEmpty() ? nullptr : guards.getFirst();
    }

    PianoSynthPlugin* SessionController::findPianoSynth (te::AudioTrack& track)
    {
        auto synths = track.pluginList.getPluginsOfType<PianoSynthPlugin>();
        return synths.isEmpty() ? nullptr : synths.getFirst();
    }

    PianoSynthPlugin* SessionController::ensurePianoSynth (te::AudioTrack& track)
    {
        if (auto* existing = findPianoSynth (track))
            return existing;

        // If the track already has another synth (e.g. KRD - Synth or a VST3 instrument), don't stack ours in front of it.
        for (auto p : track.pluginList.getPlugins())
            if (p != nullptr && p->isSynth())
                return nullptr;

        auto plugin = edit->getPluginCache().createNewPlugin (PianoSynthPlugin::xmlTypeName, {});
        if (plugin == nullptr) return nullptr;
        track.pluginList.insertPlugin (plugin, 0, nullptr);
        return dynamic_cast<PianoSynthPlugin*> (plugin.get());
    }

    te::Plugin* SessionController::findTrackSynth (te::AudioTrack& track)
    {
        te::Plugin* fallback = nullptr;
        for (auto p : track.pluginList.getPlugins())
        {
            if (p == nullptr || ! p->isSynth()) continue;
            if (dynamic_cast<PianoSynthPlugin*> (p) != nullptr)
                fallback = p;
            else
                return p;
        }
        return fallback;
    }

    te::Plugin::Ptr SessionController::ensureTrackSynth (te::AudioTrack& track)
    {
        if (auto* existing = findTrackSynth (track))
            return te::Plugin::Ptr (existing);

        // Prefer KORD's built-in KRD - Synth plugin so Piano Mode has full controls & presets right away.
        for (auto& info : kord::allPlugins())
        {
            if (info.id == "synth")
            {
                auto desc = kord::describe (info);
                auto plugin = edit->getPluginCache().createNewPlugin (te::ExternalPlugin::xmlTypeName, desc);
                if (auto* ext = dynamic_cast<te::ExternalPlugin*> (plugin.get()))
                {
                    if (ext->getAudioPluginInstance() != nullptr)
                    {
                        track.pluginList.insertPlugin (plugin, insertPositionFor (&track, 0), nullptr);
                        ensureStages (&track);
                        return plugin;
                    }
                }
                break;
            }
        }

        if (auto* preview = ensurePianoSynth (track))
            return te::Plugin::Ptr (preview);
        return {};
    }

    te::Plugin::Ptr SessionController::setTrackSynth (te::AudioTrack& track, const PluginDescription& desc, String& error)
    {
        beginAction ("Set synth to " + desc.name);
        te::Plugin::Array existingSynths;
        for (auto p : track.pluginList.getPlugins())
            if (p != nullptr && p->isSynth())
                existingSynths.add (p);

        for (auto p : existingSynths)
            deleteInsert (*p);

        auto added = addPluginTo (desc, &track, 0, error);
        if (added == nullptr && ! existingSynths.isEmpty())
            ensureTrackSynth (track);
        return added;
    }

    te::MidiClip::Ptr SessionController::addMidiClip (te::AudioTrack& track, double startSeconds, double lengthSeconds, const String& name)
    {
        beginAction ("Add MIDI clip");
        auto start = jmax (0.0, startSeconds);
        auto len = jmax (0.1, lengthSeconds);
        auto clipName = name.isNotEmpty() ? name : track.getName() + " MIDI";
        auto clip = track.insertMIDIClip (clipName,
                                          { te::TimePosition::fromSeconds (start), te::TimePosition::fromSeconds (start + len) },
                                          nullptr);
        if (clip != nullptr)
        {
            ensureTrackSynth (track);
            notifyChanged();
        }
        return clip;
    }

    te::MidiClip::Ptr SessionController::getOrCreateMidiClip (te::AudioTrack& track)
    {
        for (auto* c : track.getClips())
            if (auto* m = dynamic_cast<te::MidiClip*> (c))
            {
                ensureTrackSynth (track);
                return te::MidiClip::Ptr (m);
            }

        auto barSec = 4.0 * 60.0 / jmax (20.0, getBpm());
        return addMidiClip (track, 0.0, barSec * 4.0);
    }

    Array<te::MidiClip*> SessionController::getAllMidiClips()
    {
        Array<te::MidiClip*> out;
        for (auto* t : getTracks())
            for (auto* c : t->getClips())
                if (auto* m = dynamic_cast<te::MidiClip*> (c))
                    out.add (m);
        return out;
    }
}
