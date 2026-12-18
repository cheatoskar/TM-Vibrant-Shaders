#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

// OpenAL Soft as a mixer that runs when asked (ALC_SOFT_loopback), and the playback of it on a
// WASAPI thread of its own. Used by src/oalrender.cpp (the game's sound) and tools/oalrendertest.cpp.
// No game code here.
//
// The loopback device mixes 16-bit stereo at kRate: OpenAL Soft's output limiter keeps loud moments
// from clipping (on by default for integer output), and the same samples go to the speakers and,
// during the video export, into the MP4 (AAC takes 16-bit PCM).
namespace tmshaders {
namespace oalsoft {

constexpr int kRate = 48000;
constexpr int kChannels = 2;

// The ALC/AL entry points the mod needs from OpenAL Soft (ALC_APIENTRY / AL_APIENTRY are __cdecl).
struct Api {
    HMODULE module = nullptr;
    bool ownModule = false; // loaded by us (FreeLibrary on failure)
    void*(__cdecl* loopbackOpenDevice)(const char*) = nullptr;
    char(__cdecl* isRenderFormatSupported)(void*, int, int, int) = nullptr;
    void(__cdecl* renderSamples)(void*, void*, int) = nullptr;
    char(__cdecl* closeDevice)(void*) = nullptr;
    void*(__cdecl* createContext)(void*, const int*) = nullptr;
    void(__cdecl* destroyContext)(void*) = nullptr;
    char(__cdecl* makeContextCurrent)(void*) = nullptr;
    void(__cdecl* processContext)(void*) = nullptr;
    const char*(__cdecl* getString)(void*, int) = nullptr;
    void(__cdecl* getIntegerv)(void*, int, int, int*) = nullptr;
    int(__cdecl* getError)(void*) = nullptr;
    char(__cdecl* isExtensionPresent)(void*, const char*) = nullptr;
    void*(__cdecl* getCurrentContext)() = nullptr;
    const char*(__cdecl* alGetString)(int) = nullptr;

    // Loads soft_oal.dll from `path`, or uses `module` when it already is OpenAL Soft (a player who
    // replaced the game's OpenAL32.dll). False with the reason.
    bool load(const std::wstring& path, std::string& why);
    bool use(HMODULE module, std::string& why);
    void* proc(const char* name) const { return module ? reinterpret_cast<void*>(GetProcAddress(module, name)) : nullptr; }
};

// The video's clock in sound frames: each stepped frame of the export advances the game's clock by
// `step` seconds and gets the sound frames up to the rounded total (rounded once over the run, so
// 29.97 fps or 540 sub-frames a second never drift).
struct StepClock {
    double seconds = 0.0;
    int64_t frames = 0;
    int advance(double step) {
        seconds += step;
        const int64_t total = static_cast<int64_t>(seconds * kRate + 0.5);
        const int n = static_cast<int>(total - frames);
        frames = total;
        return n > 0 ? n : 0;
    }
};
// Sound frames up to the end of `videoFrames` frames at `fps`.
inline int64_t framesCovering(int videoFrames, double fps) {
    return fps > 0.0 ? static_cast<int64_t>(videoFrames * static_cast<double>(kRate) / fps + 0.5) : 0;
}

// The attributes a loopback context needs (format and rate) in front of the caller's own list, which
// is copied without its own ALC_FREQUENCY / format entries. `out` gets at most `capacity` ints.
// Returns the count written including the terminating 0, or 0 when it does not fit.
int loopbackAttributes(const int* callerAttrs, int* out, int capacity);

// Plays the loopback device on the default playback device (WASAPI shared mode, 16-bit stereo at
// kRate, converted by Windows to the device's format), follows default device changes and device
// loss, and keeps the mixer's clock running without a device (renders and drops). While exporting,
// the device gets silence and the mixer is left to render() on the caller's clock.
class Output {
public:
    Output() = default;
    ~Output() { stop(); }
    Output(const Output&) = delete;
    Output& operator=(const Output&) = delete;

    // `device` is the loopback device (it must have a context before sound comes out).
    bool start(const Api& api, void* device);
    void stop();
    void setExporting(bool on);
    bool exporting() const { return m_exporting.load(); }
    // Mixes `frames` frames now (the caller's clock). Only while exporting; otherwise false.
    bool render(short* out, int frames);

    struct Stats {
        unsigned opens = 0, failedOpens = 0, lost = 0, deviceChanges = 0;
        unsigned underruns = 0;     // the device had played everything when the thread woke up
        uint64_t framesPlayed = 0;  // mixed for the device
        uint64_t framesDropped = 0; // mixed without a device (its clock kept running)
        uint64_t framesExported = 0;
        double bufferMs = 0.0;      // the device buffer
    };
    Stats stats() const;
    std::string deviceName() const;

private:
    void run();
    struct Device;
    bool openDevice(Device& d);
    void closeDevice(Device& d);

    const Api* m_api = nullptr;
    void* m_device = nullptr;
    std::thread m_thread;
    std::atomic<bool> m_stop{false};
    std::atomic<bool> m_exporting{false};
    std::atomic<bool> m_reopen{false};
    HANDLE m_wake = nullptr;
    mutable std::mutex m_mixMu;  // one alcRenderSamplesSOFT at a time
    mutable std::mutex m_statsMu;
    Stats m_stats;
    std::string m_name;
    void* m_notifier = nullptr;  // IMMNotificationClient
};

} // namespace oalsoft
} // namespace tmshaders
