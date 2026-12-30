#include "MediaWindows.h"
#include <string_view>

namespace mixchive
{
    MediaTrim readMediaTrim (const juce::File& file)
    {
        using namespace juce;
        MediaTrim trim;
        FileInputStream in (file);
        if (! in.openedOk()) return trim;

        // The table of contents ("moov") is at the start or the end of the file.
        MemoryBlock moov;
        const auto total = in.getTotalLength();
        for (int64 at = 0; at + 8 <= total;)
        {
            in.setPosition (at);
            auto size = (int64) (uint32) in.readIntBigEndian();
            char name[4] {};
            in.read (name, 4);
            int64 head = 8;
            if (size == 1) { size = in.readInt64BigEndian(); head = 16; }
            else if (size == 0) size = total - at;
            if (size < head || size > total - at) return trim;
            if (std::memcmp (name, "moov", 4) == 0)
            {
                if (size > 64 * 1024 * 1024) return trim;
                in.readIntoMemoryBlock (moov, (ssize_t) (size - head));
                break;
            }
            at += size;
        }

        struct Box { const uint8* data = nullptr; size_t size = 0; };
        auto u32 = [] (const Box& b, size_t at) { return at + 4 <= b.size ? (int64) ByteOrder::bigEndianInt (b.data + at) : 0; };
        auto s64 = [] (const Box& b, size_t at) { return at + 8 <= b.size ? (int64) ByteOrder::bigEndianInt64 (b.data + at) : 0; };
        auto childrenOf = [&] (const Box& b, const char* name)
        {
            std::vector<Box> found;
            for (size_t at = 0; at + 8 <= b.size;)
            {
                auto size = (size_t) u32 (b, at);
                if (size < 8 || size > b.size - at) break;
                if (std::memcmp (b.data + at + 4, name, 4) == 0) found.push_back ({ b.data + at + 8, size - 8 });
                at += size;
            }
            return found;
        };
        auto child = [&] (const Box& b, const char* name) { auto f = childrenOf (b, name); return f.empty() ? Box() : f.front(); };

        const Box top { static_cast<const uint8*> (moov.getData()), moov.getSize() };
        if (top.size == 0) return trim;
        const auto mvhd = child (top, "mvhd");
        const auto movieScale = u32 (mvhd, mvhd.size > 0 && mvhd.data[0] == 1 ? 20 : 12);
        for (auto& trak : childrenOf (top, "trak"))
        {
            const auto mdia = child (trak, "mdia"), mdhd = child (mdia, "mdhd"), hdlr = child (mdia, "hdlr");
            if (hdlr.size < 12 || std::memcmp (hdlr.data + 8, "soun", 4) != 0 || mdhd.size < 20) continue;
            const bool longForm = mdhd.data[0] == 1;
            trim.rate = (double) u32 (mdhd, longForm ? 20 : 12);
            trim.whole = longForm ? s64 (mdhd, 24) : u32 (mdhd, 16);

            // An edit list: "play from here, this long" (the first entry that isn't a gap)
            const auto elst = child (child (trak, "edts"), "elst");
            const bool longEdit = elst.size > 0 && elst.data[0] == 1;
            for (int64 i = 0, n = jmin ((int64) 16, u32 (elst, 4)); i < n && movieScale > 0; ++i)
            {
                const auto at = (size_t) (8 + i * (longEdit ? 20 : 12));
                const auto duration = longEdit ? s64 (elst, at) : u32 (elst, at);
                const auto from = longEdit ? s64 (elst, at + 8) : (int64) (int32) u32 (elst, at + 4);
                if (from < 0) continue;
                trim.start = from;
                trim.length = (int64) std::llround ((double) duration * trim.rate / (double) movieScale);
                break;
            }
            break;
        }

        // What iTunes, Logic and afconvert write: " 00000000 <start> <end> <length> ..." in hex
        const std::string_view all (static_cast<const char*> (moov.getData()), moov.getSize());
        if (auto at = all.find ("iTunSMPB"); at != std::string_view::npos)
        {
            String text;
            for (auto i = at + 8; i < moov.getSize() && i < at + 200; ++i)
            {
                auto c = moov[i];
                if (c == ' ' || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F')) text << String::charToString ((juce_wchar) c);
                else if (text.trim().length() > 24) break;
                else text = {};
            }
            auto parts = StringArray::fromTokens (text.trim(), " ", {});
            if (parts.size() >= 4 && parts[3].getHexValue64() > 0)
            {
                trim.start = parts[1].getHexValue64();
                trim.length = parts[3].getHexValue64();
            }
        }
        // No start given: the silence may still be there, so cutting only the end could cut into the sound.
        if (trim.start <= 0 || trim.length < 0 || trim.start + trim.length > trim.whole + 4096) { trim.start = 0; trim.length = 0; }
        return trim;
    }
}

#if JUCE_LINUX
#include <cstdlib>

namespace mixchive
{
    using namespace juce;

