#include "CrashJournal.h"

namespace mixchive
{
    void CrashJournal::mark (const juce::String& uid, const juce::String& name, const juce::String& action)
    {
        juce::XmlElement e ("CRASH_JOURNAL");
        e.setAttribute ("uid", uid);
        e.setAttribute ("name", name);
        e.setAttribute ("action", action);
        e.writeTo (paths::crashJournalFile());
    }

    void CrashJournal::clear()
    {
        paths::crashJournalFile().deleteFile();
    }

    CrashJournal::Scope::Scope (const juce::String& uid, const juce::String& name, const juce::String& action)
    {
        mark (uid, name, action);
    }

    CrashJournal::Scope::~Scope()
    {
        clear();
    }

    std::optional<CrashJournal::Entry> CrashJournal::takeLeftoverEntry()
    {
        auto f = paths::crashJournalFile();
        if (! f.existsAsFile())
            return std::nullopt;

        auto xml = juce::XmlDocument::parse (f);
        f.deleteFile();

        if (xml == nullptr)
            return std::nullopt;

        return Entry { xml->getStringAttribute ("uid"), xml->getStringAttribute ("name"),
                       xml->getStringAttribute ("action") };
    }
}
