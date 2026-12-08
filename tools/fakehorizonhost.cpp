// A stand-in for Horizon Host's host.dll in tools/horizontest.cpp: the three exports mods use
// (HorizonHost_GetUiState, _SetCaptureActive, _Version) with counters the test reads through
// FakeHost_* exports. Built twice: host.dll, and with FAKE_HORIZON_OLD as HorizonHost.dll without the
// exports (a host from before them).
#include <windows.h>
#include <cstdint>

#define FAKE_EXPORT extern "C" __declspec(dllexport)

namespace {
uint32_t g_ui = 0;
int g_captureOn = 0, g_captureOff = 0, g_active = 0;
int g_uiCalls = 0, g_versionCalls = 0;
int g_drawCalls = 0, g_partCalls = 0;
int g_drawArgs[6] = {}; // the last draw: x, y, w, h, kind, time_ms
} // namespace

FAKE_EXPORT int __cdecl FakeHost_Loaded() {
    return 1;
}

#ifndef FAKE_HORIZON_OLD
FAKE_EXPORT uint32_t __cdecl HorizonHost_GetUiState() {
    g_uiCalls++;
    return g_active ? 0u : g_ui; // nothing on screen while a capture is on (as the real host)
}

FAKE_EXPORT void __cdecl HorizonHost_SetCaptureActive(int active) {
    if (active) g_captureOn++;
    else g_captureOff++;
    g_active = active;
}

FAKE_EXPORT uint32_t __cdecl HorizonHost_Version() {
    g_versionCalls++;
    return 0x000200u;
}

FAKE_EXPORT void __cdecl FakeHost_SetUiState(uint32_t state) {
    g_ui = state;
}

// Host 0.4.3: the widgets chosen for videos / photos drawn into the mod's target. Here: the call kept, 2 widgets "drawn".
FAKE_EXPORT int __cdecl HorizonHost_DrawVideoWidgets(void* device, void* target, int x, int y, int w, int h, int kind, int timeMs) {
    g_drawCalls++;
    const int args[6] = {x, y, w, h, kind, timeMs};
    for (int i = 0; i < 6; i++) g_drawArgs[i] = args[i];
    return device && target ? 2 : -1;
}

// Host 0.4.3: a part of a larger picture (a hi-res photo's tile). The same record, counted on its own.
FAKE_EXPORT int __cdecl HorizonHost_DrawVideoWidgetsPart(void* device, void* target, int x, int y, int w, int h, int kind, int timeMs) {
    g_partCalls++;
    const int args[6] = {x, y, w, h, kind, timeMs};
    for (int i = 0; i < 6; i++) g_drawArgs[i] = args[i];
    return device && target ? 2 : -1;
}

// which: 0 calls with 1, 1 calls with 0, 2 the capture is on now, 3 GetUiState calls, 4 Version calls, 5 draw calls,
// 6 part draw calls, 10..15 the last draw's x, y, w, h, kind, time_ms.
FAKE_EXPORT int __cdecl FakeHost_Count(int which) {
    switch (which) {
    case 0: return g_captureOn;
    case 1: return g_captureOff;
    case 2: return g_active;
    case 3: return g_uiCalls;
    case 4: return g_versionCalls;
    case 5: return g_drawCalls;
    case 6: return g_partCalls;
    }
    if (which >= 10 && which < 16) return g_drawArgs[which - 10];
    return -1;
}
#endif

BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID) {
    return TRUE;
}
