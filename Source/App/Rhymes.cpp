#include "Rhymes.h"
#include "Common.h"

#include <map>
#include <mutex>
#include <thread>
#include <atomic>

namespace mixchive::rhyme
{
    using namespace juce;

    static bool isVowel (const String& phone)
    {
        return phone.isNotEmpty() && CharacterFunctions::isDigit (phone.getLastCharacter());
    }

    static String noStress (const String& phone)
    {
        return isVowel (phone) ? phone.dropLastCharacters (1) : phone;
    }

    String Dictionary::cleanWord (const String& w)
    {
        String out;
        for (auto c : w.toLowerCase())
            if (CharacterFunctions::isLetter (c) || c == '\'')
                out << String::charToString (c);
        return out.trimCharactersAtStart ("'").trimCharactersAtEnd ("'");
    }

    int guessSyllables (const String& raw)
    {
        auto w = Dictionary::cleanWord (raw).removeCharacters ("'");
        if (w.isEmpty()) return 0;
        int count = 0;
        bool prevVowel = false;
        for (int i = 0; i < w.length(); ++i)
        {
            auto c = w[i];
            auto v = String ("aeiouy").containsChar (c);
            if (v && ! prevVowel) ++count;
            prevVowel = v;
        }
        // silent e ("make"), but not "le" after a consonant ("little")
        if (w.endsWith ("e") && ! w.endsWith ("le") && ! w.endsWith ("ee") && count > 1) --count;
        if (w.endsWith ("es") && w.length() > 3 && ! String ("aeiouy").containsChar (w[w.length() - 3]) && ! w.endsWith ("ses")
            && ! w.endsWith ("ces") && ! w.endsWith ("ges") && ! w.endsWith ("zes") && ! w.endsWith ("shes") && ! w.endsWith ("ches") && count > 1)
            --count;
        if (w.endsWith ("ed") && w.length() > 3 && ! w.endsWith ("ted") && ! w.endsWith ("ded") && count > 1) --count;
        return jmax (1, count);
    }

    //==========================================================================
    bool Dictionary::load (const String& text)
    {
        words.clear(); index.clear(); byKey.clear(); byVowels.clear(); reversed.clear();
        words.reserve (140000);

        auto addLine = [this] (String line)
        {
            line = line.trim();
            if (line.isEmpty() || line.startsWith (";;;") || line.startsWithChar ('#')) return;
            line = line.upToFirstOccurrenceOf ("#", false, false).trim();   // trailing comments
            auto word = line.upToFirstOccurrenceOf (" ", false, false).toLowerCase();
            if (word.containsChar ('(')) return;                            // other pronunciations: keep the first
            if (word.isEmpty() || ! CharacterFunctions::isLetter (word[0])) return;
            for (auto c : word)
                if (! (CharacterFunctions::isLetter (c) || c == '\'' || c == '-' || c == '.')) return;
            auto key = word.toStdString();
            if (index.count (key)) return;

            Entry e;
            e.word = word;
            for (auto& p : StringArray::fromTokens (line.fromFirstOccurrenceOf (" ", false, false), " \t", {}))
                if (p.isNotEmpty()) e.phones.push_back (p.toUpperCase());
            if (e.phones.empty()) return;
            index[key] = (int) words.size();
            words.push_back (std::move (e));
        };

        auto* p = text.getCharPointer().getAddress();
        auto* end = p + std::strlen (p);
        while (p < end)
        {
            auto* nl = std::find (p, end, '\n');
            addLine (String::fromUTF8 (p, (int) (nl - p)));
            p = nl + 1;
        }

        for (int i = 0; i < (int) words.size(); ++i)
        {
            auto& e = words[(size_t) i];
            StringArray k, v;
            for (auto& ph : ending (e.phones))
            {
                k.add (noStress (ph));
                if (isVowel (ph)) v.add (noStress (ph));
            }
            byKey[k.joinIntoString (" ").toStdString()].push_back (i);
            byVowels[v.joinIntoString (" ").toStdString()].push_back (i);
            auto s = e.word.toStdString();
            std::reverse (s.begin(), s.end());
            reversed.push_back ({ s, i });
        }
        std::sort (reversed.begin(), reversed.end());
        return ! words.empty();
    }

    bool Dictionary::loadFile (const File& f)
    {
        if (! f.existsAsFile()) return false;
        MemoryBlock mb;
        if (! f.loadFileAsData (mb)) return false;
        return load (String::fromUTF8 ((const char*) mb.getData(), (int) mb.getSize()));
    }

