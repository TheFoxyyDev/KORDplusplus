#include "PluginCatalog.h"
#include "AudioUnitInfo.h"
#include "Shared/PluginNaming.h"

namespace mixchive
{
    using namespace juce;

    namespace
    {
        String plistValue (const File& plist, const String& key)
        {
            // Info.plists are XML for nearly every plugin. Binary ones fall back to mtime only.
            auto text = plist.loadFileAsString();
            auto keyTag = "<key>" + key + "</key>";
            auto pos = text.indexOf (keyTag);

            if (pos < 0)
                return {};

            auto rest = text.substring (pos + keyTag.length());
            return rest.fromFirstOccurrenceOf ("<string>", false, false)
                       .upToFirstOccurrenceOf ("</string>", false, false).trim();
        }
    }

    // A VST3 is a folder on macOS. On Windows it's a folder or, just as often (Waves, Slate, UAD...), a single file.
    static void findVst3 (const File& dir, bool singleFilesToo, int depth, Array<File>& out)
    {
        if (depth > 6)
            return;

        for (const auto& entry : RangedDirectoryIterator (dir, false, "*", File::findFilesAndDirectories))
        {
            auto f = entry.getFile();

            if (f.hasFileExtension ("vst3"))
            {
                if (entry.isDirectory() || (singleFilesToo && ! f.getFileName().startsWithChar ('.')))
                    out.add (f);
            }
            else if (entry.isDirectory())
                findVst3 (f, singleFilesToo, depth + 1, out);
        }
    }

    Array<File> PluginCatalog::findVst3Files (const File& folder, bool singleFilesToo)
    {
        Array<File> found;
        findVst3 (folder, singleFilesToo, 0, found);
        return found;
    }

    //==========================================================================
    String PluginCatalog::FileEntry::displayName() const
    {
        if (format == "VST3")
            return File (id).getFileNameWithoutExtension();

        if (plugins.size() > 0)
            return plugins.getReference (0).manufacturerName + ": " + plugins.getReference (0).name;

        return id;
    }

    bool PluginCatalog::WorkItem::isWaveShell() const
    {
        return naming::isWaveShellFile (id);
    }

    PluginCatalog::PluginCatalog (File c, File r) : catalogPath (std::move (c)), resultsPath (std::move (r)) {}

    String PluginCatalog::fingerprintFor (const String& format, const String& id, const String& auVersion)
    {
        if (format == "AudioUnit")
            return "au:" + auVersion;

        File bundle (id);
        auto plist = bundle.getChildFile ("Contents/Info.plist");
        auto version = plistValue (plist, "CFBundleShortVersionString") + "/" + plistValue (plist, "CFBundleVersion");
        auto modTime = (plist.existsAsFile() ? plist : bundle).getLastModificationTime().toMilliseconds();
        return version + "@" + String (modTime);
    }

    //==========================================================================
    void PluginCatalog::load()
    {
        entries.clear();
        blockedUids.clear();
        favourites.clear();
        recents.clear();

        if (auto xml = XmlDocument::parse (catalogPath))
        {
            for (auto* e : xml->getChildWithTagNameIterator ("FILE"))
            {
                FileEntry fe;
                fe.format      = e->getStringAttribute ("format");
                fe.id          = e->getStringAttribute ("id");
                fe.fingerprint = e->getStringAttribute ("fingerprint");
                fe.status      = e->getStringAttribute ("status");
                fe.message     = e->getStringAttribute ("message");
                fe.scannedAt   = Time (e->getStringAttribute ("scannedAt").getLargeIntValue());

                for (auto* p : e->getChildWithTagNameIterator ("PLUGIN"))
                {
                    PluginDescription d;
                    if (d.loadFromXml (*p))
                        fe.plugins.add (d);
                }

                entries.push_back (std::move (fe));
            }

            if (auto* b = xml->getChildByName ("BLOCKED"))
                for (auto* p : b->getChildIterator())
                    blockedUids.addIfNotAlreadyThere (p->getStringAttribute ("uid"));
            if (auto* f = xml->getChildByName ("FAVOURITES"))
                for (auto* p : f->getChildIterator())
                    favourites.addIfNotAlreadyThere (p->getStringAttribute ("uid"));
            if (auto* r = xml->getChildByName ("RECENTS"))
                for (auto* p : r->getChildIterator())
                    recents.addIfNotAlreadyThere (p->getStringAttribute ("uid"));
        }

        if (auto xml = XmlDocument::parse (resultsPath))
            testResults = *xml;
    }

