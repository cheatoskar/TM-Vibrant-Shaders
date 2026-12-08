#include "horizon.h"
#include "log.h"
#include <windows.h>
#include <d3d9.h>

namespace tmshaders {
namespace horizon {
namespace {

typedef uint32_t(__cdecl* GetUiStateFn)(void);
typedef void(__cdecl* SetCaptureActiveFn)(int active);
typedef uint32_t(__cdecl* VersionFn)(void);
typedef void(__cdecl* SetPhotoModeFn)(int on);

GetUiStateFn g_getUiState = nullptr;
SetCaptureActiveFn g_setCapture = nullptr;
SetPhotoModeFn g_setPhoto = nullptr; // host 0.3.4+; null on older hosts
bool g_photo = false;
void (*g_hostedPhoto)(bool) = nullptr;
uint32_t g_version = 0;
bool g_found = false;
bool g_searched = false;
uint32_t g_lastSearch = 0;
int g_searches = 0;
bool g_capturing = false;
bool g_oldHostLogged = false;
uint32_t (*g_hostedUi)() = nullptr;      // useHosted
void (*g_hostedCapture)(bool) = nullptr;

// The legacy loader's host, then the ModLoader product's (TrackMania Forever).
const wchar_t* const kModules[] = {L"host.dll", L"HorizonHost.dll"};

void search() {
    g_searches++;
    for (const wchar_t* name : kModules) {
        HMODULE module = GetModuleHandleW(name);
        if (!module) continue;
        const auto ui = reinterpret_cast<GetUiStateFn>(GetProcAddress(module, "HorizonHost_GetUiState"));
        const auto capture = reinterpret_cast<SetCaptureActiveFn>(GetProcAddress(module, "HorizonHost_SetCaptureActive"));
        const auto version = reinterpret_cast<VersionFn>(GetProcAddress(module, "HorizonHost_Version"));
        if (!ui || !capture || !version) {
            // A host from before these exports (0.1.0): it keeps drawing as it does; looked for again
            // in case another module of that name is the real one later.
            if (!g_oldHostLogged) {
                g_oldHostLogged = true;
                TMVS_LOG("horizon: %ls is loaded but has no HorizonHost_* exports (an older Horizon Host): no menu hiding, no capture handshake", name);
            }
            continue;
        }
        g_getUiState = ui;
        g_setCapture = capture;
        g_setPhoto = reinterpret_cast<SetPhotoModeFn>(GetProcAddress(module, "HorizonHost_SetPhotoMode"));
        g_version = version();
        g_found = true;
        TMVS_LOG("horizon: Horizon Host %u.%u.%u found (%ls): our menu gives way to its menu, captures hide its interface where needed",
                 (g_version >> 16) & 0xff, (g_version >> 8) & 0xff, g_version & 0xff, name);
        return;
    }
}

} // namespace

void tick(uint32_t now) {
    if (g_found) return;
    if (g_searched && now - g_lastSearch < kSearchEveryMs) return;
    g_searched = true;
    g_lastSearch = now;
    search();
}

bool found() {
    return g_found;
}

uint32_t version() {
    return g_version;
}

uint32_t uiState() {
    if (g_hostedUi) return g_hostedUi();
    return g_found ? g_getUiState() : 0u;
}

bool menuOpen() {
    return (uiState() & kMenuOpen) != 0;
}

void capture(bool active) {
    if (g_hostedCapture) {
        if (active != g_capturing) TMVS_LOG("horizon: capture flag %s", active ? "on (its bar and the windows set to hide in photos leave)" : "off");
        g_hostedCapture(active);
        g_capturing = active;
        return;
    }
    if (!g_found) return;
    // Every frame while on (the host ends a capture 10 s after the last call); off once.
    if (active) {
        if (!g_capturing) TMVS_LOG("horizon: capture on (its interface hidden)");
        g_setCapture(1);
    } else if (g_capturing) {
        g_setCapture(0);
        TMVS_LOG("horizon: capture off");
    }
    g_capturing = active;
}

bool capturing() {
    return g_capturing;
}

void photoMode(bool on) {
    if (g_hostedPhoto) {
        if (on != g_photo) {
            TMVS_LOG("horizon: photo mode %s", on ? "on (its widgets, panels and toasts leave)" : "off");
            g_hostedPhoto(on);
        }
        g_photo = on;
        return;
    }
    if (!g_found || !g_setPhoto) {
        g_photo = on;
        return;
    }
    if (on) {
        if (!g_photo) TMVS_LOG("horizon: photo mode on (its widgets, panels and toasts hidden)");
        g_setPhoto(1);
    } else if (g_photo) {
        g_setPhoto(0);
        TMVS_LOG("horizon: photo mode off");
    }
    g_photo = on;
}

bool photoModeOn() {
    return g_photo;
}

void release() {
    capture(false);
    photoMode(false);
}

namespace {
typedef int(__cdecl* DrawVideoWidgetsFn)(void* device, void* target, int x, int y, int w, int h, int kind, int timeMs);
DrawVideoWidgetsFn g_drawVideo = nullptr;
DrawVideoWidgetsFn g_drawPart = nullptr;
uint32_t g_drawSearchAt = 0;
bool g_drawSearched = false;
int g_drawLogged = 0; // bits: 1 the first video frame, 2 the first photo, 4 no host with the export, 8 no part export, 16 the first tile

// Looked up on its own (also as the host's modules, where tick() searches nothing), every few seconds until found.
DrawVideoWidgetsFn drawExport() {
    if (g_drawVideo) return g_drawVideo;
    const uint32_t now = GetTickCount();
    if (g_drawSearched && now - g_drawSearchAt < kSearchEveryMs) return nullptr;
    g_drawSearched = true;
    g_drawSearchAt = now;
    for (const wchar_t* name : kModules) {
        HMODULE module = GetModuleHandleW(name);
        if (!module) continue;
        g_drawVideo = reinterpret_cast<DrawVideoWidgetsFn>(GetProcAddress(module, "HorizonHost_DrawVideoWidgets"));
        g_drawPart = reinterpret_cast<DrawVideoWidgetsFn>(GetProcAddress(module, "HorizonHost_DrawVideoWidgetsPart"));
        if (g_drawVideo) return g_drawVideo;
    }
    return nullptr;
}
} // namespace

int drawWidgets(IDirect3DDevice9* device, IDirect3DSurface9* target, int x, int y, int w, int h, int kind, int timeMs) {
    if (!device || !target || w <= 0 || h <= 0) return -1;
    const DrawVideoWidgetsFn draw = drawExport();
    if (!draw) {
        if (!(g_drawLogged & 4) && (g_found || GetModuleHandleW(L"host.dll") || GetModuleHandleW(L"HorizonHost.dll"))) {
            g_drawLogged |= 4;
            TMVS_LOG("horizon: the host has no HorizonHost_DrawVideoWidgets (before 0.4.3): no Horizon widgets in videos and photos");
        }
        return -1;
    }
    // the callers hold a hook::InternalScope: the host's device calls are not the game's
    const int drawn = draw(device, target, x, y, w, h, kind, timeMs);
    const int bit = kind == kPhoto ? 2 : 1;
    if (!(g_drawLogged & bit)) {
        g_drawLogged |= bit;
        TMVS_LOG("horizon: %d widget(s) drawn into the %s (%dx%d at %d,%d)%s", drawn < 0 ? 0 : drawn, kind == kPhoto ? "photo" : "video's first frame", w,
                 h, x, y, drawn < 0 ? ": the host could not draw now" : drawn == 0 ? ": none chosen for it (Show in videos / Show in photos)" : "");
    }
    return drawn;
}

int drawWidgetsPart(IDirect3DDevice9* device, IDirect3DSurface9* target, int x, int y, int w, int h, int kind, int timeMs) {
    if (!device || !target || w <= 0 || h <= 0 || !drawExport()) return -1;
    if (!g_drawPart) {
        if (!(g_drawLogged & 8)) {
            g_drawLogged |= 8;
            TMVS_LOG("horizon: the host cannot draw into a part of a picture: no Horizon widgets in hi-res photos");
        }
        return -1;
    }
    // the callers hold a hook::InternalScope
    const int drawn = g_drawPart(device, target, x, y, w, h, kind, timeMs);
    if (!(g_drawLogged & 16)) {
        g_drawLogged |= 16;
        TMVS_LOG("horizon: %d widget(s) drawn into a hi-res photo's first tile (picture %dx%d at %d,%d)", drawn < 0 ? 0 : drawn, w, h, x, y);
    }
    return drawn;
}

void useHosted(uint32_t (*uiState)(), void (*capture)(bool active), uint32_t version) {
    g_hostedUi = uiState;
    g_hostedCapture = capture;
    g_version = version;
    g_found = true; // tick() searches no more
}

void useHostedPhoto(void (*photo)(bool on)) {
    g_hostedPhoto = photo;
}

int searches() {
    return g_searches;
}

} // namespace horizon
} // namespace tmshaders