    void Dictionary::setCommonWords (const StringArray& list)
    {
        common.clear();
        names.clear();
        for (auto& w : list)
        {
            if (w.isEmpty()) continue;
            if (CharacterFunctions::isLowerCase (w[0])) common.insert (w.toStdString());
            else                                        names.insert (w.toLowerCase().toStdString());
        }
        for (auto& w : common) names.erase (w);   // "will", "mark", "rose" are words too
    }

    void Dictionary::loadCommonRanks (const File& f)
    {
        StringArray lines;
        f.readLines (lines);
        for (auto& l : lines)
            if (l.isNotEmpty() && ! l.startsWithChar ('#') && l.containsChar ('\t'))
                commonRank[l.upToFirstOccurrenceOf ("\t", false, false).toStdString()] = l.fromFirstOccurrenceOf ("\t", false, false).getIntValue();
    }

    std::vector<String> Dictionary::ending (const std::vector<String>& phones)
    {
        // From the last primary-stressed vowel; else the last secondary-stressed; else the last vowel.
        int at = -1;
        for (int pass = 0; pass < 3 && at < 0; ++pass)
            for (int i = (int) phones.size() - 1; i >= 0; --i)
            {
                auto& ph = phones[(size_t) i];
                if (! isVowel (ph)) continue;
                auto stress = ph.getLastCharacter();
                if ((pass == 0 && stress == '1') || (pass == 1 && stress == '2') || pass == 2) { at = i; break; }
            }
        if (at < 0) return phones;
        return std::vector<String> (phones.begin() + at, phones.end());
    }

    const Dictionary::Entry* Dictionary::find (const String& raw) const
    {
        auto w = cleanWord (raw);
        if (w.isEmpty()) return nullptr;
        auto it = index.find (w.toStdString());
        if (it != index.end()) return &words[(size_t) it->second];
        return nullptr;
    }

    const Dictionary::Entry* Dictionary::guess (const String& raw) const
    {
        auto w = cleanWord (raw);
        if (w.isEmpty()) return nullptr;
        if (auto* e = find (w)) return e;

        // Common rap spellings: flexin' / flexin -> flexing, bandz -> bands, gotta, tha -> the
        StringArray tries;
        auto bare = w.removeCharacters ("'");
        if (bare.endsWith ("in")) tries.add (bare + "g");
        if (bare.endsWith ("z"))  tries.add (bare.dropLastCharacters (1) + "s");
        if (bare.endsWith ("a"))  tries.add (bare.dropLastCharacters (1) + "er");   // "killa" -> "killer"
        if (bare.endsWith ("ah")) tries.add (bare.dropLastCharacters (2) + "er");
        tries.add (bare);
        for (auto& t : tries)
            if (auto* e = find (t)) return e;

        // Longest matching spelling ending (at least 3 letters), preferring a common word.
        auto rev = bare.toStdString();
        std::reverse (rev.begin(), rev.end());
        for (int len = jmin ((int) rev.size(), 6); len >= 3; --len)
        {
            auto prefix = rev.substr (0, (size_t) len);
            auto lo = std::lower_bound (reversed.begin(), reversed.end(), std::make_pair (prefix, -1));
            const Entry* best = nullptr;
            int bestScore = -1000000;
            for (auto i = lo; i != reversed.end() && i->first.compare (0, prefix.size(), prefix) == 0; ++i)
            {
                auto& e = words[(size_t) i->second];
                auto score = (common.count (e.word.toStdString()) ? 100 : 0) - std::abs (e.word.length() - bare.length()) * 3;
                if (score > bestScore) { bestScore = score; best = &e; }
                if (i - lo > 400) break;
            }
            if (best != nullptr) return best;
        }
        return nullptr;
    }

    int Dictionary::syllables (const String& word) const
    {
        if (auto* e = find (word))
            return (int) std::count_if (e->phones.begin(), e->phones.end(), [] (auto& p) { return isVowel (p); });
        auto bare = cleanWord (word).removeCharacters ("'");
        if (bare.endsWith ("in"))
            if (auto* e = find (bare + "g"))
                return (int) std::count_if (e->phones.begin(), e->phones.end(), [] (auto& p) { return isVowel (p); });
        return guessSyllables (word);
    }