    void PluginCatalog::save() const
    {
        XmlElement root ("MIXCHIVE_PLUGIN_CATALOG");
        root.setAttribute ("version", 1);

        for (auto& fe : entries)
        {
            auto* e = root.createNewChildElement ("FILE");
            e->setAttribute ("format", fe.format);
            e->setAttribute ("id", fe.id);
            e->setAttribute ("fingerprint", fe.fingerprint);
            e->setAttribute ("status", fe.status);
            e->setAttribute ("message", fe.message);
            e->setAttribute ("scannedAt", String (fe.scannedAt.toMilliseconds()));

            for (auto& d : fe.plugins)
                e->addChildElement (d.createXml().release());
        }

        auto* blocked = root.createNewChildElement ("BLOCKED");
        for (auto& uid : blockedUids)
            blocked->createNewChildElement ("PLUGIN")->setAttribute ("uid", uid);
        auto* favs = root.createNewChildElement ("FAVOURITES");
        for (auto& uid : favourites)
            favs->createNewChildElement ("PLUGIN")->setAttribute ("uid", uid);
        auto* rec = root.createNewChildElement ("RECENTS");
        for (auto& uid : recents)
            rec->createNewChildElement ("PLUGIN")->setAttribute ("uid", uid);

        root.writeTo (catalogPath);
        testResults.writeTo (resultsPath);
    }

    //==========================================================================
    PluginCatalog::FileEntry* PluginCatalog::findEntry (const String& format, const String& id)
    {
        for (auto& e : entries)
            if (e.format == format && e.id == id)
                return &e;

        return nullptr;
    }

    const PluginCatalog::FileEntry* PluginCatalog::findEntryFor (const PluginDescription& d) const
    {
        for (auto& e : entries)
            for (auto& p : e.plugins)
                if (p.createIdentifierString() == d.createIdentifierString())
                    return &e;

        return nullptr;
    }

    PluginCatalog::WorkItem PluginCatalog::workItemFor (const FileEntry& e) const
    {
        return { e.format, e.id, e.fingerprint, "manual rescan" };
    }

    std::vector<PluginCatalog::WorkItem> PluginCatalog::findWork (bool rescanEverything, bool retryFailed)
    {
        std::vector<WorkItem> work;
        StringArray stillInstalled;

        auto consider = [&] (const String& format, const String& id, const String& fingerprint)
        {
            stillInstalled.add (format + "|" + id);
            auto* existing = findEntry (format, id);

            if (existing == nullptr)
                work.push_back ({ format, id, fingerprint, "new" });
            else if (existing->fingerprint != fingerprint)
                work.push_back ({ format, id, fingerprint,
                                  naming::isWaveShellFile (id) ? "Waves update detected" : "updated" });
            else if (existing->isProblem() ? retryFailed : rescanEverything)
                work.push_back ({ format, id, fingerprint, "rescan" });
        };

        for (auto& folder : paths::vst3Folders())
        {
            for (auto& b : findVst3Files (File (folder)))
                consider ("VST3", b.getFullPathName(), fingerprintFor ("VST3", b.getFullPathName()));
        }

        // Audio Units: only for plugins without a VST3. Waves uses VST3 exclusively.
        for (auto& info : au::listEffects())
            if (! info.isWaves)
                consider ("AudioUnit", info.identifier, fingerprintFor ("AudioUnit", info.identifier, info.version));

        // Drop entries for plugins that were uninstalled.
        entries.erase (std::remove_if (entries.begin(), entries.end(), [&] (const FileEntry& e)
                       { return ! stillInstalled.contains (e.format + "|" + e.id); }),
                       entries.end());

        // Scan WaveShells first: they take longest and hold most of your plugins.
        std::stable_sort (work.begin(), work.end(), [] (const WorkItem& a, const WorkItem& b)
                          { return a.isWaveShell() && ! b.isWaveShell(); });

        return work;
    }

    void PluginCatalog::applyScanResult (const WorkItem& item, const String& status, const String& message,
                                         const Array<PluginDescription>& found)
    {
        auto* e = findEntry (item.format, item.id);

        if (e == nullptr)
        {
            entries.push_back ({});
            e = &entries.back();
            e->format = item.format;
            e->id = item.id;
        }

        e->fingerprint = item.fingerprint;
        e->status = status;
        e->message = message;
        e->scannedAt = Time::getCurrentTime();
        e->plugins = found;

        save();
        sendChangeMessage();
    }

