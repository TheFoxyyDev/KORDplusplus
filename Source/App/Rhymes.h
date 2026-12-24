#pragma once

#include "Common.h"

#include <unordered_map>
#include <unordered_set>
#include <memory>

namespace mixchive::rhyme
{
    // Rhymes and syllables from a pronouncing dictionary in the CMU format
    // ("money  M AH1 N IY0", one word per line; both the lowercase cmudict.dict and the older
    // uppercase cmudict-0.7b work). KORD looks for it in the app bundle (Contents/Resources) and in
    // ~/Library/Application Support/Mixchive. Without it, syllable counts fall back to a spelling
    // rule and there are no rhymes.
    class Dictionary
    {
    public:
        bool load (const juce::String& text);
        bool loadFile (const juce::File&);
        bool isLoaded() const                           { return ! words.empty(); }
        int size() const                                { return (int) words.size(); }

        // Words that count as everyday English rank first (the macOS word list and its common
        // endings). Words in `extra` (for example the song's own lyrics) rank first of all.
        void setCommonWords (const juce::StringArray&);
        // How common each word is (0 = most common), from common-words.txt next to the dictionary.
        void loadCommonRanks (const juce::File&);

        int syllables (const juce::String& word) const;
        int lineSyllables (const juce::String& line) const;

        // The sound a word ends on, from its last stressed vowel ("money" -> "AH N IY").
        // Two words rhyme when their keys match. Empty when the word is unknown and can't be guessed.
        juce::String rhymeKey (const juce::String& word) const;
        juce::String vowelKey (const juce::String& word) const;   // just the vowels of that ending ("AH IY")

        struct Result
        {
            juce::String word;           // as looked up
            bool known = false;          // found in the dictionary (else the ending was guessed from the spelling)
            int syllables = 0;
            juce::StringArray perfect;   // same ending sound
            juce::StringArray near;      // same vowels, close consonants (slant rhymes, what rap uses most)
        };
        Result rhymesFor (const juce::String& word, int maxEach = 60, const juce::StringArray& boost = {}) const;

        static juce::String cleanWord (const juce::String&);   // lowercase letters and apostrophes; "flexin'" -> "flexin'"

    private:
        struct Entry { juce::String word; std::vector<juce::String> phones; };   // phones keep stress digits
        const Entry* find (const juce::String& word) const;
        const Entry* guess (const juce::String& word) const;                    // slang and unknown words
        static std::vector<juce::String> ending (const std::vector<juce::String>& phones);
        int rank (const juce::String& word, int targetSyllables, const juce::StringArray& boost) const;

        std::vector<Entry> words;
        std::unordered_map<std::string, int> index;                             // word -> entry
        std::unordered_map<std::string, std::vector<int>> byKey, byVowels;      // rhyme key / vowel key -> entries
        std::vector<std::pair<std::string, int>> reversed;                      // spelling backwards, for guessing
        std::unordered_set<std::string> common, names;
        std::unordered_map<std::string, int> commonRank;
    };

    juce::File dictionaryFile();                       // where it was found, or where it would go
    void setDictionaryOverride (const juce::File&);   // diagnostics: use this file instead
    juce::File installedDictionaryLocation();          // ~/Library/Application Support/Mixchive/cmudict.dict

    // The shared dictionary, loaded on a background thread the first time it's asked for.
    // Null until it's ready (or when no dictionary is installed).
    std::shared_ptr<const Dictionary> shared();
    bool sharedIsMissing();                            // looked, and there's no dictionary file
    void reloadShared();

    int guessSyllables (const juce::String& word);     // spelling rule, for words not in the dictionary
}