    static File findFfmpeg()
    {
        for (auto* p : { "/usr/bin/ffmpeg", "/usr/local/bin/ffmpeg" })
            if (File (p).existsAsFile()) return File (p);
        if (auto* env = std::getenv ("PATH"))
            for (auto& dir : StringArray::fromTokens (String (env), ":", {}))
                if (auto f = File (dir).getChildFile ("ffmpeg"); f.existsAsFile())
                    return f;
        return {};
    }

    class LinuxMediaReader final : public AudioFormatReader
    {
    public:
        LinuxMediaReader (InputStream* in, const File& f) : AudioFormatReader (in, "M4A audio")
        {
            auto ffmpeg = findFfmpeg();
            if (! ffmpeg.existsAsFile()) return;

            tempWav = File::createTempFile (".wav");
            ChildProcess p;
            if (! p.start (StringArray { ffmpeg.getFullPathName(), "-y", "-v", "error",
                                         "-i", f.getFullPathName(),
                                         "-f", "wav", "-c:a", "pcm_f32le",
                                         tempWav.getFullPathName() }))
                return;
            if (! p.waitForProcessToFinish (60000) || p.getExitCode() != 0 || ! tempWav.existsAsFile())
                return;

            WavAudioFormat wavFmt;
            inner.reset (wavFmt.createReaderFor (new FileInputStream (tempWav), true));
            if (inner == nullptr || inner->lengthInSamples <= 0) return;

            sampleRate = inner->sampleRate;
            numChannels = inner->numChannels;
            bitsPerSample = inner->bitsPerSample;
            usesFloatingPointData = inner->usesFloatingPointData;
            lengthInSamples = inner->lengthInSamples;
            ok = true;
        }

        ~LinuxMediaReader() override
        {
            inner.reset();
            if (tempWav != File()) tempWav.deleteFile();
        }

        bool readSamples (int* const* dest, int numDest, int destOffset, int64 start, int num) override
        {
            if (inner == nullptr) return false;
            return inner->readSamples (dest, numDest, destOffset, start, num);
        }

        bool ok = false;

    private:
        File tempWav;
        std::unique_ptr<AudioFormatReader> inner;
    };

    class LinuxMediaFormat final : public AudioFormat
    {
    public:
        LinuxMediaFormat() : AudioFormat ("M4A audio", ".m4a .mp4 .aac") {}
        Array<int> getPossibleSampleRates() override   { return {}; }
        Array<int> getPossibleBitDepths() override     { return {}; }
        bool canDoStereo() override                    { return true; }
        bool canDoMono() override                      { return true; }
        bool isCompressed() override                   { return true; }

        AudioFormatReader* createReaderFor (InputStream* in, bool deleteOnFailure) override
        {
            if (auto* f = dynamic_cast<FileInputStream*> (in))
            {
                if (canHandleFile (f->getFile()))
                {
                    auto r = std::make_unique<LinuxMediaReader> (in, f->getFile());
                    if (r->ok) return r.release();
                    r->input = nullptr;
                }
            }
            if (deleteOnFailure) delete in;
            return nullptr;
        }

        AudioFormatWriter* createWriterFor (OutputStream*, double, unsigned int, int, const StringPairArray&, int) override { return nullptr; }
        using AudioFormat::createWriterFor;
    };

    AudioFormat* createMediaFormat()   { return new LinuxMediaFormat(); }

    void installMediaFormats()
    {
        AudioFormatManager::registerExtraFormats = [] (AudioFormatManager& m) { m.registerFormat (new LinuxMediaFormat(), false); };
    }

