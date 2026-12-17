#include "oalrender.h"
#include "hook.h"
#include "log.h"
#include "oalsoft.h"
#include <windows.h>
#include <cstring>
#include <mutex>
#include <vector>

namespace tmshaders {
namespace oalrender {
namespace {

// The game's OpenAL imports (TmForever.exe, Nations and United alike). The AL functions take no
// device: they go straight to OpenAL Soft. The ALC functions take a device or a context: they are
// routed, so a device of the game's own OpenAL (when the loopback could not open) still reaches it.
// The capture functions stay with the game's OpenAL (soundcapture.cpp; its own device).
const char* const kAlImports[] = {
    "alDeleteBuffers", "alSourcei",    "alGenSources",     "alBufferData",          "alGenBuffers",           "alDeleteSources",
    "alGetInteger",    "alGetString",  "alDopplerFactor",  "alGetError",            "alGetSourcei",           "alSourceQueueBuffers",
    "alSourceUnqueueBuffers", "alSourcef", "alSource3f",   "alSourceStop",          "alSource3i",             "alSourcePlay",
    "alGetEnumValue",  "alGetProcAddress", "alIsExtensionPresent", "alDistanceModel",
};
constexpr int kAlCount = static_cast<int>(sizeof(kAlImports) / sizeof(kAlImports[0]));

oalsoft::Api g_soft;
// Never destroyed: its destructor would join the output thread inside DLL_PROCESS_DETACH (GOTCHA.md).
oalsoft::Output& g_output = *new oalsoft::Output();
bool g_installed = false;
bool g_failed = false;       // the loopback could not open: everything goes to the game's OpenAL again
void* g_device = nullptr;    // the loopback device (OpenAL Soft)
std::vector<void*> g_contexts;
void* g_alOriginal[kAlCount] = {};
std::string g_version;

// The game's OpenAL (the import table's entries before the hook).
struct Original {
    void*(__cdecl* openDevice)(const char*) = nullptr;
    char(__cdecl* closeDevice)(void*) = nullptr;
    void*(__cdecl* createContext)(void*, const int*) = nullptr;
    void(__cdecl* destroyContext)(void*) = nullptr;
    char(__cdecl* makeContextCurrent)(void*) = nullptr;
    void(__cdecl* processContext)(void*) = nullptr;
    const char*(__cdecl* getString)(void*, int) = nullptr;
    void(__cdecl* getIntegerv)(void*, int, int, int*) = nullptr;
    int(__cdecl* getError)(void*) = nullptr;
    char(__cdecl* isExtensionPresent)(void*, const char*) = nullptr;
} g_game;

bool ours(void* context) {
    for (void* c : g_contexts) {
        if (c == context) return true;
    }
    return false;
}

// The loopback could not open: the AL imports go back to the game's OpenAL (nothing was made on
// OpenAL Soft yet: every AL call needs a context, which needs a device).
void fallBack(const char* why) {
    g_failed = true;
    for (int i = 0; i < kAlCount; i++) {
        void* ignored = nullptr;
        if (g_alOriginal[i]) hook::patchGameImport("OpenAL32.dll", kAlImports[i], g_alOriginal[i], &ignored);
    }
    TMVS_LOG("sound render: %s: the game's own OpenAL plays its sound, the export records it in real time as before", why);
}

void* __cdecl openDeviceDetour(const char* name) {
    if (g_failed) return g_game.openDevice(name);
    if (g_device) {
        // A second device (never seen): the game's own OpenAL for it.
        TMVS_LOG("sound render: the game opens a second sound device (%s): that one through its own OpenAL", name ? name : "default");
        return g_game.openDevice(name);
    }
    void* device = g_soft.loopbackOpenDevice(nullptr);
    if (!device) {
        fallBack("OpenAL Soft's loopback device did not open");
        return g_game.openDevice(name);
    }
    constexpr int kAlcStereo = 0x1501, kAlcShort = 0x1402;
    if (!g_soft.isRenderFormatSupported(device, oalsoft::kRate, kAlcStereo, kAlcShort)) {
        g_soft.closeDevice(device);
        fallBack("OpenAL Soft can't mix 16-bit stereo at 48 kHz");
        return g_game.openDevice(name);
    }
    g_device = device;
    TMVS_LOG("sound render: the game's sound device (it asked for %s) is OpenAL Soft's loopback device", name && name[0] ? name : "the default one");
    return device;
}

char __cdecl closeDeviceDetour(void* device) {
    if (!device || device != g_device) return g_game.closeDevice(device);
    g_output.stop();
    const oalsoft::Output::Stats st = g_output.stats();
    TMVS_LOG("sound render: device closed; %.1f s played, %.1f s mixed without a playback device, %.1f s for videos; %u underruns, %u "
             "device changes, %u lost",
             st.framesPlayed / static_cast<double>(oalsoft::kRate), st.framesDropped / static_cast<double>(oalsoft::kRate),
             st.framesExported / static_cast<double>(oalsoft::kRate), st.underruns, st.deviceChanges, st.lost);
    const char ok = g_soft.closeDevice(device);
    g_device = nullptr;
    return ok;
}

void* __cdecl createContextDetour(void* device, const int* attrs) {
    if (!device || device != g_device) {
        // A device of the game's own OpenAL with the AL calls still on OpenAL Soft (it opened its device
        // while the hooks went in): everything back to the game's OpenAL.
        if (!g_failed && !g_device) fallBack("the game opened its sound device before the hook");
        return g_game.createContext(device, attrs);
    }
    int merged[64];
    if (!oalsoft::loopbackAttributes(attrs, merged, 64)) {
        TMVS_LOG("sound render: the game's context attributes are too many: only the loopback's");
        oalsoft::loopbackAttributes(nullptr, merged, 64);
    }
    void* context = g_soft.createContext(device, merged);
    if (!context) {
        TMVS_LOG("sound render: OpenAL Soft refused the context (error %d)", g_soft.getError(device));
        return nullptr;
    }
    g_contexts.push_back(context);
    if (g_output.start(g_soft, device))
        TMVS_LOG("sound render: playing through the mod's own output (WASAPI, the default playback device, 16-bit stereo at %d Hz)", oalsoft::kRate);
    return context;
}

void __cdecl destroyContextDetour(void* context) {
    if (!ours(context)) {
        g_game.destroyContext(context);
        return;
    }
    for (size_t i = 0; i < g_contexts.size(); i++) {
        if (g_contexts[i] == context) g_contexts.erase(g_contexts.begin() + static_cast<ptrdiff_t>(i));
    }
    g_soft.destroyContext(context);
}

char __cdecl makeContextCurrentDetour(void* context) {
    if (context && !ours(context)) return g_game.makeContextCurrent(context);
    if (!context && g_failed) return g_game.makeContextCurrent(context);
    const char ok = g_soft.makeContextCurrent(context);
    if (ok && context && g_version.empty()) {
        const char* v = g_soft.alGetString(0xB002); // AL_VERSION
        const char* r = g_soft.alGetString(0xB003); // AL_RENDERER
        g_version = std::string(r ? r : "OpenAL Soft") + " " + (v ? v : "?");
        TMVS_LOG("sound render: %s mixes the game's sound (EFX reverb %s)", g_version.c_str(),
                 g_soft.isExtensionPresent(g_device, "ALC_EXT_EFX") ? "available" : "not available");
    }
    return ok;
}

void __cdecl processContextDetour(void* context) {
    if (ours(context)) g_soft.processContext(context);
    else g_game.processContext(context);
}

// No device (null): the default implementation's answers, OpenAL Soft's unless it failed.
bool toSoft(void* device) {
    return device ? device == g_device : !g_failed;
}

const char* __cdecl getStringDetour(void* device, int param) {
    return toSoft(device) ? g_soft.getString(device, param) : g_game.getString(device, param);
}

void __cdecl getIntegervDetour(void* device, int param, int size, int* values) {
    if (toSoft(device)) g_soft.getIntegerv(device, param, size, values);
    else g_game.getIntegerv(device, param, size, values);
}

int __cdecl getErrorDetour(void* device) {
    return toSoft(device) ? g_soft.getError(device) : g_game.getError(device);
}

char __cdecl isExtensionPresentDetour(void* device, const char* name) {
    return toSoft(device) ? g_soft.isExtensionPresent(device, name) : g_game.isExtensionPresent(device, name);
}

} // namespace

void install(const std::wstring& moduleDir, bool wanted) {
    if (g_installed) return;
    if (!wanted) {
        TMVS_LOG("sound render: off (Render sound): the game's own OpenAL, the export records its sound in real time");
        return;
    }
    HMODULE game = GetModuleHandleW(L"OpenAL32.dll");
    if (!game) {
        TMVS_LOG("sound render: the game has no OpenAL32.dll loaded: off");
        return;
    }
    // Too late when the game already made its sound: the hook would split it between two mixers.
    using CurrentFn = void*(__cdecl*)();
    if (auto current = reinterpret_cast<CurrentFn>(GetProcAddress(game, "alcGetCurrentContext"))) {
        if (current()) {
            TMVS_LOG("sound render: the game opened its sound before the mod started: off for this session (the export records in real time)");
            return;
        }
    }
    std::string why;
    // A player whose OpenAL32.dll already is OpenAL Soft: that one has the loopback device itself.
    bool loaded = GetProcAddress(game, "alcLoopbackOpenDeviceSOFT") != nullptr && g_soft.use(game, why);
    if (!loaded) {
        why.clear();
        loaded = g_soft.load(moduleDir + L"\\soft_oal.dll", why);
    }
    if (!loaded) {
        TMVS_LOG("sound render: OpenAL Soft not usable (%s): the export records its sound in real time", why.c_str());
        return;
    }
    // ALC first (the device routing), then AL. All or none.
    struct Alc {
        const char* name;
        void* detour;
        void** original;
    };
    const Alc alc[] = {
        {"alcOpenDevice", reinterpret_cast<void*>(&openDeviceDetour), reinterpret_cast<void**>(&g_game.openDevice)},
        {"alcCloseDevice", reinterpret_cast<void*>(&closeDeviceDetour), reinterpret_cast<void**>(&g_game.closeDevice)},
        {"alcCreateContext", reinterpret_cast<void*>(&createContextDetour), reinterpret_cast<void**>(&g_game.createContext)},
        {"alcDestroyContext", reinterpret_cast<void*>(&destroyContextDetour), reinterpret_cast<void**>(&g_game.destroyContext)},
        {"alcMakeContextCurrent", reinterpret_cast<void*>(&makeContextCurrentDetour), reinterpret_cast<void**>(&g_game.makeContextCurrent)},
        {"alcProcessContext", reinterpret_cast<void*>(&processContextDetour), reinterpret_cast<void**>(&g_game.processContext)},
        {"alcGetString", reinterpret_cast<void*>(&getStringDetour), reinterpret_cast<void**>(&g_game.getString)},
        {"alcGetIntegerv", reinterpret_cast<void*>(&getIntegervDetour), reinterpret_cast<void**>(&g_game.getIntegerv)},
        {"alcGetError", reinterpret_cast<void*>(&getErrorDetour), reinterpret_cast<void**>(&g_game.getError)},
        {"alcIsExtensionPresent", reinterpret_cast<void*>(&isExtensionPresentDetour), reinterpret_cast<void**>(&g_game.isExtensionPresent)},
    };
    constexpr int kAlcCount = static_cast<int>(sizeof(alc) / sizeof(alc[0]));
    void* softAl[kAlCount] = {};
    for (int i = 0; i < kAlCount; i++) {
        softAl[i] = g_soft.proc(kAlImports[i]);
        if (!softAl[i]) {
            TMVS_LOG("sound render: OpenAL Soft has no %s: off", kAlImports[i]);
            return;
        }
    }
    int alcDone = 0, alDone = 0;
    const char* missing = nullptr;
    for (; alcDone < kAlcCount; alcDone++) {
        if (!hook::patchGameImport("OpenAL32.dll", alc[alcDone].name, alc[alcDone].detour, alc[alcDone].original)) {
            missing = alc[alcDone].name;
            break;
        }
    }
    if (!missing) {
        for (; alDone < kAlCount; alDone++) {
            if (!hook::patchGameImport("OpenAL32.dll", kAlImports[alDone], softAl[alDone], &g_alOriginal[alDone])) {
                missing = kAlImports[alDone];
                break;
            }
        }
    }
    if (missing) {
        void* ignored = nullptr;
        for (int i = 0; i < alcDone; i++) hook::patchGameImport("OpenAL32.dll", alc[i].name, *alc[i].original, &ignored);
        for (int i = 0; i < alDone; i++) hook::patchGameImport("OpenAL32.dll", kAlImports[i], g_alOriginal[i], &ignored);
        TMVS_LOG("sound render: the game's OpenAL import %s not found: off", missing);
        return;
    }
    g_installed = true;
    TMVS_LOG("sound render: the game's OpenAL imports lead to OpenAL Soft (%s); its device opens as a loopback device",
             g_soft.ownModule ? "soft_oal.dll beside the mod" : "the game's own OpenAL32.dll is OpenAL Soft");
}

HMODULE module() {
    return active() ? g_soft.module : nullptr;
}

bool active() {
    return g_installed && !g_failed && g_device && !g_contexts.empty();
}

int rate() {
    return oalsoft::kRate;
}

int channels() {
    return oalsoft::kChannels;
}

void setExporting(bool on) {
    if (!g_installed) return;
    g_output.setExporting(on);
}

bool render(short* out, int frames) {
    if (!active()) {
        if (frames > 0) memset(out, 0, static_cast<size_t>(frames) * oalsoft::kChannels * sizeof(short));
        return false;
    }
    return g_output.render(out, frames);
}

std::string describe() {
    if (!active()) return "not active";
    const std::string name = g_output.deviceName();
    return (g_version.empty() ? std::string("OpenAL Soft") : g_version) + ", loopback " + std::to_string(oalsoft::kRate) +
           " Hz 16-bit stereo; playing on " + (name.empty() ? std::string("no device") : name);
}

} // namespace oalrender
} // namespace tmshaders
