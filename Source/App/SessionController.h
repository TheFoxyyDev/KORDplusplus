#pragma once

#include "PluginCatalog.h"

namespace mixchive
{
    class PianoSynthPlugin;
    // Owns the open session (a Tracktion Edit) and everything about saving it:
    // explicit saves, autosave every minute, and a versioned backup of the
    // previous file each time you save.
    //
    // New sessions use the vocal template: Instrumental, Main Vocal 1-2, Double 1-2
    // and Adlib 1-2, each group routed through its own mixing bus into the master.
    class SessionController : public juce::ChangeBroadcaster,
                              private juce::Timer
    {
    public:
        enum class Target { track, master };

        // sessionFolder: where untitled sessions live (tests pass a temporary folder).
        // startBlank: begin with an empty session instead of building the template (the app does this at
        // launch, then lets you pick a template on the start screen).
        SessionController (te::Engine&, PluginCatalog&, juce::File sessionFolder = {}, bool startBlank = false);
        ~SessionController() override;

        // New session: nullopt = your default template (or the built-in one), File() = built-in vocal template,
        // or a specific template file.
        void newSession (std::optional<juce::File> templateToUse = std::nullopt);
        void newBlankSession();   // just the REC track and one empty track
        // Untitled work is never thrown away by a new session: it's kept in "Untitled Session/Unsaved"
        // (newest first here), and the start screen offers the newest one.
        juce::Array<juce::File> listUnsaved() const;
        bool openSession (const juce::File&, juce::String& error);
        bool save (juce::String& error);
        // copyAudioIn: copy every audio file the session uses into "<session folder>/Audio Files"
        // (files already inside the session's folder stay where they are), so the folder is complete.
        // Renames the session file and its Backups folder. The project folder keeps its name: recordings and
        // backups are found by their full path.
        bool renameSession (const juce::String& name, juce::String& error);
        bool saveAs (const juce::File&, juce::String& error, bool copyAudioIn = false);
        // Where "Save as" puts a session you named "My Song.kdp": in its own project folder,
        // ".../My Song/My Song.kdp" (unless you already picked a folder called "My Song").
        static juce::File projectFileFor (const juce::File& chosen);
        // KORD project files are .kdp. Sessions from before (.mixchive) still open and save as they are.
        static juce::String projectWildcard()                         { return "*.kdp;*.mixchive"; }
        static bool isProjectFile (const juce::File& f)               { return f.hasFileExtension ("kdp;mixchive"); }
        static juce::File asProjectFile (const juce::File& f)         { return f.hasFileExtension ("mixchive") ? f : f.withFileExtension ("kdp"); }

        juce::File getFile() const                { return projectFile; }
        bool isUntitled() const                   { return untitled; }
        bool hasUnsavedChanges() const;
        juce::File autosaveFileFor (const juce::File&) const;
        juce::File backupsFolderFor (const juce::File&) const;

        //== Version history ======================================================
        // Every save keeps the previous file; every 10 minutes of changes a snapshot is taken;
        // the autosave holds the last minute. Restoring first keeps what's there now.
        struct Version
        {
            juce::File file;
            juce::Time time;
            enum class Kind { saved, snapshot, beforeRestore, autosave, branch } kind = Kind::saved;
            juce::String branchName;   // for branches
        };
        juce::Array<Version> listVersions() const;          // newest first
        bool restoreVersion (const juce::File&, juce::String& error);
        bool openVersionAsCopy (const juce::File&, juce::String& error);
        bool takeSnapshot (const juce::String& suffix = "(auto)");   // false when nothing changed

        //== Mix Time Machine =====================================================
        // The mix of a version (faders, pans, mutes, inserts with their settings and trims, sends),
        // read straight from its file without loading any plugins.
        struct MixInsert
        {
            juce::String id, name, type;
            juce::int64 hash = 0;      // the plugin's settings
            bool enabled = true;
            float inTrim = 0, outTrim = 0;
            juce::ValueTree state;
        };
        struct MixChannel
        {
            juce::String id, name;     // id "master" for the master
            float volumeDb = 0, pan = 0;
            bool mute = false, solo = false;
            std::vector<MixInsert> inserts;
            std::map<int, float> sends;   // bus -> dB
        };
        using MixState = std::vector<MixChannel>;
        static MixState readMix (const juce::File&);
        static MixState readMix (const juce::ValueTree& editState);
        MixState currentMix();

        // Plain-language changes from one mix to another ("Main Vocal 1: CLA-2A settings changed").
        // channelFilter: only these channel ids (empty = all).
        juce::StringArray describeChanges (const MixState& from, const MixState& to, const juce::StringArray& channelFilter = {});

        // Puts a version's mix onto these channels (empty = every channel in both), as one undo step.
        // Plugins that are still the same plugin only get their settings changed (fast enough to A/B);
        // a different chain is rebuilt. Audio, clips and automation are left alone.
        bool applyMix (const juce::File& version, const juce::StringArray& channelIds, juce::String& error);
        bool writeCheckpoint (const juce::File& f, juce::String& error) { flushForWrite(); return writeTo (f, error); }

        // Branches: a named version you can switch to and back from (audio is shared, nothing is duplicated).
        bool makeBranch (const juce::String& name, juce::String& error);

        // Low end of a version: renders its mix for `range` and measures the bands (dBFS RMS).
        struct LowEnd { float sub = -100, bass = -100, lowMid = -100, total = -100; };
        std::optional<LowEnd> lowEndOfVersion (const juce::File& version, te::TimeRange range, juce::String& error);

        te::Edit& getEdit()                       { return *edit; }

        //== Tracks and buses: every playlist row is one mixer channel ===========
        juce::Array<te::AudioTrack*> getTracks();          // audio tracks, in playlist order
        juce::Array<te::Track*> getMixerTracks();          // audio tracks + buses, in playlist order
        juce::Array<te::FolderTrack*> getBuses();
        bool isBus (te::Track&) const;
        te::Track* getSelected();                          // selected track or bus
        te::AudioTrack* getTrack();                        // selected audio track (or the first)
        void selectTrack (te::Track*);
        bool isSelected (te::Track&);
        te::AudioTrack* addTrack (const juce::String& name = {}, te::FolderTrack* bus = nullptr);
        te::FolderTrack* addBus (const juce::String& name, juce::Colour);
        void deleteTrack (te::Track*);
        // Moving tracks and buses around (one undo step). A track at the top level plays straight
        // into the master; one inside a bus goes through that bus.
        enum class Placement { before, after, intoStart, intoEnd };
        bool moveTrack (te::Track& track, te::Track& target, Placement);

        // The last plugin or mixer control you moved by hand (FL's "last tweaked"), or null.
        te::AutomatableParameter::Ptr getLastTweaked();
        juce::String describeParameter (te::AutomatableParameter&);   // "Pro-Q 3: Band 1 Gain on Main Vocal 1"
        void noteTweaked (te::AutomatableParameter&);                  // also called by tests
        bool routeToMaster (te::Track& track);                 // take it out of its bus, keep it next to it
        bool routeToBus (te::Track& track, te::FolderTrack& bus);
        bool renderMasterTo (const juce::File& wav)   { return renderTracks (getMixerTracks(), true, true, wav, 24); }   // whole song, as you hear it
        // Part of the song, as you hear it, cut exactly at both ends (for a reel's sound).
        bool renderPart (const juce::File& wav, te::TimeRange part)   { return renderTracks (te::getAllTracks (*edit), true, true, wav, 24, part, false); }
        juce::String outputNameFor (te::Track*);            // "LEAD VOCALS", "Master"...
        bool isCollapsed (te::Track&) const;
        void setCollapsed (te::Track&, bool);
        bool addAudioFile (const juce::File&, te::AudioTrack* trackOrNullForNew, double startSeconds, juce::String& error,
                           te::FolderTrack* busForNewTrack = nullptr);
        te::MidiClip::Ptr addMidiClip (te::AudioTrack&, double startSeconds, double lengthSeconds, const juce::String& name = {});
        te::MidiClip::Ptr getOrCreateMidiClip (te::AudioTrack&);
        juce::Array<te::MidiClip*> getAllMidiClips();
        PianoSynthPlugin* findPianoSynth (te::AudioTrack&);
        PianoSynthPlugin* ensurePianoSynth (te::AudioTrack&);
        te::Plugin* findTrackSynth (te::AudioTrack&);
        te::Plugin::Ptr ensureTrackSynth (te::AudioTrack&);
        te::Plugin::Ptr setTrackSynth (te::AudioTrack&, const juce::PluginDescription&, juce::String& error);
        double getBpm();
        void setBpm (double);
        void notifyChanged()                              { updateAllCrossfades(); sendChangeMessage(); }

        //== Automatic crossfades (overlaps: equal-power across the overlap; touching: 5 ms) ==
        void updateCrossfades (te::AudioTrack&);
        void updateAllCrossfades();

        //== Key of the song (detected from the beat, or set by hand) ===============
        juce::String getKeyName();                 // "F minor", or empty
        int getKeyRoot();                          // 0 = C ... 11 = B, -1 if unknown
        bool isMinorKey();
        void setKey (int root, bool minor);
        static std::pair<int, bool> detectKey (const juce::File&);   // root -1 if unclear

        //== Lyrics: the song's text, each line optionally pinned to a time in the song ===
        juce::String getLyrics();
        void setLyrics (const juce::String&);                 // keeps the pins of lines whose text didn't change
        juce::StringArray getLyricLines();
        std::vector<double> getLyricPins();                   // seconds per line, -1 = not pinned
        void pinLyricLine (int line, double seconds);         // -1 unpins
        int pinNextLyricLine (double seconds);                // tap-along: the next unpinned line with text; returns it or -1
        void clearLyricPins();
        int lyricLineAt (double seconds);                     // the line being sung at that time, or -1
        juce::String barLabel (double seconds);               // "17.3" (bar.beat)
        void setLyricPins (const std::vector<double>&);       // undoable; used when sections move

        //== Markers and arrangement sections =====================================
        // A marker starts a section ("Intro", "Verse 1", "Hook") that runs to the next marker
        // (or the end of the song). A section can be copied, moved or deleted with everything in
        // it: the audio on every track, automation, lyric pins and the markers themselves.
        struct Marker { double time = 0.0; juce::String name; };
        std::vector<Marker> getMarkers();                     // sorted by time
        int addMarker (double seconds, juce::String name = {});   // returns its index
        void renameMarker (int index, const juce::String&);
        void moveMarker (int index, double seconds);
        void removeMarker (int index);
        int sectionAt (double seconds);                       // marker index, -1 before the first marker
        te::TimeRange sectionRange (int index);
        // Playing past the last clip (nothing left to hear): back to 1.1.1 and on. Not while looping or
        // recording. Call it often; true when it jumped.
        bool wrapAtSongEnd();
        juce::uint32 lastWrap = 0;
        double songEnd();                                     // end of the last clip, rounded up to a bar
        juce::Array<double> sectionBoundaries();              // where a section can go: every marker + the song end
        bool copySection (int index, double destination, juce::String& message);   // inserts a copy there
        bool moveSection (int index, double destination, juce::String& message);
        bool deleteSection (int index, juce::String& message);                     // and closes the gap
        static juce::String suggestSectionName (int existingCount);

        //== Undo ================================================================
        void beginAction (const juce::String& name = "Edit");   // call at the start of each user gesture
        juce::StringArray getUndoHistory() const;      // most recent first
        juce::StringArray getRedoHistory() const;
        void undoSteps (int n);
        void redoSteps (int n);
        bool undo();
        bool redo();
        bool canUndo() const;
        bool canRedo() const;

        //== Clip editing ========================================================
        // A clip put on top of others replaces them there: what lies under it is cut away (same track, same
        // take lane). Clips in the list never cut each other. Part of the action that placed them.
        void cutUnder (const juce::Array<te::Clip::Ptr>& placed);
        // Copy and paste clips: "at" is where the first one starts; the rest keep their distance. Click another
        // track after copying to paste there (several tracks move along together).
        int copyClips (const juce::Array<te::Clip::Ptr>&);
        juce::Array<te::Clip::Ptr> pasteClips (double at, juce::String& error);
        static bool hasCopiedClips();
        static void forgetCopiedClips();
        void trimClipStart (te::Clip&, double newStartSeconds);   // audio stays in place
        void trimClipEnd (te::Clip&, double newEndSeconds);
        void setClipFade (te::Clip&, bool fadeIn, double seconds);
        void setClipFadeBend (te::Clip&, bool fadeIn, float midGain);   // level halfway the fade, 0.02..0.98
        void setClipGain (te::Clip&, float dB);
        te::Clip::Ptr splitClip (te::Clip&, double atSeconds);   // returns the right-hand part
        te::Clip::Ptr duplicateClip (te::Clip&, double atSeconds = -1.0);  // -1: right after it
        static double maxClipEnd (te::Clip&);
        static double minClipStart (te::Clip&);

        //== Sends and returns =====================================================
        juce::Array<te::AudioTrack*> getReturns();
        bool isReturn (te::Track&);
        int returnBusFor (te::Track&);
        te::AudioTrack* addReturn (const juce::String& name, const juce::PluginDescription* effectOrNull);
        juce::Array<te::AuxSendPlugin*> getSends (te::Track*);
        te::AuxSendPlugin* addSend (te::Track*, int bus, float dB = -12.0f, bool newUndoStep = true);   // null if it would loop
        // Sends in a row: one effect's return plays into the next one's (delay into reverb), on top of
        // what the tracks send there themselves. Returns are shared, so this counts for every track.
        bool returnFeeds (int fromBus, int toBus);
        void putSendBefore (te::Track&, te::AuxSendPlugin& first, te::AuxSendPlugin& second);   // reorders, and first feeds second
        void separateSends (int busA, int busB);   // side by side again
        juce::String busName (int bus);

        //== Insert trim + clip indicators (a GainStagePlugin before and after each insert) ==
        class GainStagePlugin* stageFor (te::Plugin& insert, bool input);
        float getTrimDb (te::Plugin& insert, bool input);
        void setTrimDb (te::Plugin& insert, bool input, float dB);
        bool isClipping (te::Plugin& insert);
        void resetClip (te::Plugin& insert);
        void ensureStages (te::Track*);
        void ensureAllStages();

        //== Freeze / commit ========================================================
        bool isFrozen (te::AudioTrack&);
        void setFrozen (te::AudioTrack&, bool);
        bool commitTrack (te::AudioTrack&, juce::String& error);
        static bool isFreezeClip (te::Clip&);

        //== Chain presets and template =============================================
        static juce::File chainsFolder();
        bool saveChainPreset (te::Track*, const juce::String& name, juce::String& error);
        bool loadChainPreset (te::Track*, const juce::File&, juce::String& error);
        // A built-in vocal chain (KRD plugins only) on a track: replaces its plugins in one undo step,
        // tunes Autotune to the song's key, sets the fader, and sends to KRD REVERB / KRD DELAY
        // returns (made on first use). Returns how many plugins were added.
        int applyVocalChain (te::Track*, int chainIndex, juce::String& message);
        //== Templates: any project can become a template (tracks, buses, returns, plugins, sends,
        //   fader/pan settings; no audio, automation or key) =========================
        static juce::File templatesFolder();
        static juce::Array<juce::File> listTemplates();        // every kind
        static juce::File defaultTemplate();                   // File() = a built-in (see defaultBuiltIn)
        static void setDefaultTemplate (const juce::File&);    // File() = built-in vocal template
        bool saveAsTemplate (const juce::String& name, bool makeDefault, juce::String& error, int kind = 0);

        // Template kinds, each in its own folder: Templates/Recording, Templates/Mixing, Templates/Mastering.
        // (Older templates in the Templates folder itself count as Recording.)
        enum TemplateKind { recordingTemplate = 0, mixingTemplate = 1, masteringTemplate = 2 };
        static juce::String templateKindName (int kind);       // "Recording", "Mixing", "Mastering"
        static juce::File templatesFolder (int kind);
        static juce::Array<juce::File> listTemplates (int kind);
        static int templateKindOf (const juce::File&);
        // Built-in templates, one per kind: 0 vocal recording session, 1 mixing session with KRD vocal
        // chains, 2 mastering session with a KRD master chain.
        static juce::String builtInName (int kind);
        static juce::String builtInDescription (int kind);
        void newBuiltInSession (int kind);
        static void setDefaultBuiltIn (int kind);
        static int defaultBuiltIn();                           // the built-in new sessions use (when no file is default)
        // Favourite templates (listed first, with a star). Built-ins are File() with their kind.
        static bool isFavouriteTemplate (const juce::File&, int kind);
        static void setFavouriteTemplate (const juce::File&, int kind, bool);
        // Takes a return (by name) out of a template file: its track, every send to it and its bus name.
        // Returns how many tracks were removed (0 = the template didn't have it).
        static int removeReturnFromTemplateFile (const juce::File&, const juce::String& returnName, juce::String& error);

        // Editing a template: it opens like a new session, and saving writes the template back
        // (tracks, buses, plugins, sends, levels; never audio or automation).
        void editTemplate (const juce::File& templateFile);
        void customizeBuiltIn (int kind, const juce::File& newTemplateFile);   // a built-in, saved as your own
        juce::File getEditingTemplate() const                 { return editingTemplate; }
        bool saveEditedTemplate (juce::String& error);
        void stopEditingTemplate()                            { editingTemplate = juce::File(); }

        //== Recording ===============================================================
        juce::StringArray getInputNames();                  // every input of the interface (opened only when used)
        juce::String getInputFor (te::AudioTrack&);
        void setInputFor (te::AudioTrack&, const juce::String& inputName);
        bool isArmed (te::AudioTrack&);
        void setArmed (te::AudioTrack&, bool);
        // Hearing your input through the track (its plugins, fader and the master):
        // auto = while the track is armed (the default, like most DAWs), on = always, off = never
        // (e.g. when you listen through the interface's own Direct Monitor instead).
        enum class Monitor { automatic, on, off };
        Monitor getMonitor (te::AudioTrack&);
        void setMonitor (te::AudioTrack&, Monitor);
        bool isMonitoring (te::AudioTrack&);                  // you hear the input right now
        void setMonitoring (te::AudioTrack&, bool);           // on / off
        bool isRecording() const;

        //== REC track: every take lands here first, live; then you send it to its track ==
        te::AudioTrack* getRecTrack();
        bool isRecTrack (te::Track&);
        void ensureRecTrack();      // on opening a session: REC is there, unless you removed it from this one
        te::AudioTrack* addRecTrack();   // bring REC back (or the one that's there)
        te::LevelMeasurer* inputMeterFor (te::AudioTrack&);
        static juce::Array<juce::File> takeFiles (te::Clip&);      // loop-recording takes, in order
        te::Clip::Ptr sendClipTo (te::Clip&, te::AudioTrack& target);              // moves, keeps timing
        te::Clip::Ptr sendTakeTo (te::Clip& recClip, int takeIndex, te::AudioTrack& target);
        void chooseTake (te::Clip&, int takeIndex);
        // Swipe comping: from..to (seconds) plays takeIndex; cuts get 10 ms crossfades, and neighbours
        // that play the same take join up again. Every piece keeps all the takes.
        void compTakeRange (te::Clip& anyPieceOfTheRecording, int takeIndex, double from, double to);
        juce::Array<te::Clip*> compPieces (te::Clip& anyPiece);              // in time order
        void sendCompTo (te::Clip& anyPiece, te::AudioTrack& target);        // moves every piece (with its takes)
        static int currentTakeIndex (te::Clip&);
        // A piece of one take (from..to, song seconds) as a new clip on a track at `at` (one undo step).
        // The REC recording is left as it is, so you can keep cutting pieces from it.
        te::Clip::Ptr placeTakePiece (te::Clip& recClip, int takeIndex, double from, double to, te::AudioTrack& target, double at);
        int flipTake (te::Clip&, int direction);   // next/previous take on this piece; returns the new index

        // Take lanes as real clips: after loop recording, every pass becomes its own clip on the REC
        // track, drawn on its own lane under REC. The newest plays, the others are muted. They move,
        // cut, trim and mute like any clip. -1 = an ordinary clip.
        static int takeLaneOf (const te::Clip&);
        void setTakeLane (te::Clip&, int lane);
        int explodeTakes (te::Clip& loopClip);                          // returns how many lanes it made
        int flipLaneTakeAt (te::AudioTrack&, double seconds, int direction);   // unmutes the next lane there; -1 if none
        int toggleClipMute (const juce::Array<te::Clip::Ptr>&);           // returns how many are muted now

        // ---- Take tools (TakeTools.cpp) ----
        juce::Array<te::Clip*> laneClips (te::AudioTrack&, int lane = -1);   // -1: every lane
        void compLaneRange (te::AudioTrack&, int lane, double from, double to, bool newUndoStep = true);
        void useLane (te::AudioTrack&, int lane);                  // this whole take plays, the others are muted where it is
        void setLaneMuted (te::AudioTrack&, int lane, bool muted);
        bool isLaneMuted (te::AudioTrack&, int lane);              // every clip on it muted
        void soloLane (te::AudioTrack&, int lane);                 // hear only this lane; again (or another lane) to change
        int soloedLane (te::AudioTrack&) const;
        juce::String laneName (te::AudioTrack&, int lane) const;
        void setLaneName (te::AudioTrack&, int lane, const juce::String&);
        juce::Array<double> phraseSplitPoints (te::AudioTrack&);
        int splitTakesAtPhrases (te::AudioTrack&);                 // returns how many lines

        struct LineScore { double from = 0, to = 0; int lane = -1; float total = 0, pitch = 0, timing = 0, level = 0, clean = 0; bool silent = false; };
        juce::Array<LineScore> scoreTakes (te::AudioTrack&);
        int suggestComp (te::AudioTrack&, juce::String& summary); // best take per line; returns lines comped

        void startShootout (te::AudioTrack&);
        void stopShootout (bool keep);
        bool isShootoutRunning() const { return shootout != nullptr; }

        te::Clip::Ptr flattenComp (te::AudioTrack& rec, te::AudioTrack& target, bool clearLanes, juce::String& error);
        int deleteUnusedTakes (te::AudioTrack&, juce::String& summary);
        juce::File trashFolder() const;
        int trashFileCount (juce::int64* bytes = nullptr) const;
        bool emptyTrash();
        void setTakesCollapsed (te::AudioTrack&, bool);
        bool areTakesCollapsed (te::AudioTrack&) const;
        void setTakeLaneHeight (te::AudioTrack&, int);
        int takeLaneHeight (te::AudioTrack&) const;

        // ---- Vocal tools (VocalTools.cpp) ----
        // Where there's sound in a clip (edit times): quiet gaps shorter than minGap are kept, each range padded.
        std::vector<std::pair<double, double>> soundRanges (te::Clip&, double minGap, double pad);
        int stripSilence (const juce::Array<te::Clip::Ptr>&, juce::String& summary);         // big gaps only, roomy
        int rideClipGain (const juce::Array<te::Clip::Ptr>&, juce::String& summary);         // even out phrases
        // Tempo and key of audio clips (SoundTouch, so the sound keeps its pitch / speed).
        // followTempo: the clip plays at the session tempo, stretched from originalBpm.
        void setClipTempo (const juce::Array<te::Clip::Ptr>&, bool followTempo, double originalBpm);
        void setClipTranspose (const juce::Array<te::Clip::Ptr>&, float semitones);
        static double clipOriginalBpm (te::Clip&);   // what follow-tempo stretches from (0 if not set)
        static bool clipFollowsTempo (te::Clip&);
        int spreadAdlibs (te::Clip&, juce::String& summary);                                 // over the Adlib tracks
        enum class VoiceCopy { doubleTrack, thirdUp, fifthUp, thirdDown };
        void makeVoiceCopy (te::Clip&, VoiceCopy, std::function<void (const juce::String&)> done);   // runs in the background
        static float diatonicShift (float midi, int keyRoot, bool minor, int steps);       // semitones to the scale note `steps` up/down
        int alignToLead (te::Clip& dub, te::AudioTrack& lead, juce::String& summary);
        te::AudioTrack* findLeadTrack (te::AudioTrack* notThis);

        //== Vocal in the mix (VocalSense.cpp) =========================================
        // The lead vocal (a LEAD bus, or tracks called Main Vocal / Lead) against everything else,
        // in the voice's range. ratioDb > 0: the vocal is louder there than the rest.
        struct VocalReading { bool valid = false, hasLead = false, vocalPresent = false; float vocalDb = -120, restDb = -120, ratioDb = 0; juce::String source; };
        void ensureVocalSense();          // puts the hidden measuring points in place (no undo)
        VocalReading readVocalSense();
        juce::Array<te::Track*> leadVocalSources();

        struct TimelineNote { double time = 0; juce::String text; };
        std::vector<TimelineNote> getNotes();
        void addNote (double seconds, const juce::String&);
        void editNote (int index, const juce::String&);
        void removeNote (int index);

        struct CheckItem { juce::String key, text; bool done = false, automatic = false, overridden = false; };
        std::vector<CheckItem> checklist();
        void setCheckState (const juce::String& key, int state);   // -1 automatic again, 0 not done, 1 done, 2 hidden
        void addCheckItem (const juce::String& text);
        void removeCheckItem (const juce::String& key);

        //== Tempo detection and quick bounce ==========================================
        void detectTempoAsync (const juce::File& beat, bool wantTempo = true, bool wantKey = true);
        // A beat dropped into a session: the clip is named after the song (from the file name), the
        // tempo and key come from the name when the producer wrote them (else they're detected),
        // and leading silence is trimmed so the beat starts on bar 1. Returns what was done.
        juce::String setUpBeat (te::Clip&, const juce::File&);
        bool bounceMix (juce::File& result, juce::String& error);

        struct BounceOptions
        {
            bool mix = true, stemsMixed = false, stemsDry = false, busStems = false;
            enum class Format { wav24, wav32, mp3_320, mp3_192, aac256, wav16 } format = Format::wav24;
            juce::Array<Format> also;   // more formats of the same render (one per file type)
            juce::String name;          // the mix's file name without extension; empty: "<session> - Mix"
            double sampleRate = 0;      // 0: the session's own
            te::TimeRange range;        // empty: the whole song. Else only this part (the ruler selection).
            bool ringOut = false;       // with a range: keep 3 s after it for reverb and delay tails
        };
        struct BounceResult { juce::File folder; juce::StringArray files, problems; };
        BounceResult bounce (const BounceOptions&, std::function<void (const juce::String&)> progress);
        juce::String bounceName (te::TimeRange part);   // "My Song", or "My Song (bar 5-9)"
        static juce::File lameExecutable();     // bundled MP3 encoder, if built (scripts/build-lame.sh)
        std::function<void (const juce::String&)> onMessage;      // status messages from background work
        std::function<void()> onBeforeSessionChange;               // e.g. close pitch editor windows
        void startRecording();             // honours count-in, pre-roll and punch
        void finishTakes();                // tidies up after a recording ends, however it was stopped

        // While loop recording: which pass is being recorded, and the lane its take lands on.
        struct LiveLoop { bool active = false; int base = 0, passes = 0; double start = 0, length = 0, elapsed = 0; };
        LiveLoop liveLoop (te::AudioTrack&);
        int firstFreeLane (te::AudioTrack&, te::TimeRange, const te::Clip* except = nullptr);
        void stopTransport();

        struct RecordOptions { int countInBars = 1; int preRollBars = 0; bool punch = false; bool metronome = true;
                               bool clickOnlyWhenRecording = true; bool returnToStart = true;
                               int preRecordSeconds = 5; };   // keep what you sang just before pressing record (0 = off)

        // Pre-record buffer: Mixchive always keeps the last 30 s of every input. Capture turns what you
        // sang (while the song played, without recording) into a clip on the armed track, in time,
        // trimmed to where you actually sang. Returns the new clips (none if it was silence).
        juce::Array<te::Clip*> captureLastSeconds (double maxSeconds, const juce::String& clipName, juce::String& message);
        juce::File audioFilesFolder() const;   // <session folder>/Audio Files
        RecordOptions recordOptions;
        void applyClickSettings();

        bool isTrackingMode() const                       { return trackingMode; }
        bool keepsOnInTracking (te::Plugin&) const;            // Auto-Tune etc. stay on (default), or your choice
        void setKeepOnInTracking (te::Plugin&, bool keep);
        std::optional<float> learnedGainDb (te::Plugin&);      // how much this insert changes the level (dB), once heard
        juce::String setTrackingMode (bool);   // returns a summary of what changed
        // Tracks whose whole chain rests in Tracking Mode: doubles, adlibs, backing vocals, and any other chain
        // with four or more plugins. Never REC, armed tracks, the lead vocal, the beat, or an effect return.
        bool restsInTracking (te::Track&);
        // Every plugin Tracking Mode switches off carries a mark, so it can always be switched back on:
        // when you leave, when a session saved while tracking is opened, and after an undo.
        static bool isBypassedForTracking (te::Plugin&);
        static int clearTrackingMarks (te::Edit&);             // switches them back on; returns how many
        void insertToggledByUser (te::Plugin&);                // your own on/off click wins over Tracking Mode
        juce::Array<te::Plugin*> switchedOffInserts();         // plugins that are off now (frozen tracks left out)
        int switchOnInserts();                                 // turns them all on (one undo step)
        static int trackingBufferFor (const juce::Array<int>& availableSizes, int currentSize, int preferred = 128);
        // Special tools (SpecialTools.cpp): puts a rendered effect on the FX track (made if there's none) at a time.
        // muteUnder: that stretch of this clip is muted, so the effect plays instead of it. One undo step.
        bool placeEffect (const juce::File&, double at, te::Clip* muteUnder, juce::String& message);
        std::function<te::Clip::Ptr()> selectedClip;            // the clip selected in the playlist (set by it)
        struct DropHint { juce::File file; double at = 0; } dropHint;   // dragged from a tool: near this time it snaps to it
        void restartPlayback();   // rebuilds the playback engine so new thread settings take effect
        static void applyRecordingFileMask (te::WaveInputDevice&);

        //== Audio =============================================================
        bool setTrackAudio (const juce::File&, juce::String& error);
        juce::String getTrackAudioName();
        void togglePlay();
        bool isPlaying() const;

        //== Inserts (trackOrNull == nullptr means the master) ===================
        te::Plugin::Ptr addPlugin (const juce::PluginDescription&, Target, juce::String& error);
        te::Plugin::Ptr addPluginTo (const juce::PluginDescription&, te::Track* trackOrNull, int index, juce::String& error);
        te::Plugin::Array getInserts (Target);
        te::Plugin::Array getInsertsFor (te::Track* trackOrNull);
        int chainLatencySamples (te::Track* trackOrNull);
        te::VolumeAndPanPlugin* volumeFor (te::Track* trackOrNull);
        juce::ReferenceCountedObjectPtr<te::LevelMeterPlugin> meterFor (te::Track* trackOrNull);
        void removePlugin (te::Plugin&);
        enum class ChainState { empty, on, off };
        ChainState chainState (te::Track* trackOrNull);
        // Bypass every plugin on a channel, or bring back the ones that were on. Returns how many changed.
        int toggleChain (te::Track* trackOrNull);
        int removeAllInserts (te::Track* trackOrNull);   // every plugin on the channel, one undo step; returns how many

        // Move or duplicate an insert (settings, trims, automation and sidechain included) to
        // another channel, or to another slot on the same one. slot -1 = after the last insert.
        te::Plugin::Ptr movePlugin (te::Plugin&, te::Track* destOrNull, int slot, bool duplicate, juce::String& error);
        void copyPluginToClipboard (te::Plugin&);
        bool hasPluginOnClipboard() const              { return pluginClipboard.isValid(); }
        juce::String pluginClipboardName() const        { return pluginClipboard.getProperty ("name").toString(); }
        te::Plugin::Ptr pastePlugin (te::Track* destOrNull, int slot, juce::String& error);
        te::Track* ownerTrackOf (te::Plugin&);          // nullptr = master

        // FL Studio mixer preset (.fst) -> this channel's inserts, with each plugin's settings.
        struct FLImportResult
        {
            int loaded = 0;
            juce::StringArray skipped;      // not installed, FL-only, or didn't load
            juce::StringArray notes;        // loaded, but something to check by hand
            juce::String summary() const;
        };
        bool importFLPreset (te::Track* trackOrNull, const juce::File&, FLImportResult&, juce::String& error);
        class MasterGuardPlugin* masterGuard();   // loudness meter, clip counter, safety limiter, reference A/B
        void ensureMasterGuard();
        int latencySamples (te::Plugin&) const;
        int totalLatencySamples (Target);
        double sampleRate() const;
        double renderSampleRate() const;   // never below 44.1 kHz

        // Saves the session to a temporary file, loads it into a second session
        // (which creates fresh plugin instances), and compares every plugin's
        // parameters and state. This is the "save state and recall" proof.
        juce::String runRoundTripCheck (bool& allPassed);

        static bool writeTestSignal (const juce::File&, double sampleRate = 48000.0);

    private:
        void timerCallback() override;          // autosave + end-of-recording cleanup
        void prepareInputs();
        te::InputDeviceInstance* instanceFor (te::AudioTrack&);
        te::InputDeviceInstance* instanceNamed (const juce::String&);
        void buildTemplate();
        void buildMixingTemplate();
        void addKrdReturns();   // KRD REVERB and KRD DELAY returns, 100% wet (only those missing)
        void buildMasteringTemplate();
        bool writeTemplateTo (const juce::File&, juce::String& error);
        juce::File editingTemplate;
        int pendingBuiltIn = -1;
        void stashUntitled();   // keep untitled work before a new session replaces it
        void placeRecTrack();
        void createRecTrack();
        bool returnReaches (int fromBus, int toBus);
        void cutPaths (int fromBus, int toBus);
        void makeClipPathsAbsolute();
        bool renderTracks (const juce::Array<te::Track*>&, bool usePlugins, bool useMaster, const juce::File& dest, int bitDepth,
                           te::TimeRange range = {}, bool ringOut = true, double sampleRate = 0);
        te::WaveInputDevice* waveInputNamed (const juce::String&);
        juce::File renderTrackInserts (te::AudioTrack&, const juce::String& suffix, juce::String& error);
        void attachEdit (std::unique_ptr<te::Edit>);
        bool writeTo (const juce::File&, juce::String& error);
        void flushForWrite();
        void makeBackupOf (const juce::File&);
        te::PluginList& pluginListFor (te::Track*);
        int insertPositionFor (te::Track*, int slot);
        juce::ValueTree pluginSnapshot (te::Plugin&);
        te::Plugin::Ptr insertFromSnapshot (const juce::ValueTree&, te::Track* destOrNull, int slot, juce::String& error);
        void deleteInsert (te::Plugin&);

        juce::ValueTree pluginClipboard;   // plugin state + "inTrim"/"outTrim" (survives switching sessions)

        te::Engine& engine;
        PluginCatalog& catalog;
        juce::File untitledFolder;
        std::unique_ptr<te::Edit> edit;
        struct TweakWatcher;
        std::unique_ptr<TweakWatcher> tweakWatcher;   // after `edit`, so it goes first
        te::AutomatableParameter::Ptr lastTweaked;
        juce::File projectFile;
        bool untitled = true;
        te::EditItemID selectedTrackID;
        juce::Array<uint64_t> collapsed;
        bool trackingMode = false;
        int bufferBeforeTracking = 0;
        int healTracking();        // not tracking (any more): switch on whatever Tracking Mode left off
        struct PreRollRestore { bool active = false; te::TimeRange loop; bool looping = false, punch = false; } preRoll;
        bool wasRecording = false;

        // What the recording that is running now needs when it ends.
        struct LeadIn { te::EditItemID track; juce::File file; double fileStart = 0, seconds = 0; };   // sung just before Record
        struct Recording
        {
            bool active = false, loop = false;
            double start = 0, cpuLimit = 0.98;
            int xruns = 0, loopBase = 0;
            juce::Array<te::EditItemID> clipsBefore;
            std::vector<LeadIn> leadIns;
        } take;
        void grabLeadIns (double at);
        bool addLeadIn (te::WaveAudioClip&, const LeadIn&);
        double pendingBpm = 0.0;
        juce::String pendingBpmMessage;
        std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
        struct Shootout;
        std::shared_ptr<Shootout> shootout;   // shared_ptr: the type is only complete in TakeTools.cpp
        te::TimePosition playStartPosition;
        int autosaveTicks = 0, snapshotTicks = 0;
    };
}