    bool encodeM4a (const File& wav, const File& m4a, String& error)
    {
        auto ffmpeg = findFfmpeg();
        if (! ffmpeg.existsAsFile()) { error = "M4A export needs ffmpeg installed"; return false; }
        m4a.deleteFile();
        ChildProcess p;
        if (! p.start (StringArray { ffmpeg.getFullPathName(), "-y", "-v", "error",
                                     "-i", wav.getFullPathName(),
                                     "-c:a", "aac", "-b:a", "192k",
                                     "-movflags", "+faststart",
                                     m4a.getFullPathName() }))
        {
            error = "couldn't start ffmpeg";
            return false;
        }
        if (! p.waitForProcessToFinish (120000) || p.getExitCode() != 0 || ! m4a.existsAsFile())
        {
            error = "ffmpeg couldn't encode the M4A";
            return false;
        }
        return true;
    }
}
#elif ! JUCE_WINDOWS
namespace mixchive
{
    void installMediaFormats() {}
    juce::AudioFormat* createMediaFormat() { return nullptr; }
    bool encodeM4a (const juce::File&, const juce::File&, juce::String& error) { error = "there's no AAC encoder on this system"; return false; }
}
#else

 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <combaseapi.h>
 #include <mfapi.h>
 #include <mfidl.h>
 #include <mfreadwrite.h>
 #include <mferror.h>
 #include <wrl/client.h>

namespace mixchive
{
    using namespace juce;
    using Microsoft::WRL::ComPtr;

    // Started once and left running: readers live and die on any thread.
    static bool mediaReady()
    {
        static const bool ok = []
        {
            if (LoadLibraryW (L"mfplat.dll") == nullptr || LoadLibraryW (L"mfreadwrite.dll") == nullptr) return false;   // Windows "N"
            CO_MTA_USAGE_COOKIE cookie;
            CoIncrementMTAUsage (&cookie);
            return SUCCEEDED (MFStartup (MF_VERSION, MFSTARTUP_LITE));
        }();
        return ok;
    }

    class MediaReader final : public AudioFormatReader
    {
    public:
        MediaReader (InputStream* in, const File& f) : AudioFormatReader (in, "M4A audio")
        {
            constexpr auto stream = (DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM;
            if (! mediaReady() || FAILED (MFCreateSourceReaderFromURL (f.getFullPathName().toWideCharPointer(), nullptr, &reader))) return;
            reader->SetStreamSelection ((DWORD) MF_SOURCE_READER_ALL_STREAMS, FALSE);
            reader->SetStreamSelection (stream, TRUE);

            ComPtr<IMFMediaType> want, got;
            MFCreateMediaType (&want);
            want->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            want->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_Float);
            if (FAILED (reader->SetCurrentMediaType (stream, nullptr, want.Get())) || FAILED (reader->GetCurrentMediaType (stream, &got))) return;
            UINT32 rate = 0, chans = 0;
            got->GetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
            got->GetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, &chans);

            PROPVARIANT v;
            PropVariantInit (&v);
            if (FAILED (reader->GetPresentationAttribute ((DWORD) MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &v))) return;
            auto length = (int64) v.uhVal.QuadPart;
            PropVariantClear (&v);
            if (rate == 0 || chans == 0 || length <= 0) return;

            sampleRate = rate;
            numChannels = chans;
            bitsPerSample = 32;
            usesFloatingPointData = true;
            lengthInSamples = (int64) std::llround ((double) length * rate / 1.0e7);

            // Windows plays the encoder's own silence too: leave it out. (Not if this Windows already did.)
            if (auto trim = readMediaTrim (f); trim.length > 0 && trim.rate > 0)
            {
                auto toHere = [&] (int64 v) { return (int64) std::llround ((double) v * rate / trim.rate); };
                if (lengthInSamples > toHere (trim.length) + 256)
                {
                    skip = toHere (trim.start);
                    lengthInSamples = jmin (lengthInSamples - skip, toHere (trim.length));
                    if (lengthInSamples <= 0) return;
                }
            }
            ok = true;
        }

