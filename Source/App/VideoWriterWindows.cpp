// Media Foundation (part of Windows) makes the MP4. Its DLLs load only when a video is made
// (/DELAYLOAD), so KORD also starts on Windows "N" editions, which come without them.
#include "VideoWriter.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <mfapi.h>
 #include <mfidl.h>
 #include <mfreadwrite.h>
 #include <mferror.h>
 #include <codecapi.h>
 #include <wrl/client.h>

namespace mixchive
{
    using namespace juce;
    using Microsoft::WRL::ComPtr;

    static bool mediaFoundationInstalled()
    {
        static const bool ok = LoadLibraryW (L"mfplat.dll") != nullptr && LoadLibraryW (L"mfreadwrite.dll") != nullptr;
        return ok;
    }

    struct MediaFoundation
    {
        MediaFoundation()
        {
            com = SUCCEEDED (CoInitializeEx (nullptr, COINIT_MULTITHREADED));
            started = SUCCEEDED (MFStartup (MF_VERSION, MFSTARTUP_LITE));
        }
        ~MediaFoundation()   { if (started) MFShutdown(); if (com) CoUninitialize(); }
        bool com = false, started = false;
    };

    class WindowsVideoWriter final : public VideoWriter
    {
    public:
        explicit WindowsVideoWriter (const Settings& s) : settings (s) {}

        ~WindowsVideoWriter() override
        {
            sink.Reset();
            if (! finished) settings.file.deleteFile();
        }