    int Dictionary::lineSyllables (const String& line) const
    {
        int n = 0;
        for (auto& w : StringArray::fromTokens (line.replaceCharacters ("-/", "  "), " \t,.;:!?\"()[]", {}))
            if (cleanWord (w).isNotEmpty())
                n += syllables (w);
        return n;
    }

    String Dictionary::rhymeKey (const String& word) const
    {
        auto* e = guess (word);
        if (e == nullptr) return {};
        StringArray k;
        for (auto& ph : ending (e->phones)) k.add (noStress (ph));
        return k.joinIntoString (" ");
    }

    String Dictionary::vowelKey (const String& word) const
    {
        auto* e = guess (word);
        if (e == nullptr) return {};
        StringArray v;
        for (auto& ph : ending (e->phones))
            if (isVowel (ph)) v.add (noStress (ph));
        return v.joinIntoString (" ");
    }

    int Dictionary::rank (const String& w, int target, const StringArray& boost) const
    {
        int score = 0;
        if (boost.contains (w)) score += 1000;
        // Everyday words first: the ranked list (most common first), then the macOS word list.
        auto everyday = [this] (const String& x) -> int
        {
            auto it = commonRank.find (x.toStdString());
            return it == commonRank.end() ? -1 : it->second;
        };
        auto isCommon = [this] (const String& x) { return common.count (x.toStdString()) > 0; };
        if (auto r = everyday (w); r >= 0) score += 700 - r * 6;
        else if (isCommon (w)) score += 300;
        else
        {
            // common endings of a common word: bands, rolling, dropped, harder, slowly
            for (auto suffix : { "s", "es", "ed", "d", "ing", "er", "ers", "ly", "y", "in'" })
                if (w.endsWith (suffix) && w.length() > (int) std::strlen (suffix) + 2)
                {
                    auto base = w.dropLastCharacters ((int) std::strlen (suffix));
                    auto doubled = base.length() > 3 && base.getLastCharacter() == base[base.length() - 2] ? base.dropLastCharacters (1) : String();
                    if (everyday (base) >= 0 || everyday (base + "e") >= 0 || (doubled.isNotEmpty() && everyday (doubled) >= 0))
                    { score += 380; break; }
                    if (isCommon (base) || isCommon (base + "e") || (doubled.isNotEmpty() && isCommon (doubled)))
                    { score += 220; break; }
                }
        }
        if (w.containsAnyOf ("'.-")) score -= 120;
        score -= std::abs (syllables (w) - target) * 25;
        score -= w.length() * 3;
        return score;
    }