        bool readSamples (int* const* dest, int numDest, int destOffset, int64 start, int num) override
        {
            clearSamplesBeyondAvailableLength (dest, numDest, destOffset, start, num, lengthInSamples);
            if (num <= 0) return true;
            start += skip;   // from here on, positions in what Windows plays

            // Going back, or far ahead: jump. (A little early: AAC needs a packet to get going.)
            if (start < blockStart || start > blockStart + blockLength() + (int64) sampleRate)
                jumpTo (start);

            while (num > 0)
            {
                auto from = start - blockStart;
                if (from < 0)   // a gap before the first sound: silence
                {
                    auto n = (int) jmin ((int64) num, -from);
                    copy (dest, numDest, destOffset, -1, n);
                    start += n; destOffset += n; num -= n;
                    continue;
                }
                if (auto n = (int) jmin ((int64) num, blockLength() - from); n > 0)
                {
                    copy (dest, numDest, destOffset, from, n);
                    start += n; destOffset += n; num -= n;
                    continue;
                }
                if (! nextBlock())
                {
                    copy (dest, numDest, destOffset, -1, num);
                    return true;
                }
            }
            return true;
        }

        bool ok = false;

    private:
        int64 blockLength() const   { return (int64) (block.size() / jmax (1u, numChannels)); }

        void copy (int* const* dest, int numDest, int offset, int64 from, int n)
        {
            for (int c = 0; c < numDest; ++c)
            {
                if (dest[c] == nullptr) continue;
                auto* d = reinterpret_cast<float*> (dest[c]) + offset;
                if (from < 0 || c >= (int) numChannels) { FloatVectorOperations::clear (d, n); continue; }
                for (int i = 0; i < n; ++i)
                    d[i] = block[(size_t) ((from + i) * numChannels + c)];
            }
        }

        void jumpTo (int64 sample)
        {
            PROPVARIANT v;
            PropVariantInit (&v);
            v.vt = VT_I8;
            v.hVal.QuadPart = (LONGLONG) ((double) jmax ((int64) 0, sample - 8192) * 1.0e7 / sampleRate);
            reader->SetCurrentPosition (GUID_NULL, v);
            block.clear();
            blockStart = 0;
            fresh = true;
        }