        bool open()
        {
            if (! mf.started) { error = "Windows' video parts didn't start."; return false; }
            settings.file.deleteFile();
            ComPtr<IMFAttributes> a;
            MFCreateAttributes (&a, 3);
            a->SetUINT32 (MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, FALSE);   // the software encoder: same result on every PC
            a->SetUINT32 (MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
            a->SetGUID (MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
            if (! ok (MFCreateSinkWriterFromURL (settings.file.getFullPathName().toWideCharPointer(), nullptr, a.Get(), &sink), "create the file")) return false;

            auto picture = [this] (ComPtr<IMFMediaType>& t, const GUID& kind)
            {
                MFCreateMediaType (&t);
                t->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Video);
                t->SetGUID (MF_MT_SUBTYPE, kind);
                t->SetUINT32 (MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
                MFSetAttributeSize (t.Get(), MF_MT_FRAME_SIZE, (UINT32) settings.width, (UINT32) settings.height);
                MFSetAttributeRatio (t.Get(), MF_MT_FRAME_RATE, (UINT32) settings.fps, 1);
                MFSetAttributeRatio (t.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
                t->SetUINT32 (MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
                t->SetUINT32 (MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
                t->SetUINT32 (MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
                t->SetUINT32 (MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
            };
            ComPtr<IMFMediaType> out, in;
            picture (out, MFVideoFormat_H264);
            out->SetUINT32 (MF_MT_AVG_BITRATE, (UINT32) settings.bitrate);
            out->SetUINT32 (MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Main);
            if (! ok (sink->AddStream (out.Get(), &videoStream), "set up H.264")) return false;
            picture (in, MFVideoFormat_NV12);
            if (! ok (sink->SetInputMediaType (videoStream, in.Get(), nullptr), "set up the picture")) return false;

            if (settings.audio != nullptr && settings.audio->getNumSamples() > 0)
            {
                ComPtr<IMFMediaType> aac, pcm;
                auto sound = [] (ComPtr<IMFMediaType>& t)
                {
                    MFCreateMediaType (&t);
                    t->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio);
                    t->SetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, (UINT32) audioRate);
                    t->SetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, 2);
                    t->SetUINT32 (MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
                };
                sound (aac);
                sound (pcm);
                aac->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_AAC);
                aac->SetUINT32 (MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000);   // 192 kbps, the most Windows' encoder does
                pcm->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_PCM);
                pcm->SetUINT32 (MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
                pcm->SetUINT32 (MF_MT_AUDIO_AVG_BYTES_PER_SECOND, (UINT32) audioRate * 4);
                if (! ok (sink->AddStream (aac.Get(), &soundStream), "set up AAC")) return false;
                if (! ok (sink->SetInputMediaType (soundStream, pcm.Get(), nullptr), "set up the sound")) return false;
                hasSound = true;
            }
            return ok (sink->BeginWriting(), "start");
        }

        bool addFrame (const Image& img) override
        {
            if (! pumpSound ((double) frames / settings.fps + 0.5)) return false;
            auto w = settings.width, h = settings.height;
            auto wrote = write (videoStream, (DWORD) (w * h * 3 / 2), timeOf (frames), timeOf (frames + 1) - timeOf (frames), [&] (BYTE* d)
            {
                // BGRA to NV12, BT.709 video range
                const Image::BitmapData bits (img, Image::BitmapData::readOnly);
                auto* uv = d + w * h;
                for (int y = 0; y < h; ++y)
                {
                    auto* p = bits.getLinePointer (y);
                    for (int x = 0; x < w; ++x, p += 4)
                        d[y * w + x] = (BYTE) (16 + ((47 * p[2] + 157 * p[1] + 16 * p[0] + 128) >> 8));
                }
                for (int y = 0; y + 1 < h; y += 2)
                {
                    auto* p = bits.getLinePointer (y); auto* q = bits.getLinePointer (y + 1);
                    for (int x = 0; x + 1 < w; x += 2, p += 8, q += 8)
                    {
                        auto b = (p[0] + p[4] + q[0] + q[4] + 2) >> 2, g = (p[1] + p[5] + q[1] + q[5] + 2) >> 2, r = (p[2] + p[6] + q[2] + q[6] + 2) >> 2;
                        uv[(y / 2) * w + x]     = (BYTE) jlimit (16, 240, 128 + ((-26 * r - 86 * g + 112 * b + 128) >> 8));
                        uv[(y / 2) * w + x + 1] = (BYTE) jlimit (16, 240, 128 + ((112 * r - 102 * g - 10 * b + 128) >> 8));
                    }
                }
            });
            if (wrote) ++frames;
            return wrote;
        }

        bool finish() override
        {
            if (! pumpSound (std::numeric_limits<double>::max())) return false;
            finished = ok (sink->Finalize(), "finish the file");
            sink.Reset();
            return finished;
        }

    private:
        LONGLONG timeOf (int64 frame) const   { return frame * 10000000 / settings.fps; }

        bool pumpSound (double untilSeconds)
        {
            if (! hasSound) return true;
            auto& a = *settings.audio;
            while (soundPos < a.getNumSamples() && soundPos / audioRate < untilSeconds)
            {
                auto n = jmin (4800, a.getNumSamples() - soundPos);
                auto at = [] (int s) { return (LONGLONG) s * 10000000 / (LONGLONG) audioRate; };
                if (! write (soundStream, (DWORD) n * 4, at (soundPos), at (soundPos + n) - at (soundPos), [&] (BYTE* d)
                    {
                        auto* s = reinterpret_cast<int16*> (d);
                        for (int c = 0; c < 2; ++c)
                            for (int i = 0; i < n; ++i)
                                s[i * 2 + c] = (int16) roundToInt (jlimit (-1.0f, 1.0f, a.getSample (jmin (c, a.getNumChannels() - 1), soundPos + i)) * 32767.0f);
                    }))
                    return false;
                soundPos += n;
            }
            return true;
        }

        template <typename Fill>
        bool write (DWORD stream, DWORD bytes, LONGLONG time, LONGLONG length, Fill&& fill)
        {
            ComPtr<IMFMediaBuffer> b;
            ComPtr<IMFSample> s;
            BYTE* d = nullptr;
            if (! ok (MFCreateMemoryBuffer (bytes, &b), "get memory") || ! ok (b->Lock (&d, nullptr, nullptr), "get memory")) return false;
            fill (d);
            b->Unlock();
            b->SetCurrentLength (bytes);
            MFCreateSample (&s);
            s->AddBuffer (b.Get());
            s->SetSampleTime (time);
            s->SetSampleDuration (length);
            return ok (sink->WriteSample (stream, s.Get()), "write");
        }

        bool ok (HRESULT hr, const char* what)
        {
            if (SUCCEEDED (hr)) return true;
            error = "Windows couldn't " + String (what) + " (" + String::toHexString ((int) hr) + ").";
            return false;
        }

        MediaFoundation mf;   // first in, last out
        Settings settings;
        ComPtr<IMFSinkWriter> sink;
        DWORD videoStream = 0, soundStream = 0;
        int64 frames = 0;
        int soundPos = 0;
        bool hasSound = false, finished = false;
    };

    std::unique_ptr<VideoWriter> VideoWriter::create (const Settings& s, String& error)
    {
        if (! mediaFoundationInstalled())
        {
            error = "Windows' Media Feature Pack is missing. Add it in Settings > Apps > Optional features, then try again.";
            return {};
        }
        auto w = std::make_unique<WindowsVideoWriter> (s);
        if (w->open()) return w;
        error = w->error;
        return {};
    }

    VideoInfo readVideoInfo (const File& f, double)
    {
        VideoInfo info;
        if (! mediaFoundationInstalled()) return info;
        MediaFoundation mf;
        ComPtr<IMFSourceReader> r;
        if (! mf.started || FAILED (MFCreateSourceReaderFromURL (f.getFullPathName().toWideCharPointer(), nullptr, &r))) return info;
        PROPVARIANT v;
        PropVariantInit (&v);
        if (SUCCEEDED (r->GetPresentationAttribute ((DWORD) MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &v)))
            info.seconds = (double) v.uhVal.QuadPart / 1.0e7;
        PropVariantClear (&v);
        ComPtr<IMFMediaType> t;
        if (SUCCEEDED (r->GetNativeMediaType ((DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &t)))
        {
            UINT32 a = 0, b = 0;
            MFGetAttributeSize (t.Get(), MF_MT_FRAME_SIZE, &a, &b); info.width = (int) a; info.height = (int) b;
            MFGetAttributeRatio (t.Get(), MF_MT_FRAME_RATE, &a, &b); info.fps = b > 0 ? (double) a / b : 0.0;
        }
        t.Reset();
        if (SUCCEEDED (r->GetNativeMediaType ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, &t))) info.audioSeconds = info.seconds;
        return info;
    }
}
#elif JUCE_LINUX
 #include <juce_audio_formats/juce_audio_formats.h>
 #include <cstdlib>
 #include <cstring>
 #include <cerrno>
 #include <csignal>
 #include <fcntl.h>
 #include <mutex>
 #include <unistd.h>
 #include <sys/wait.h>
 #include <vector>

namespace mixchive
{
    using namespace juce;

    static File findVideoTool (const char* name)
    {
        for (auto* dir : { "/usr/bin", "/usr/local/bin" })
            if (auto f = File (dir).getChildFile (name); f.existsAsFile())
                return f;
        if (auto* env = std::getenv ("PATH"))
            for (auto& dir : StringArray::fromTokens (String (env), ":", {}))
                if (auto f = File (dir).getChildFile (name); f.existsAsFile())
                    return f;
        return {};
    }

    class LinuxVideoWriter final : public VideoWriter
    {
    public:
        explicit LinuxVideoWriter (const Settings& s) : settings (s) {}

        ~LinuxVideoWriter() override
        {
            cleanupProcess (true);
            if (tempAudio != File()) tempAudio.deleteFile();
            if (! finished) settings.file.deleteFile();
        }

        bool open()
        {
            auto ffmpeg = findVideoTool ("ffmpeg");
            if (! ffmpeg.existsAsFile())
            {
                error = "Making videos on Linux needs ffmpeg installed.";
                return false;
            }

            static std::once_flag sigpipeOnce;
            std::call_once (sigpipeOnce, [] { std::signal (SIGPIPE, SIG_IGN); });

            settings.file.deleteFile();

            if (settings.audio != nullptr && settings.audio->getNumSamples() > 0)
            {
                tempAudio = File::createTempFile (".wav");
                WavAudioFormat wav;
                std::unique_ptr<AudioFormatWriter> writer (wav.createWriterFor (new FileOutputStream (tempAudio),
                                                                                 audioRate,
                                                                                 (unsigned int) settings.audio->getNumChannels(),
                                                                                 16, {}, 0));
                if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (*settings.audio, 0, settings.audio->getNumSamples()))
                {
                    error = "Couldn't prepare the video's audio.";
                    return false;
                }
            }

            int pipefd[2] { -1, -1 };
            if (::pipe (pipefd) != 0)
            {
                error = "Couldn't open a pipe to ffmpeg.";
                return false;
            }

            std::vector<std::string> args {
                ffmpeg.getFullPathName().toStdString(),
                "-y", "-v", "error",
                "-f", "rawvideo",
                "-pix_fmt", "bgra",
                "-s", std::to_string (settings.width) + "x" + std::to_string (settings.height),
                "-r", std::to_string (settings.fps),
                "-i", "pipe:0"
            };
            if (tempAudio.existsAsFile())
            {
                args.push_back ("-i");
                args.push_back (tempAudio.getFullPathName().toStdString());
            }
            args.insert (args.end(), {
                "-c:v", "libx264",
                "-preset", "veryfast",
                "-pix_fmt", "yuv420p",
                "-b:v", std::to_string (settings.bitrate)
            });
            if (tempAudio.existsAsFile())
                args.insert (args.end(), { "-c:a", "aac", "-b:a", "192k" });
            args.insert (args.end(), {
                "-movflags", "+faststart",
                settings.file.getFullPathName().toStdString()
            });

            std::vector<char*> argv;
            argv.reserve (args.size() + 1);
            for (auto& a : args) argv.push_back (a.data());
            argv.push_back (nullptr);

            pid = ::fork();
            if (pid < 0)
            {
                ::close (pipefd[0]);
                ::close (pipefd[1]);
                error = "Couldn't start ffmpeg.";
                return false;
            }
            if (pid == 0)
            {
                ::dup2 (pipefd[0], STDIN_FILENO);
                ::close (pipefd[0]);
                ::close (pipefd[1]);
                if (int devnull = ::open ("/dev/null", O_WRONLY); devnull >= 0)
                {
                    ::dup2 (devnull, STDOUT_FILENO);
                    ::dup2 (devnull, STDERR_FILENO);
                    ::close (devnull);
                }
                ::execvp (argv[0], argv.data());
                ::_exit (127);
            }

            ::close (pipefd[0]);
            writeFd = pipefd[1];
            return true;
        }

        bool addFrame (const Image& img) override
        {
            if (writeFd < 0) return false;
            const Image::BitmapData bits (img, Image::BitmapData::readOnly);
            const size_t rowBytes = (size_t) settings.width * 4;
            for (int y = 0; y < settings.height; ++y)
            {
                const auto* ptr = bits.getLinePointer (y);
                size_t left = rowBytes;
                while (left > 0)
                {
                    auto wrote = ::write (writeFd, ptr, left);
                    if (wrote < 0)
                    {
                        if (errno == EINTR) continue;
                        error = "ffmpeg stopped while writing frames.";
                        return false;
                    }
                    ptr += wrote;
                    left -= (size_t) wrote;
                }
            }
            return true;
        }

        bool finish() override
        {
            auto rc = cleanupProcess (false);
            if (tempAudio != File()) { tempAudio.deleteFile(); tempAudio = File(); }
            finished = (rc == 0) && settings.file.existsAsFile();
            if (! finished && error.isEmpty()) error = "ffmpeg couldn't finish the video.";
            return finished;
        }

    private:
        int cleanupProcess (bool aborting)
        {
            if (writeFd >= 0) { ::close (writeFd); writeFd = -1; }
            if (pid <= 0) return -1;
            if (aborting) ::kill (pid, SIGTERM);
            int status = 0;
            while (::waitpid (pid, &status, 0) < 0 && errno == EINTR) {}
            pid = -1;
            return WIFEXITED (status) ? WEXITSTATUS (status) : -1;
        }

        Settings settings;
        File tempAudio;
        pid_t pid = -1;
        int writeFd = -1;
        bool finished = false;
    };

    std::unique_ptr<VideoWriter> VideoWriter::create (const Settings& s, String& error)
    {
        auto w = std::make_unique<LinuxVideoWriter> (s);
        if (w->open()) return w;
        error = w->error;
        return {};
    }

    VideoInfo readVideoInfo (const File& f, double)
    {
        VideoInfo info;
        auto ffprobe = findVideoTool ("ffprobe");
        if (! ffprobe.existsAsFile() || ! f.existsAsFile()) return info;

        ChildProcess p;
        if (! p.start (StringArray { ffprobe.getFullPathName(), "-v", "error",
                                     "-show_entries", "stream=codec_type,width,height,r_frame_rate,duration",
                                     "-of", "default=noprint_wrappers=1",
                                     f.getFullPathName() }))
            return info;
        auto out = p.readAllProcessOutput();
        if (! p.waitForProcessToFinish (15000) || p.getExitCode() != 0) return info;

        String kind;
        for (auto& line : StringArray::fromLines (out))
        {
            auto k = line.upToFirstOccurrenceOf ("=", false, false).trim();
            auto v = line.fromFirstOccurrenceOf ("=", false, false).trim();
            if (k == "codec_type") { kind = v; continue; }
            if (kind == "video")
            {
                if (k == "width") info.width = v.getIntValue();
                else if (k == "height") info.height = v.getIntValue();
                else if (k == "duration") info.seconds = v.getDoubleValue();
                else if (k == "r_frame_rate")
                {
                    auto num = v.upToFirstOccurrenceOf ("/", false, false).getDoubleValue();
                    auto den = v.fromFirstOccurrenceOf ("/", false, false).getDoubleValue();
                    info.fps = den > 0.0 ? num / den : num;
                }
            }
            else if (kind == "audio")
            {
                if (k == "duration") info.audioSeconds = v.getDoubleValue();
            }
        }
        return info;
    }
}
#endif
