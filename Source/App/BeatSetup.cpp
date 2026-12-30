#include "BeatSetup.h"
#include <regex>

namespace mixchive::beat
{
    using namespace juce;

    namespace
    {
        int rootOf (char letter, const std::string& accidental)
        {
            static const int naturals[] = { 9, 11, 0, 2, 4, 5, 7 };   // A B C D E F G
            auto root = naturals[std::toupper (letter) - 'A'];
            if (accidental == "#" || accidental == "sharp") root += 1;
            if (accidental == "b" || accidental == "flat")  root += 11;
            return root % 12;
        }
    }

    NameInfo parseName (const String& fileName)
    {
        NameInfo info;
        // Curly quotes and the sharp/flat signs become plain ASCII, so the patterns below stay byte-simple.
        auto name = fileName.replaceCharacter ('_', ' ')
                            .replace (CharPointer_UTF8 ("\xe2\x80\x9c"), "\"").replace (CharPointer_UTF8 ("\xe2\x80\x9d"), "\"")
                            .replace (CharPointer_UTF8 ("\xe2\x80\x98"), "'").replace (CharPointer_UTF8 ("\xe2\x80\x99"), "'")
                            .replace (CharPointer_UTF8 ("\xe2\x99\xaf"), "#").replace (CharPointer_UTF8 ("\xe2\x99\xad"), "b")
                            .trim();
        std::string text = name.toStdString();
        std::smatch m;
        auto lower = name.toLowerCase();
        std::string cleaned = text;

        // Tempo: "142bpm", "142 BPM", "bpm 142", "142-bpm"
        static const std::regex bpmAfter (R"((\d{2,3})\s*-?\s*bpm)", std::regex::icase);
        static const std::regex bpmBefore (R"(bpm\s*[:\-]?\s*(\d{2,3}))", std::regex::icase);
        for (auto* re : { &bpmAfter, &bpmBefore })
            if (std::regex_search (text, m, *re))
            {
                auto v = std::stod (m[1].str());
                if (v >= 50.0 && v <= 220.0)
                {
                    info.bpm = v;
                    cleaned = std::regex_replace (cleaned, *re, " ");
                    break;
                }
            }

        // Key: "F#m", "Bbmin", "C# minor", "A major", "Ebmaj". A bare "Am"/"Em" only counts when the
        // name clearly talks music ("bpm" or "key" in it), so a title like "I Am" isn't read as A minor.
        auto talksMusic = lower.contains ("bpm") || lower.contains ("key");
        static const std::regex keyRe (R"((^|[\s\(\[\-_,|])([A-G])\s?(#|b|sharp|flat)?\s?(minor|major|min|maj|m)(?=$|[\s\)\]\-_,|]))");
        auto begin = std::sregex_iterator (text.begin(), text.end(), keyRe);
        for (auto it = begin; it != std::sregex_iterator(); ++it)
        {
            auto& km = *it;
            auto accidental = km[3].str();
            auto quality = km[4].str();
            auto bare = accidental.empty() && quality == "m";
            if (bare && ! talksMusic) continue;
            info.keyRoot = rootOf (km[2].str()[0], accidental);
            info.minor = quality.rfind ("min", 0) == 0 || quality == "m";
            auto pos = cleaned.find (km[0].str());
            if (pos != std::string::npos) cleaned.replace (pos, (size_t) km[0].length(), km[1].str() + " ");   // keep a "(" in front
            break;
        }
        if (info.keyRoot < 0)
        {
            static const std::regex keyWord (R"(key\s*(of)?\s*[:\-]?\s*([A-G])\s?(#|b)?\b)", std::regex::icase);
            if (std::regex_search (text, m, keyWord))
            {
                info.keyRoot = rootOf (m[2].str()[0], m[3].str());
                info.minor = false;
                cleaned = std::regex_replace (cleaned, keyWord, " ");
            }
        }

        // Title: a quoted name wins ('Night', "Night"), but not an apostrophe inside a word ("Don't").
        static const std::regex quoted (R"((^|[\s\-\(\[])['"]([^'"]{2,60})['"](?=$|[\s\-\)\]]))");
        if (std::regex_search (text, m, quoted))
        {
            info.title = String (m[2].str()).trim();
            return info;
        }

        // Otherwise drop the bracketed bits, "prod. by", "type beat" parts and [FREE] tags.
        static const std::regex brackets (R"(\[[^\]]*\]|\([^\)]*\)|\{[^\}]*\})");
        static const std::regex prod (R"(\b(prod\.?|produced)\s*(by)?\b.*$)", std::regex::icase);
        static const std::regex tags (R"(\b(free|instrumental|beat)\b)", std::regex::icase);
        cleaned = std::regex_replace (cleaned, brackets, " ");
        cleaned = std::regex_replace (cleaned, prod, " ");

        StringArray parts;
        parts.addTokens (String (cleaned), "-|", "");
        String title;
        for (int i = parts.size(); --i >= 0;)
        {
            auto part = parts[i];
            if (part.containsIgnoreCase ("type beat")) continue;
            part = String (std::regex_replace (part.toStdString(), tags, " ")).trim().trimCharactersAtEnd (",;:").trim();
            while (part.contains ("  ")) part = part.replace ("  ", " ");
            if (part.length() >= 2) { title = part; break; }
        }
        info.title = title.isNotEmpty() ? title : name;
        return info;
    }

    double leadingSilenceSeconds (const File& f)
    {
        AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> reader (fm.createReaderFor (f));
        if (reader == nullptr || reader->sampleRate <= 0.0) return 0.0;

        auto maxSamples = (int) std::min<int64> (reader->lengthInSamples, (int64) (reader->sampleRate * 3.0));
        AudioBuffer<float> buf ((int) jmin (2u, reader->numChannels), maxSamples);
        reader->read (&buf, 0, maxSamples, 0, true, buf.getNumChannels() > 1);
        const float threshold = Decibels::decibelsToGain (-50.0f);
        for (int i = 0; i < maxSamples; ++i)
            for (int ch = 0; ch < buf.getNumChannels(); ++ch)
                if (std::abs (buf.getSample (ch, i)) > threshold)
                    return i / reader->sampleRate;
        return 0.0;   // 3 s of silence (or empty): leave it alone
    }
}