        bool nextBlock()
        {
            for (;;)
            {
                DWORD flags = 0;
                LONGLONG time = 0;
                ComPtr<IMFSample> s;
                if (FAILED (reader->ReadSample ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, &time, &s))
                     || (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR)) != 0)
                    return false;
                if (s == nullptr) continue;
                ComPtr<IMFMediaBuffer> b;
                BYTE* data = nullptr;
                DWORD bytes = 0;
                if (FAILED (s->ConvertToContiguousBuffer (&b)) || FAILED (b->Lock (&data, nullptr, &bytes))) return false;
                // Time stamps are rounded: only trust them after a jump, else blocks follow each other exactly.
                blockStart = fresh ? (int64) std::llround ((double) time * sampleRate / 1.0e7) : blockStart + blockLength();
                fresh = false;
                block.assign (reinterpret_cast<float*> (data), reinterpret_cast<float*> (data) + bytes / sizeof (float));
                b->Unlock();
                return true;
            }
        }

        ComPtr<IMFSourceReader> reader;
        std::vector<float> block;
        int64 blockStart = 0, skip = 0;
        bool fresh = true;
    };

    class MediaFormat final : public AudioFormat
    {
    public:
        MediaFormat() : AudioFormat ("M4A audio", ".m4a .mp4 .aac") {}
        Array<int> getPossibleSampleRates() override   { return {}; }
        Array<int> getPossibleBitDepths() override     { return {}; }
        bool canDoStereo() override                    { return true; }
        bool canDoMono() override                      { return true; }
        bool isCompressed() override                   { return true; }

        AudioFormatReader* createReaderFor (InputStream* in, bool deleteOnFailure) override
        {
            if (auto* f = dynamic_cast<FileInputStream*> (in))
            {
                // Every format is tried on every file: only look at those that are ours.
                if (canHandleFile (f->getFile()))
                {
                    auto r = std::make_unique<MediaReader> (in, f->getFile());
                    if (r->ok) return r.release();
                    r->input = nullptr;
                }
            }
            if (deleteOnFailure) delete in;
            return nullptr;
        }

        AudioFormatWriter* createWriterFor (OutputStream*, double, unsigned int, int, const StringPairArray&, int) override { return nullptr; }
        using AudioFormat::createWriterFor;
    };

    AudioFormat* createMediaFormat()   { return new MediaFormat(); }

    void installMediaFormats()
    {
        AudioFormatManager::registerExtraFormats = [] (AudioFormatManager& m) { m.registerFormat (new MediaFormat(), false); };
    }

    bool encodeM4a (const File& wav, const File& m4a, String& error)
    {
        if (! mediaReady()) { error = "Windows' Media Feature Pack is missing"; return false; }
        std::unique_ptr<AudioFormatReader> in (WavAudioFormat().createReaderFor (new FileInputStream (wav), true));
        if (in == nullptr || in->lengthInSamples <= 0) { error = "the WAV can't be read"; return false; }

        // Windows' encoder takes 44.1 and 48 kHz.
        auto rate = in->sampleRate == 44100.0 ? 44100 : 48000;
        auto total = (int64) std::llround ((double) in->lengthInSamples * rate / in->sampleRate);
        AudioFormatReaderSource source (in.get(), false);
        ResamplingAudioSource resampled (&source, false, 2);
        resampled.setResamplingRatio (in->sampleRate / rate);
        constexpr int size = 4096;
        resampled.prepareToPlay (size, rate);

        HRESULT hr = S_OK;
        auto good = [&] (HRESULT h, const char* what)
        {
            if (SUCCEEDED (h)) return true;
            hr = h;
            error = "Windows couldn't " + String (what) + ", " + String::toHexString ((int) h);
            return false;
        };

        m4a.deleteFile();
        ComPtr<IMFAttributes> a;
        ComPtr<IMFSinkWriter> sink;
        MFCreateAttributes (&a, 2);
        a->SetUINT32 (MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
        a->SetGUID (MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
        if (! good (MFCreateSinkWriterFromURL (m4a.getFullPathName().toWideCharPointer(), nullptr, a.Get(), &sink), "create the file")) return false;

        auto type = [&] (const GUID& kind)
        {
            ComPtr<IMFMediaType> t;
            MFCreateMediaType (&t);
            t->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            t->SetGUID (MF_MT_SUBTYPE, kind);
            t->SetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, (UINT32) rate);
            t->SetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, 2);
            t->SetUINT32 (MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
            return t;
        };
        auto aac = type (MFAudioFormat_AAC), pcm = type (MFAudioFormat_PCM);
        aac->SetUINT32 (MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000);
        pcm->SetUINT32 (MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
        pcm->SetUINT32 (MF_MT_AUDIO_AVG_BYTES_PER_SECOND, (UINT32) rate * 4);
        DWORD stream = 0;
        if (! good (sink->AddStream (aac.Get(), &stream), "set up AAC")
             || ! good (sink->SetInputMediaType (stream, pcm.Get(), nullptr), "set up the sound")
             || ! good (sink->BeginWriting(), "start")) return false;

        AudioBuffer<float> buffer (2, size);
        for (int64 at = 0; at < total;)
        {
            auto n = (int) jmin ((int64) size, total - at);
            resampled.getNextAudioBlock (AudioSourceChannelInfo (&buffer, 0, n));

            ComPtr<IMFMediaBuffer> b;
            ComPtr<IMFSample> s;
            BYTE* d = nullptr;
            if (! good (MFCreateMemoryBuffer ((DWORD) n * 4, &b), "get memory") || ! good (b->Lock (&d, nullptr, nullptr), "get memory")) return false;
            auto* out = reinterpret_cast<int16*> (d);
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < n; ++i)
                    out[i * 2 + c] = (int16) roundToInt (jlimit (-1.0f, 1.0f, buffer.getSample (c, i)) * 32767.0f);
            b->Unlock();
            b->SetCurrentLength ((DWORD) n * 4);
            MFCreateSample (&s);
            s->AddBuffer (b.Get());
            s->SetSampleTime (at * 10000000 / rate);
            s->SetSampleDuration ((LONGLONG) n * 10000000 / rate);
            if (! good (sink->WriteSample (stream, s.Get()), "write")) return false;
            at += n;
        }
        return good (sink->Finalize(), "finish the file") && m4a.existsAsFile();
    }
}
#endif