    Dictionary::Result Dictionary::rhymesFor (const String& raw, int maxEach, const StringArray& boost) const
    {
        Result r;
        r.word = cleanWord (raw);
        if (r.word.isEmpty() || words.empty()) return r;
        auto* e = guess (r.word);
        r.known = find (r.word) != nullptr || (e != nullptr && e->word == r.word + "g");   // flexin -> flexing counts as known
        r.syllables = syllables (r.word);
        if (e == nullptr) return r;

        auto end = ending (e->phones);
        StringArray k, v, coda;
        bool pastVowel = false;
        for (auto& ph : end)
        {
            k.add (noStress (ph));
            if (isVowel (ph)) { v.add (noStress (ph)); pastVowel = true; }
        }
        juce::ignoreUnused (pastVowel);
        // Consonants that come right before the rhyme (to skip "rhymes" that are the same word: leave / believe stays)
        auto target = r.syllables;
        auto self = r.word.removeCharacters ("'");
        auto selfEntry = e->word;

        // quality: -1 leaves the word out; higher sounds closer (ranked ahead of how common it is)
        auto collect = [&] (const std::vector<int>& list, StringArray& out, std::function<int (const Entry&)> quality)
        {
            std::vector<std::pair<int, String>> scored;
            for (auto i : list)
            {
                auto& c = words[(size_t) i];
                if (c.word == self || c.word == selfEntry || c.word.removeCharacters ("'") == self) continue;
                if (c.word.length() < 2) continue;
                auto q = quality (c);
                if (q < 0) continue;
                if (names.count (c.word.toStdString()) && ! common.count (c.word.toStdString())) continue;
                scored.push_back ({ rank (c.word, target, boost) + q, c.word });
            }
            std::stable_sort (scored.begin(), scored.end(), [] (auto& a, auto& b) { return a.first > b.first; });
            for (auto& [score, word] : scored)
            {
                if (out.size() >= maxEach) break;
                if (score < 200 && out.size() >= 6) break;   // past the everyday words: keep the list useful, not exhaustive
                out.add (word);
            }
        };

        if (auto it = byKey.find (k.joinIntoString (" ").toStdString()); it != byKey.end())
            collect (it->second, r.perfect, [] (const Entry&) { return 0; });

        // Near: same vowels, consonants close (voicing and nasals swap), or a consonant more or less.
        auto consonantClass = [] (const String& ph) -> String
        {
            static const std::map<String, String> cls {
                { "P", "P" }, { "B", "P" }, { "T", "T" }, { "D", "T" }, { "K", "K" }, { "G", "K" },
                { "F", "F" }, { "V", "F" }, { "TH", "F" }, { "DH", "F" }, { "S", "S" }, { "Z", "S" }, { "SH", "S" }, { "ZH", "S" },
                { "CH", "S" }, { "JH", "S" }, { "M", "N" }, { "N", "N" }, { "NG", "N" }, { "L", "L" }, { "R", "R" }, { "ER", "R" } };
            auto it = cls.find (ph);
            return it != cls.end() ? it->second : ph;
        };
        auto shape = [&] (const std::vector<String>& phones)
        {
            StringArray s;
            for (auto& ph : ending (phones))
                s.add (isVowel (ph) ? noStress (ph) : consonantClass (ph));
            return s;
        };
        auto mine = shape (e->phones);
        StringArray perfectSet (r.perfect);
        if (auto it = byVowels.find (v.joinIntoString (" ").toStdString()); it != byVowels.end())
            collect (it->second, r.near, [&] (const Entry& c) -> int
            {
                if (perfectSet.contains (c.word)) return -1;
                auto theirs = shape (c.phones);
                if (theirs == mine) return 400;   // only voicing or nasal differs: "time" ~ "line"
                auto a = mine, b = theirs;
                // same vowels and same number of sounds: one consonant differs ("night" ~ "like")
                if (a.size() == b.size())
                {
                    int diff = 0;
                    for (int i = 0; i < a.size(); ++i) if (a[i] != b[i]) ++diff;
                    return diff <= 1 ? 250 : -1;
                }
                // one consonant added or dropped at the very end ("time" ~ "mind", "flow" ~ "home")
                if (a.size() > b.size()) std::swap (a, b);
                if (b.size() - a.size() == 1)
                {
                    for (int i = 0; i < a.size(); ++i) if (a[i] != b[i]) return -1;
                    return 60;
                }
                return -1;
            });
        return r;
    }

    //==========================================================================
    File installedDictionaryLocation()
    {
        return File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile ("Mixchive/cmudict.dict");
    }

    static File& dictionaryOverride()   { static File f; return f; }
    void setDictionaryOverride (const File& f)   { dictionaryOverride() = f; }

    File dictionaryFile()
    {
        if (dictionaryOverride().existsAsFile()) return dictionaryOverride();
        auto bundled = paths::resourcesDir().getChildFile ("cmudict.dict");
        if (bundled.existsAsFile()) return bundled;
        return installedDictionaryLocation();
    }

    namespace
    {
        std::mutex sharedLock;
        std::shared_ptr<const Dictionary> sharedDict;
        std::atomic<int> sharedState { 0 };   // 0 not started, 1 loading, 2 ready, 3 missing

        void startLoad()
        {
            sharedState = 1;
            std::thread ([]
            {
                auto f = dictionaryFile();
                auto d = std::make_shared<Dictionary>();
                if (! d->loadFile (f)) { sharedState = 3; return; }
                StringArray common;
                File ("/usr/share/dict/words").readLines (common);
                d->setCommonWords (common);
                d->loadCommonRanks (f.getSiblingFile ("common-words.txt"));
                {
                    std::lock_guard<std::mutex> l (sharedLock);
                    sharedDict = d;
                }
                sharedState = 2;
            }).detach();
        }
    }

    std::shared_ptr<const Dictionary> shared()
    {
        int expected = 0;
        if (sharedState.load() == 0 && sharedState.compare_exchange_strong (expected, 1))
            startLoad();
        std::lock_guard<std::mutex> l (sharedLock);
        return sharedDict;
    }

    bool sharedIsMissing()   { return sharedState.load() == 3; }

    void reloadShared()
    {
        auto s = sharedState.load();
        if (s == 1) return;
        startLoad();
    }
}