    //==========================================================================
    Array<PluginDescription> PluginCatalog::getAllPlugins() const
    {
        Array<PluginDescription> all;

        for (auto& e : entries)
            if (e.status == "ok")
                all.addArray (e.plugins);

        all.addArray (stock);
        return all;
    }

    Array<PluginDescription> PluginCatalog::getPreferredPlugins (bool effectsOnly) const
    {
        std::map<String, PluginDescription> best;

        for (auto& d : getAllPlugins())
        {
            if (effectsOnly && d.isInstrument)
                continue;

            auto key = naming::dedupeKey (d);
            auto it = best.find (key);

            if (it == best.end() || naming::isPreferredOver (d, it->second))
                best[key] = d;
        }

        Array<PluginDescription> result;
        for (auto& [key, d] : best)
            result.add (d);

        std::sort (result.begin(), result.end(), [] (const PluginDescription& a, const PluginDescription& b)
        {
            auto va = naming::displayVendor (a).toLowerCase(), vb = naming::displayVendor (b).toLowerCase();
            return va != vb ? va < vb : a.name.compareNatural (b.name) < 0;
        });

        return result;
    }

    Array<PluginDescription> PluginCatalog::getInstruments() const
    {
        Array<PluginDescription> result;
        for (auto& d : getPreferredPlugins (false))
            if (d.isInstrument)
                result.add (d);
        return result;
    }

    std::optional<PluginDescription> PluginCatalog::findByUid (const String& uid) const
    {
        for (auto& d : getAllPlugins())
            if (d.createIdentifierString() == uid)
                return d;

        return std::nullopt;
    }

    std::optional<PluginDescription> PluginCatalog::findPreferred (const String& vendorContains, const String& nameContains) const
    {
        std::optional<PluginDescription> exact, partial;

        for (auto& d : getPreferredPlugins (true))
        {
            if (! naming::displayVendor (d).containsIgnoreCase (vendorContains)
                 && ! d.fileOrIdentifier.containsIgnoreCase (vendorContains))
                continue;

            if (d.name.equalsIgnoreCase (nameContains))
                exact = d;
            else if (d.name.containsIgnoreCase (nameContains) && ! partial)
                partial = d;
        }

        return exact ? exact : partial;
    }

    void PluginCatalog::setBlocked (const String& uid, bool shouldBlock)
    {
        if (shouldBlock) blockedUids.addIfNotAlreadyThere (uid);
        else             blockedUids.removeString (uid);

        save();
        sendChangeMessage();
    }

    void PluginCatalog::toggleFavourite (const String& uid)
    {
        if (favourites.contains (uid)) favourites.removeString (uid);
        else                           favourites.add (uid);
        save();
        sendChangeMessage();
    }

    void PluginCatalog::noteUsed (const String& uid)
    {
        recents.removeString (uid);
        recents.insert (0, uid);
        while (recents.size() > 12)
            recents.remove (recents.size() - 1);
        save();
    }

    void PluginCatalog::updateKnownPluginList (KnownPluginList& list) const
    {
        list.clear();

        for (auto& d : getAllPlugins())
            list.addType (d);
    }

    //==========================================================================
    StringArray PluginCatalog::installedWaveShellVersions() const
    {
        StringArray versions;

        for (auto& e : entries)
            if (naming::isWaveShellFile (e.id))
                versions.addIfNotAlreadyThere (naming::waveShellVersion (e.id));

        std::sort (versions.begin(), versions.end(), [] (const String& a, const String& b)
                   { return naming::compareVersions (a, b) > 0; });
        return versions;
    }

    int PluginCatalog::countWavesPlugins() const
    {
        int n = 0;
        for (auto& d : getPreferredPlugins (true))
            if (naming::isWaves (d))
                ++n;
        return n;
    }

    //==========================================================================
    void PluginCatalog::setTestResult (const XmlElement& result)
    {
        auto uid = result.getStringAttribute ("uid");

        for (auto* e : testResults.getChildIterator())
        {
            if (e->getStringAttribute ("uid") == uid)
            {
                testResults.replaceChildElement (e, new XmlElement (result));
                sendChangeMessage();
                return;
            }
        }

        testResults.addChildElement (new XmlElement (result));
        sendChangeMessage();
    }

    const XmlElement* PluginCatalog::getTestResult (const String& uid) const
    {
        for (auto* e : testResults.getChildIterator())
            if (e->getStringAttribute ("uid") == uid)
                return e;

        return nullptr;
    }

    void PluginCatalog::clearTestResults()
    {
        testResults.deleteAllChildElements();
        save();
        sendChangeMessage();
    }
}
