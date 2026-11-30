#pragma once
#include <d3d9.h>

namespace tmshaders {
namespace hook {

struct DeviceCallbacks {
    void (*adjustPresentParams)(D3DPRESENT_PARAMETERS* params) = nullptr;
    void (*deviceCreated)(IDirect3DDevice9* device) = nullptr;
    void (*present)(IDirect3DDevice9* device) = nullptr;
    void (*preReset)() = nullptr;
    void (*postReset)(IDirect3DDevice9* device) = nullptr;
    // Return true to replace the game's depth-stencil creation (result in *hr).
    bool (*createDepthStencil)(IDirect3DDevice9* device, UINT w, UINT h, D3DFORMAT format, D3DMULTISAMPLE_TYPE ms,
                               IDirect3DSurface9** out, HRESULT* hr) = nullptr;
    // May substitute the surface the game binds as depth-stencil.
    IDirect3DSurface9* (*setDepthStencil)(IDirect3DSurface9* surface) = nullptr;
    // May substitute the surface the game binds as render target (GameHdr: the float scene).
    IDirect3DSurface9* (*setRenderTarget)(DWORD index, IDirect3DSurface9* surface) = nullptr;
    void (*draw)(IDirect3DDevice9* device) = nullptr;
    // After the game's draw (GameHdr: an additive draw's own target is unbound again).
    void (*drawDone)(IDirect3DDevice9* device) = nullptr;
    // After the game's draw, before drawDone: true = the same draw is made once more, then redrawEnd puts
    // the states back; asked again after it, at most twice a draw (a brighter ghost, the MSAA copy into
    // the readable depth, msaa.h).
    bool (*redrawBegin)(IDirect3DDevice9* device) = nullptr;
    void (*redrawEnd)(IDirect3DDevice9* device) = nullptr;
    // A draw that reached d3d9 past our entry hook (BodyHook 2), pass 0 and 1 as redrawBegin: true = the redraw follows, then redrawEnd.
    bool (*bypassedDraw)(IDirect3DDevice9* device, int pass) = nullptr;
    // LateCopy: around the copy made at d3d9 + 5 (before: true before redrawBegin, false after the last redrawEnd).
    void (*lateDraw)(IDirect3DDevice9* device, bool before) = nullptr;
    // An indexed draw, after `draw`, with its parameters (CasterShadows keeps static meshes).
    void (*drawIndexed)(IDirect3DDevice9* device, D3DPRIMITIVETYPE type, INT base, UINT minIndex, UINT vertices, UINT start,
                        UINT count) = nullptr;
    // Before an indexed draw of the game: true = leave it out (photo mode's Hide car).
    bool (*skipDraw)(IDirect3DDevice9* device, INT base, UINT start, UINT count) = nullptr;
    void (*setTransform)(D3DTRANSFORMSTATETYPE type, const D3DMATRIX* matrix) = nullptr;
    void (*setLight)(DWORD index, const D3DLIGHT9* light) = nullptr;
    // Before the game's Clear (not the plugin's own).
    void (*clear)(IDirect3DDevice9* device, DWORD count, const D3DRECT* rects, DWORD flags, D3DCOLOR color) = nullptr;
    // Every pixel shader created, the plugin's own too (GameGBuffer: which ones write the normal).
    void (*createPixelShader)(IDirect3DPixelShader9* shader, const DWORD* code) = nullptr;
    // RenderScale: the game's viewport and scissor rect, in its own (full-size) numbers. Set: returns
    // what to set instead (scaled into a smaller target) or the given one. Get: after the device
    // filled in its values, may give the game back its own numbers.
    const D3DVIEWPORT9* (*setViewport)(IDirect3DDevice9* device, const D3DVIEWPORT9* viewport) = nullptr;
    void (*getViewport)(IDirect3DDevice9* device, D3DVIEWPORT9* viewport) = nullptr;
    const RECT* (*setScissorRect)(IDirect3DDevice9* device, const RECT* rect) = nullptr;
    void (*getScissorRect)(IDirect3DDevice9* device, RECT* rect) = nullptr;
    // RenderScale: the game's Clear rects and StretchRect rects (null = the whole surface); returns the
    // rects to use instead, or the given ones. The Clear's flags and values: a depth clear of the
    // scaled target is repeated at the full size.
    const D3DRECT* (*clearRects)(IDirect3DDevice9* device, DWORD count, const D3DRECT* rects, DWORD flags, float z, DWORD stencil) = nullptr;
    // MSAA: the source may be replaced (a copy out of the multisampled image takes its resolve).
    void (*stretchRects)(IDirect3DSurface9** src, const RECT** srcRect, IDirect3DSurface9* dst, const RECT** dstRect) = nullptr;
    // GetRenderTarget(0) called from another mod's DLL (not the game, not this plugin, not a system
    // DLL): the surface to report instead of `bound` (null: `bound`). GameHdr: the game's own
    // target while the float one stands in, so CenterSpeed finds the car drawn into the back buffer.
    IDirect3DSurface9* (*otherModRenderTarget)(IDirect3DSurface9* bound) = nullptr;
};

bool install(const DeviceCallbacks& callbacks);

// Hosted by Horizon Host (TMVS 2.0 modules, src/modules): instead of install(). The host's Direct3D
// hook owns Direct3DCreate9, CreateDevice, Present and Reset and calls these from its device callbacks
// (HorizonDeviceCallbacks); the device's other methods are hooked here as in install()'s mode. Reset
// and Present are never hooked here then: one hook layer for them, the host's.
void installHosted(const DeviceCallbacks& callbacks);
bool hosted();
// device_created: params null when the device existed before the plugins loaded. False: known already.
bool hostedDeviceCreated(IDirect3DDevice9* device, const D3DPRESENT_PARAMETERS* params);
void hostedAdjustPresentParams(D3DPRESENT_PARAMETERS* params); // before CreateDevice and every Reset
void hostedBeforeReset(IDirect3DDevice9* device);
void hostedAfterReset(IDirect3DDevice9* device, HRESULT hr);
void hostedPresent(IDirect3DDevice9* device); // the host's pre_present: before its own UI is drawn
// The host's post_present (ABI minor 3): the game's Present returned. Between hostedPresent and this
// call the host draws its own interface (ImGui) on the game's device; those draws are not the game's
// and no callback sees them. Only armed once the host said it calls post_present
// (setHostPostPresent): an older host never would, and every later draw would count as the host's.
void hostedPostPresent(IDirect3DDevice9* device);
void setHostPostPresent(bool calls);
// Draws of the host's interface since the start (the log), for the check that the fence works.
long hostDrawsSkipped();

// Hooks a device that another mod created (see hook.cpp). observeOnly: watch Present / Reset only.
bool attachDevice(IDirect3DDevice9* device, bool observeOnly);
// The game's device found where the game keeps it (its viewport) although our CreateDevice detour
// never saw it created: hooked fully now. where: for the log. False when a device is hooked already.
bool attachMissedDevice(IDirect3DDevice9* device, const char* where);
// The game's device is hooked (created through our detour, handed over or found late).
bool hasGameDevice();
// True when another mod handed over the device and TMVS only watches (no depth or target changes).
bool observeOnly();
// True when another mod (the VR mod) handed over the device.
bool handedOver();
// The VR mod's per-eye camera data (TMVS_SetEyeProvider): for eye 0/1 the view and projection (16 floats
// each, D3D row-major, as SetTransform takes them) and the eye's rectangle {x, y, width, height} in the
// scene target. Returns 0 when there is no stereo frame. nullptr: no VR mod.
typedef int(__cdecl* EyeProviderFn)(int eye, float* view, float* projection, int* rect);
EyeProviderFn eyeProvider();
void setEyeProvider(EyeProviderFn fn);
// Called by the shading of a VR frame: before (the VR mod puts the game's shader state back) and after
// (it puts the game's render target back and mirrors the shaded eye to the desktop).
typedef void(__cdecl* ScenePhaseFn)(IDirect3DDevice9* device);
ScenePhaseFn sceneBegin();
ScenePhaseFn sceneEnd();
void setSceneCallbacks(ScenePhaseFn begin, ScenePhaseFn end);

// Replaces an import of the game's exe (by DLL and function name). Returns false if the exe
// doesn't import it.
bool patchGameImport(const char* dll, const char* function, void* replacement, void** originalOut);
void remove();

// Free address space and video memory, to the log (failed resource creations are
// logged by themselves).
void logMemory(const char* when);

// Once per engine frame (the engine's frame hook, independent of Direct3D): logs ("hook diag:")
// when the game's device left our vtable or our Reset/Present slots, and when 120 frames pass
// without a Present through our detour. Logging only.
void diagFrame();

// Calls made by the plugin itself between these are not traced or intercepted.
void beginInternal();
void endInternal();

// Where the draw being made right now comes from when it is another mod's code (CenterSpeed's digits,
// any overlay): the return address of the call, else nullptr. Valid inside the draw callbacks.
const void* foreignDrawCaller();
// While the plugin draws a game draw once more (the MSAA depth copy, inside an internal scope), another
// mod's hook behind ours that asks for the render target is still answered as during the game's draw.
void setRedrawForOtherMods(bool on);
// Our redraws (the MSAA depth copy) straight into d3d9, past other mods' hooks (true), or through them.
void setBareRedraws(bool on);
// [Debug] BodyHook: 0 off, 1 count draws that reach d3d9 past our entry hook, 2 also copy them into the readable depth.
void setBodyHookMode(int mode);
// [Debug] LateCopy: the copy into the readable depth made at d3d9 + 5 (with the state every mod set) instead of after the call.
void setLateCopy(bool on);

struct InternalScope {
    InternalScope() { beginInternal(); }
    ~InternalScope() { endInternal(); }
};

} // namespace hook
} // namespace tmshaders
