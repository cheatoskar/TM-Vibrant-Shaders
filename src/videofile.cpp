#include "videofile.h"
#include "modules/modules.h"
#include "audio.h"
#include "clips/race.h"
#include "config.h"
#include "engine.h"
#include "log.h"
#include "loopback.h"
#include "oalrender.h"
#include "oalsoft.h"
#include "perfcpu.h"
#include "photo.h"
#include "plugin.h"
#include "soundcapture.h"
#include "videoencoder.h"
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace tmshaders {
namespace videofile {
namespace {

// One export (normally one at a time; the game's file object is the key).
struct Export {
    void* file = nullptr;
    std::wstring avi;               // the game's .avi
    std::unique_ptr<venc::Encoder> encoder;
    bool video = false;             // the encoder takes the frames
    bool refused = false;           // the game's AVI is written (VideoCodec 0, or the encoder failed)
    int width = 0, height = 0, bpp = 3; // the game's frames
    double fps = 0.0;
    OwnFormat own;                  // what the encoder takes (its size: the crop of the game's)
    bool ownFrames = false;         // VideoOwnFrames: the plugin's frames are wanted
    WAVEFORMATEX sound{};
    bool hasSound = false;
    std::vector<char> early;        // sound that came before the encoder (it opens with the video)
    // The frames that went in: the plugin's, the game's (no frame of the plugin yet), and the
    // plugin's that came between two of the game's writes (the last of them went in).
    int fromPlugin = 0, fromGame = 0;
    bool readbackSkipped = false;   // the game skipped reading this frame back (the mod's goes in)
    int staleFrames = 0;            // ... and the mod's frame failed after all: the last read image went in
    // The 2006 engine (ESWC, Sunrise, Original): its sound pass records the default recording device
    // with DirectSound capture (no OpenAL there for soundcapture.cpp). The MP4 gets the game's own sound
    // instead, from WASAPI loopback started with the game's capture (its AudioOpen), as many frames as
    // the game writes each time, so the length and the moment stay the game's. The .avi keeps the game's.
    std::unique_ptr<loopback::Capture> loop;
    int loopRate = 0, loopChannels = 0;
    bool loopStarted = false;
    std::vector<int16_t> loopBuffer;
    // The sound rendered with the frames (VideoSoundRender): the game's sound pass is off for this
    // export (its dialog's button, given back at the close), each frame on the video's clock mixes
    // its step of sound. It goes into the encoder as far as the video frames written cover it, so
    // the sound ends with the picture (frames stepped after the last write leave none behind).
    bool rendered = false;
    std::vector<int16_t> pending;    // mixed, not yet covered by written frames
    oalsoft::StepClock clock;        // the game's clock over the frames on the video's clock, in sound frames
    int64_t soundWritten = 0;        // sound frames in the encoder
    // The export's timing (the log at the close), wall time from the first written video frame on: DoShoot
    // steps its clock from the moment its dialog opens, and a dialog left open for 2:40 min showed 212 ms a
    // frame instead of 51 (my test 2026-12-17). stepped counts the engine frames on the video's clock after
    // the first write, steppedAtLastWrite those up to the last one; the CPU's split is the one at the last write.
    unsigned stepped = 0, steppedAtLastWrite = 0;
    int64_t firstWrite = 0, lastWrite = 0, closing = 0;
    perfcpu::Totals cpu;
};
std::vector<Export> g_exports;
FrameSource g_source;

int written(const Export& e) {
    return e.fromPlugin + e.fromGame;
}

// The rendered sound up to what the written frames cover (the end of the last written frame).
void writeRendered(Export& e) {
    if (!e.rendered || !e.encoder || e.fps <= 0.0) return;
    const int channels = oalrender::channels();
    const int64_t due = oalsoft::framesCovering(written(e), e.fps);
    const int64_t have = static_cast<int64_t>(e.pending.size() / static_cast<size_t>(channels));
    const int64_t n = (std::min)(due - e.soundWritten, have);
    if (n <= 0) return;
    e.encoder->writeAudio(e.pending.data(), static_cast<size_t>(n) * channels * sizeof(int16_t));
    e.pending.erase(e.pending.begin(), e.pending.begin() + static_cast<ptrdiff_t>(n * channels));
    e.soundWritten += n;
}

// The sound pass is the game's again (its button as the player left it), the live sound too.
void giveSoundBack(Export& e, const char* why) {
    if (!e.rendered) return;
    e.rendered = false;
    e.hasSound = false;
    e.pending.clear();
    oalrender::setExporting(false);
    audio::exportEnd();
    const bool restored = engine::setVideoSound(true);
    if (why) TMVS_LOG("video file: %s: the game records the sound in real time after the frames%s", why, restored ? "" : " (its sound button could not be set back)");
}

Export* find(void* file) {
    for (Export& e : g_exports) {
        if (e.file == file) return &e;
    }
    return nullptr;
}

Export& findOrAdd(void* file) {
    if (Export* e = find(file)) return *e;
    g_exports.emplace_back();
    g_exports.back().file = file;
    return g_exports.back();
}

std::string narrow(const std::wstring& text) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string out(n > 0 ? n - 1 : 0, '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, &out[0], n, nullptr, nullptr);
    return out;
}

bool exists(const std::wstring& path) {
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

// The MP4 beside the game's .avi; without one, TMVS\videos. Never over an earlier one: the game
// picks its next free .avi name, and the empty .avi is deleted after each export, so the game
// names every export Video02.avi again. Its number goes up past every .mp4 and .avi already
// there (Video02 -> Video03.mp4), as the game's own numbering would; a name without a number gets
// _2, _3. The game still says its .avi's name at the end, the screen says the MP4's.
std::wstring mp4Path(const std::wstring& avi) {
    if (avi.size() > 4 && _wcsicmp(avi.c_str() + avi.size() - 4, L".avi") == 0) {
        const std::wstring stem = avi.substr(0, avi.size() - 4);
        // The game's default "VideoNN.avi": the map's name and the time instead (a name typed in its dialog stays).
        const size_t slash = stem.find_last_of(L"\\/");
        const std::wstring base = slash == std::wstring::npos ? stem : stem.substr(slash + 1);
        size_t letters = base.size();
        while (letters > 0 && (iswdigit(base[letters - 1]) || base[letters - 1] == L'_' || base[letters - 1] == L' ')) letters--;
        if (Config::get().mapFileNames && slash != std::wstring::npos && _wcsicmp(base.substr(0, letters).c_str(), L"video") == 0) {
            const std::wstring mapStem = clips::captureStemNow();
            if (!mapStem.empty()) return clips::uniqueFilePath(stem.substr(0, slash), mapStem, L".mp4", [](const std::wstring& p) {
                return exists(p) || exists(p.substr(0, p.size() - 4) + L".avi");
            });
        }
        size_t digits = stem.size();
        while (digits > 0 && iswdigit(stem[digits - 1])) digits--;
        if (digits < stem.size() && stem.size() - digits <= 6) {
            const std::wstring prefix = stem.substr(0, digits);
            const int width = static_cast<int>(stem.size() - digits);
            for (int n = _wtoi(stem.c_str() + digits); n < 1000000; n++) {
                wchar_t number[16];
                swprintf(number, 16, L"%0*d", width, n);
                const std::wstring name = prefix + number;
                if (!exists(name + L".mp4") && (name == stem || !exists(name + L".avi"))) return name + L".mp4";
            }
        }
        std::wstring path = stem + L".mp4";
        for (int i = 2; exists(path) && i < 1000; i++) path = stem + L"_" + std::to_wstring(i) + L".mp4";
        return path;
    }
    const std::wstring dir = log::dataDir() + L"\\videos";
    CreateDirectoryW(dir.c_str(), nullptr);
    SYSTEMTIME t;
    GetLocalTime(&t);
    if (Config::get().mapFileNames) {
        const std::wstring mapStem = clips::captureStemNow();
        if (!mapStem.empty()) return clips::uniqueFilePath(dir, mapStem, L".mp4", exists);
    }
    wchar_t name[64];
    swprintf(name, 64, L"\\video_%04u%02u%02u_%02u%02u%02u.mp4", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    return dir + name;
}

// TMVS 2.0 as Horizon modules: the MP4 (and the mod's own frames) belong to the Capture module; without
// it the game writes its own AVI.
bool mp4Codec(const Settings& s) {
    return s.videoCodec >= 1 && s.videoCodec <= 3 && modules::on(modules::kCapture);
}

// VideoAspect: the picture's height for the game's width (multiples of 8, never taller than the
// game's frame), the rest cropped evenly off the top and bottom.
int croppedHeight(int width, int height, int aspect) {
    if (aspect <= 0) return height;
    const double ratio = aspect == 1 ? 2.0 : 2.39;
    const int h = static_cast<int>(width / ratio / 8.0 + 0.5) * 8;
    return h >= 16 && h < height ? h : height;
}

void opened(void* file, const wchar_t* path, bool ok) {
    Export& e = findOrAdd(file);
    e.avi = path;
    TMVS_LOG("video file: the game opens %s%s", narrow(e.avi).c_str(), ok ? "" : " (failed)");
    engine::VideoExport v;
    // The sound mixed with the frames: the game's real-time sound pass is turned off for this export.
    if (ok && !engine::legacy() && oalrender::active() && mp4Codec(Config::get().settings) && engine::videoExport(v) && v.sound &&
        v.writesVideo && !e.rendered) {
        if (engine::setVideoSound(false)) {
            e.rendered = true;
            e.sound = WAVEFORMATEX();
            e.sound.wFormatTag = WAVE_FORMAT_PCM;
            e.sound.nChannels = static_cast<WORD>(oalrender::channels());
            e.sound.nSamplesPerSec = static_cast<DWORD>(oalrender::rate());
            e.sound.wBitsPerSample = 16;
            e.sound.nBlockAlign = static_cast<WORD>(e.sound.nChannels * 2);
            e.sound.nAvgBytesPerSec = e.sound.nSamplesPerSec * e.sound.nBlockAlign;
            e.hasSound = true;
            oalrender::setExporting(true);
            audio::exportBegin(); // the mod's weather sound goes in too
            TMVS_LOG("video file: the sound is mixed with the frames (%s), no sound pass after them", oalrender::describe().c_str());
        } else {
            TMVS_LOG("video file: the export's sound button not found where expected: the game records the sound in real time");
        }
    }
    if (!e.rendered) soundcapture::exportOpened();
    // The 2006 engine with the dialog's sound on: the loopback is prepared now (activating it takes a
    // moment), in the format the game usually picks; AudioOpen says the real one.
    if (ok && engine::legacy() && engine::videoExport(v) && v.sound && mp4Codec(Config::get().settings) && !e.loop) {
        e.loop = std::make_unique<loopback::Capture>();
        e.loopRate = 44100;
        e.loopChannels = 2;
        e.loop->prepare(e.loopRate, e.loopChannels);
    }
}

// The encoder for this export, opened at the first of the video and the sound (the sound may
// come first: the encoder then takes it from the start).
bool startEncoder(Export& e) {
    if (e.encoder) return true;
    const Settings& s = Config::get().settings;
    e.encoder = std::make_unique<venc::Encoder>();
    venc::Options o;
    o.backend = s.videoEncoder == 1 ? venc::Backend::Ffmpeg : venc::Backend::MediaFoundation;
    o.codec = static_cast<venc::Codec>(std::clamp(s.videoCodec, 1, 3));
    o.tenBit = s.video10Bit && s.videoCodec >= 2;
    o.width = e.own.width;
    o.height = e.own.height;
    o.fps = e.fps;
    o.quality = std::clamp(s.videoQuality, 0, 100);
    o.bitrate = s.videoBitrate > 0.0f ? s.videoBitrate * 1e6 : 0.0;
    o.ffmpegPreset = std::clamp(s.videoFfmpegPreset, 0, 2);
    // HDR10 needs the float frame (the mod's own) and 10 bits: the game's 8-bit image has no light
    // above white to show.
    o.hdr10 = s.videoHdr && o.tenBit && s.videoOwnFrames;
    o.hdrPeakNits = static_cast<int>(std::clamp(s.videoHdrPeak, 400.0f, 4000.0f));
    o.hdrAverageNits = std::min(o.hdrPeakNits, static_cast<int>(std::clamp(s.videoHdrWhite, 100.0f, 400.0f) * 2.0f));
    std::string error;
    TMVS_LOG("video file: encoders: %s", venc::describeEncoders().c_str());
    bool opened = e.encoder->open(mp4Path(e.avi), o, error);
    if (!opened && o.backend == venc::Backend::Ffmpeg) {
        // No ffmpeg.exe (or it failed to start): the graphics card's encoder after all.
        TMVS_LOG("video file: ffmpeg not usable (%s): the graphics card's encoder instead", error.c_str());
        e.encoder->discard();
        e.encoder = std::make_unique<venc::Encoder>();
        o.backend = venc::Backend::MediaFoundation;
        error.clear();
        opened = e.encoder->open(mp4Path(e.avi), o, error);
    }
    if (!opened) {
        TMVS_LOG("video file: no MP4 (%s): the game's AVI instead, with its codec dialog", error.c_str());
        e.encoder->discard();
        e.encoder.reset();
        return false;
    }
    if (e.hasSound) e.encoder->openAudio(e.sound);
    if (!e.early.empty()) {
        e.encoder->writeAudio(e.early.data(), e.early.size());
        e.early.clear();
        e.early.shrink_to_fit();
    }
    e.own.tenBit = e.encoder->wants() == venc::Pixels::P010;
    // The encoder that opened may not be the one asked for (no HEVC: H.264, 8 bits): HDR only in P010.
    e.own.hdrWhite = o.hdr10 && e.own.tenBit ? std::clamp(s.videoHdrWhite, 100.0f, 400.0f) : 0.0f;
    e.own.hdrPeak = e.own.hdrWhite > 0.0f ? static_cast<float>(o.hdrPeakNits) : 0.0f;
    if (o.hdr10 && e.own.hdrWhite <= 0.0f) TMVS_LOG("video file: HDR10 asked for, but the encoder takes 8 bits: SDR");
    return true;
}

bool videoOpen(void* file, int width, int height, float fps, int bytesPerPixel) {
    Export& e = findOrAdd(file);
    const Settings& s = Config::get().settings;
    if (!mp4Codec(s)) {
        TMVS_LOG("video file: the game's AVI with its codec dialog (%s), %dx%d at %.3f fps",
                 modules::on(modules::kCapture) ? "Video format: the game's AVI" : "the TMVS Capture module is off", width, height, fps);
        e.refused = true;
        if (e.encoder) e.encoder->discard();
        e.encoder.reset();
        giveSoundBack(e, "the game's AVI");
        return false;
    }
    e.width = width;
    e.height = height;
    e.bpp = bytesPerPixel;
    e.fps = fps;
    e.own = OwnFormat();
    e.own.width = width;
    e.own.height = croppedHeight(width, height, s.videoAspect);
    e.own.crop[1] = static_cast<float>(height - e.own.height) * 0.5f / height;
    e.own.crop[3] = static_cast<float>(e.own.height) / height;
    // The 2006 engine too (2.1): its supersampling renders the main camera once per sample like Forever's
    // (inside a frame, or one sub-frame per frame with its motion blur), the plugin counts them itself; a
    // frame the mod could not finish falls back to the game's image (videoFrame).
    e.ownFrames = s.videoOwnFrames && g_source.deliver;
    if (!startEncoder(e)) {
        e.refused = true;
        giveSoundBack(e, "no MP4");
        return false;
    }
    e.video = true;
    TMVS_LOG("video file: MP4 %s -> %s; frames %s%s", e.encoder->description().c_str(), narrow(e.encoder->path()).c_str(),
             e.ownFrames ? "rendered by the mod (the game's until its first)" : "the game's",
             e.own.height != height ? (", cropped to " + std::to_string(e.own.width) + "x" + std::to_string(e.own.height)).c_str() : "");
    return true;
}

bool videoFrame(void* file, const void* pixels) {
    Export* e = find(file);
    if (!e || !e->video || !e->encoder) return false;
    bool done = false;
    if (e->ownFrames && g_source.deliver && g_source.deliver(*e->encoder, e->own)) {
        e->fromPlugin++;
        done = true;
    }
    if (!done && e->readbackSkipped && e->staleFrames++ == 0)
        TMVS_LOG("video file: the mod's frame failed after the game skipped its read-back: the last image the game read goes in");
    e->readbackSkipped = false;
    if (!done) {
        // The game's frame (bottom-up rows): the crop is the middle rows, which lie together.
        const size_t stride = static_cast<size_t>(e->width) * e->bpp;
        const int skip = (e->height - e->own.height) / 2;
        if (g_source.gameImage) g_source.gameImage(const_cast<void*>(pixels), e->width, e->height, e->bpp, skip, e->own.height);
        e->encoder->pushBgr(static_cast<const uint8_t*>(pixels) + stride * skip, e->bpp);
        e->fromGame++;
    }
    if (g_source.written) g_source.written();
    writeRendered(*e);
    const int64_t now = perfcpu::now();
    if (!e->firstWrite) {
        e->firstWrite = now;
        e->stepped = 0;
        perfcpu::tracker().resetAllTotals();
    }
    e->lastWrite = now;
    e->steppedAtLastWrite = e->stepped;
    e->cpu = perfcpu::tracker().allTotals();
    return true; // also when it failed: the game has no stream to write it to (the log says it)
}

// The game is about to write a frame: the mod's will go in, so its own read-back can be skipped.
bool ownFrameReady(void* file) {
    Export* e = find(file);
    if (!e || !e->video || !e->encoder || !e->ownFrames || !g_source.ready || !g_source.ready(e->own)) return false;
    e->readbackSkipped = true;
    return true;
}

void audioOpen(void* file, const void* format) {
    Export& e = findOrAdd(file);
    if (e.rendered) {
        // Not expected (its sound button is off): the game's recording stays out of the MP4.
        TMVS_LOG("video file: the game opens its sound stream anyway: ignored, the MP4 has the mixed sound");
        return;
    }
    memcpy(&e.sound, format, 16); // SWaveFormat: WAVEFORMATEX without cbSize
    e.sound.cbSize = 0;
    e.hasSound = true;
    TMVS_LOG("video file: sound %u Hz, %u bits, %u channels (format %u)", e.sound.nSamplesPerSec, e.sound.wBitsPerSample, e.sound.nChannels,
             e.sound.wFormatTag);
    if (e.encoder) e.encoder->openAudio(e.sound);
    if (e.loop) {
        const bool pcm16 = e.sound.wFormatTag == WAVE_FORMAT_PCM && e.sound.wBitsPerSample == 16 && e.sound.nChannels >= 1 && e.sound.nChannels <= 2;
        if (!pcm16) {
            TMVS_LOG("video file: the game records %u-bit sound: its own recording goes into the MP4, not the loopback", e.sound.wBitsPerSample);
            e.loop.reset();
            return;
        }
        if (static_cast<int>(e.sound.nSamplesPerSec) != e.loopRate || e.sound.nChannels != e.loopChannels) {
            e.loop = std::make_unique<loopback::Capture>();
            e.loopRate = static_cast<int>(e.sound.nSamplesPerSec);
            e.loopChannels = e.sound.nChannels;
            e.loop->prepare(e.loopRate, e.loopChannels);
        }
        if (e.loop->waitReady(1500) && e.loop->start()) {
            e.loopStarted = true;
            TMVS_LOG("video file: the MP4's sound is the game's own (%s), not the game's recording device", e.loop->description().c_str());
        } else {
            TMVS_LOG("video file: no loopback (%s): the game's recording device goes into the MP4", e.loop->error().c_str());
            e.loop.reset();
        }
    }
}

void audioData(void* file, const void* data, unsigned long blocks) {
    Export* e = find(file);
    if (!e || e->refused || e->rendered || !e->hasSound || !e->sound.nBlockAlign) return;
    if (e->loopStarted && e->loop) {
        // As many frames of the loopback as the game wrote of its recording (silence where it had none).
        e->loopBuffer.resize(static_cast<size_t>(blocks) * e->loopChannels);
        if (blocks) e->loop->read(e->loopBuffer.data(), blocks);
        data = e->loopBuffer.data();
    }
    // The sound may come before the video: kept by an encoder that opens with the video (its
    // size is only known then), meanwhile in memory.
    if (!e->encoder) {
        const Settings& s = Config::get().settings;
        if (!mp4Codec(s)) return;
        e->early.insert(e->early.end(), static_cast<const char*>(data), static_cast<const char*>(data) + static_cast<size_t>(blocks) * e->sound.nBlockAlign);
        return;
    }
    if (!e->early.empty()) {
        e->encoder->writeAudio(e->early.data(), e->early.size());
        e->early.clear();
        e->early.shrink_to_fit();
    }
    e->encoder->writeAudio(data, static_cast<size_t>(blocks) * e->sound.nBlockAlign);
}

// The export's timing from its first written video frame to its last, the time from the last write to the
// file's close (the game's sound pass when it made one, else the few frames DoShoot runs before it closes the
// file), the encoder's close; with the CPU's split over the frames up to the last write (src/perfcpu.h).
// mixed: the sound was mixed with the frames (closed() has already given the sound pass back by now).
void logTiming(const Export& e, int64_t closed, bool mixed) {
    const int videoFrames = written(e);
    if (!e.firstWrite || videoFrames <= 0) return;
    const double ms = perfcpu::msPerTick();
    const double frames = static_cast<double>(e.lastWrite - e.firstWrite) * ms / 1000.0;
    const double after = static_cast<double>(e.closing - e.lastWrite) * ms / 1000.0;
    const double closing = static_cast<double>(closed - e.closing) * ms / 1000.0;
    TMVS_LOG("video export timing: %d video frames in %.1f s from the first written to the last (%.1f ms each; %u engine frames between them, "
             "%.1f ms each), then %.1f s until the file closed (%s), the file's close %.1f s",
             videoFrames, frames, videoFrames > 1 ? frames * 1000.0 / (videoFrames - 1) : 0.0, e.steppedAtLastWrite,
             e.steppedAtLastWrite > 0 ? frames * 1000.0 / e.steppedAtLastWrite : 0.0, after,
             mixed ? "no sound pass: the sound was mixed with the frames" : "the game's sound pass, if its sound was on", closing);
    const perfcpu::Totals& t = e.cpu;
    if (t.cycles > 0) {
        const auto phase = [&t](perfcpu::Phase p) { return t.phase[static_cast<int>(p)] / t.cycles; };
        const auto mod = [&t](perfcpu::Phase p) { return t.mod[static_cast<int>(p)] / t.cycles; };
        char present[64] = "";
        if (t.presentCalls) snprintf(present, sizeof(present), ", the driver's Present %.2f ms", t.presentCall / t.presentCalls);
        TMVS_LOG("video export timing per engine frame (%u, up to the last written frame): game logic %.2f ms, frame begin %.2f ms (mod %.2f), "
                 "rendering %.2f ms (mod %.2f, of it waiting for the GPU %.2f), frame end %.2f ms (mod %.2f%s)",
                 t.cycles, phase(perfcpu::Phase::Logic), phase(perfcpu::Phase::Begin), mod(perfcpu::Phase::Begin), phase(perfcpu::Phase::Render),
                 mod(perfcpu::Phase::Render), t.blocked / t.cycles, phase(perfcpu::Phase::End), mod(perfcpu::Phase::End), present);
    }
}

void closed(void* file) {
    soundcapture::exportClosed();
    const int64_t closeStart = perfcpu::now();
    for (size_t i = 0; i < g_exports.size(); i++) {
        Export& e = g_exports[i];
        if (e.file != file) continue;
        e.closing = closeStart;
        const bool mixed = e.rendered; // reset below, the timing line needs it
        if (e.rendered) {
            // The sound to the end of the last written frame: silence where the frames ran past the mixed sound.
            const int channels = oalrender::channels();
            const int64_t due = oalsoft::framesCovering(written(e), e.fps);
            const int64_t have = e.soundWritten + static_cast<int64_t>(e.pending.size() / static_cast<size_t>(channels));
            if (have < due) e.pending.resize(e.pending.size() + static_cast<size_t>(due - have) * channels, 0);
            writeRendered(e);
            TMVS_LOG("video file: mixed sound %.3f s for %d frames (%.3f s of video): %.3f s in the MP4%s", e.clock.frames / static_cast<double>(oalrender::rate()),
                     written(e), e.fps > 0.0 ? written(e) / e.fps : 0.0, e.soundWritten / static_cast<double>(oalrender::rate()),
                     have < due ? (", " + std::to_string((due - have) * 1000 / oalrender::rate()) + " ms of silence added at the end").c_str() : "");
            oalrender::setExporting(false);
            audio::exportEnd();
            engine::setVideoSound(true); // the dialog's button as the player left it
            e.rendered = false;
            e.hasSound = e.soundWritten > 0;
        }
        if (e.loop) {
            if (e.loopStarted) {
                e.loop->stop();
                const loopback::Stats st = e.loop->stats();
                const double rate = e.loopRate > 0 ? e.loopRate : 44100.0;
                TMVS_LOG("video file: the MP4's sound from the loopback: %.2f s handed over (silence put in %.2f s, missing at reads %.2f s, dropped "
                         "%.2f s, %u glitches); not corrected for the game's output latency",
                         st.delivered / rate, st.filled / rate, st.underrun / rate, st.dropped / rate, st.glitches);
            }
            e.loop.reset();
        }
        if (e.encoder && e.video) {
            // The plugin's last frames, still on their way, before the encoder closes.
            if (e.ownFrames && g_source.flush) g_source.flush(*e.encoder, e.own);
            if (!e.early.empty()) e.encoder->writeAudio(e.early.data(), e.early.size());
            std::string report;
            const bool complete = e.encoder->close(report);
            TMVS_LOG("video file: MP4 written: %s, %s; frames from the mod %d, from the game %d%s", narrow(e.encoder->path()).c_str(), report.c_str(),
                     e.fromPlugin, e.fromGame,
                     e.staleFrames ? (" (" + std::to_string(e.staleFrames) + " of them an old image: the mod's frame failed after the read-back was skipped)").c_str() : "");
            // The game's .avi has no video (its stream was never opened): gone once the MP4
            // holds everything. Kept when the MP4 lacks the sound (the .avi has it too).
            if (complete && !e.avi.empty() && DeleteFileW(e.avi.c_str())) TMVS_LOG("video file: the game's .avi (no video in it) deleted");
            logTiming(e, perfcpu::now(), mixed);
            // The game's own message names its .avi: the real file on screen, for a while.
            const std::wstring& path = e.encoder->path();
            const size_t slash = path.find_last_of(L"\\/");
            const std::string text = (complete ? "Video saved: " : "Video saved (see tmvs.log): ") +
                                     narrow(slash == std::wstring::npos ? path : path.substr(slash + 1)) + " in " +
                                     narrow(slash == std::wstring::npos ? std::wstring() : path.substr(0, slash));
            photo::notify(text.c_str(), 20);
        } else if (e.encoder) {
            e.encoder->discard();
        }
        g_exports.erase(g_exports.begin() + static_cast<ptrdiff_t>(i));
        return;
    }
}

} // namespace

bool ownFormat(OwnFormat& out) {
    for (const Export& e : g_exports) {
        if (e.video && e.encoder && e.ownFrames) {
            out = e.own;
            return true;
        }
    }
    return false;
}

void setFrameSource(const FrameSource& source) {
    g_source = source;
}

void noExport() {
    // Debounced: DoShoot runs every frame while an export is open, a few frames without it are not its end.
    static int s_frames = 0;
    bool any = false;
    for (const Export& e : g_exports) any = any || e.rendered;
    if (!any) {
        s_frames = 0;
        return;
    }
    if (++s_frames < 30) return;
    s_frames = 0;
    for (Export& e : g_exports) giveSoundBack(e, "the export stopped without closing its file");
}

void steppedFrame(double step) {
    for (Export& e : g_exports) {
        if (e.refused) continue;
        if (e.firstWrite) e.stepped++; // the timing counts from the first written frame (videoFrame)
        if (!e.rendered || step <= 0.0) continue;
        const int frames = e.clock.advance(step);
        if (frames <= 0) continue;
        const size_t at = e.pending.size();
        e.pending.resize(at + static_cast<size_t>(frames) * oalrender::channels());
        if (!oalrender::render(e.pending.data() + at, frames)) {
            static int s_failed = 0;
            if (s_failed++ < 3) TMVS_LOG("video file: the sound could not be mixed (OpenAL Soft no longer active): silence");
        }
        audio::exportMix(e.pending.data() + at, frames, oalrender::rate());
        writeRendered(e);
    }
}

bool soundMixed() {
    for (const Export& e : g_exports) {
        if (e.rendered) return true;
    }
    return false;
}

void flushOwnFrames() {
    for (Export& e : g_exports) {
        if (e.video && e.encoder && e.ownFrames && g_source.flush) g_source.flush(*e.encoder, e.own);
    }
}

void install() {
    // The game's sound through OpenAL Soft (VideoSoundRender, Forever only: the 2006 engine has no
    // OpenAL), before the capture hooks: they then pass the game's other ALC calls to its routing.
    if (!engine::legacy()) oalrender::install(plugin::moduleDir(), Config::get().settings.videoSoundRender && engine::videoFileHooked());
    // The sound pass's capture: its own imports, also where the file hooks are missing.
    soundcapture::install();
    if (!engine::videoFileHooked()) return;
    engine::VideoFileHooks hooks;
    hooks.opened = opened;
    hooks.videoOpen = videoOpen;
    hooks.videoFrame = videoFrame;
    hooks.audioOpen = audioOpen;
    hooks.audioData = audioData;
    hooks.closed = closed;
    hooks.ownFrameReady = ownFrameReady;
    hooks.gameImage = [](void* pixels, int width, int height, int bpp) {
        if (g_source.gameImage) g_source.gameImage(pixels, width, height, bpp, 0, height);
    };
    engine::setVideoFileHooks(hooks);
}

} // namespace videofile
} // namespace tmshaders
