#include "overlay.h"
#include "modules/modules.h"
#include "menu.h"
#include "autoquality.h"
#include "clips/clips.h"
#include "config.h"
#include "engine.h"
#include "hook.h"
#include "horizon.h"
#include "keys.h"
#include "pipeline.h"
#include "log.h"
#include "lut.h"
#include "misc/misc.h"
#include "modpack.h"
#include "photo.h"
#include "smoothcopy.h"
#include "thumbnails.h"
#include "update.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "backends/imgui_impl_dx9.h"
#include "backends/imgui_impl_win32.h"
#include "tm_shaders_version.h"
#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>

extern "C" IMAGE_DOS_HEADER __ImageBase; // this DLL's base = its HMODULE
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace tmshaders {
namespace overlay {
namespace {

bool g_initialized = false;
HWND g_hwnd = nullptr;
WNDPROC g_originalWndProc = nullptr;
Status g_status;
// The compare split's bar at the bottom (the two looks, the other side switchable) was drawn last
// frame: it takes the mouse over it, also with the menu closed.
bool g_splitBar = false;
bool g_photoPanel = false; // photo mode's panel is on screen this frame (it takes the mouse over itself)
// Horizon Host's menu is open (and the switch says to give way): nothing of ours is drawn, our ImGui
// takes no input, and only the effects key works. The menu's own state (open, page, windows) stays as
// it is and comes back when Horizon's menu closes. Set once a frame by draw().
bool g_horizonHides = false;

// Sharing the mouse with the other mod that hooks this window (100% TMX + Bingo). The property's
// value is the HMODULE of the mod that wants the mouse right now; whoever finds it taken by a mod
// that is still loaded leaves mouse messages alone.
const wchar_t* const kMouseOwner = L"TMMods.MouseOwner";
HANDLE selfHandle() {
    return reinterpret_cast<HANDLE>(&__ImageBase);
}
unsigned g_drawFrame = 0; // draw() calls: the answer below is kept for one frame
bool foreignOwnsMouse(HWND hwnd) {
    HANDLE owner = GetPropW(hwnd, kMouseOwner);
    if (!owner || owner == selfHandle()) return false;
    // Still loaded? A mod that went away with the property set must not leave us deaf. Asked on
    // every mouse message while the other mod holds the property, and GetModuleHandleExW takes the
    // loader lock: the answer holds for this frame (and at most 100 ms, should draw() stop).
    static HANDLE s_owner = nullptr;
    static unsigned s_frame = 0;
    static DWORD s_tick = 0;
    static bool s_loaded = false;
    const DWORD now = GetTickCount();
    if (owner == s_owner && s_frame == g_drawFrame && now - s_tick < 100) return s_loaded;
    HMODULE module = nullptr;
    s_loaded = GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                  reinterpret_cast<LPCWSTR>(owner), &module) != 0;
    s_owner = owner;
    s_frame = g_drawFrame;
    s_tick = now;
    return s_loaded;
}
// Z-order between the two mods' overlays: the one that drew last is on top and gets the mouse when
// both menus lie under the pointer. After our ImGui render we write our HMODULE here; at the start
// of the next frame the property still holds the last writer, so "it is ours" = we were on top.
const wchar_t* const kTopOverlay = L"TMMods.TopOverlay";
bool g_weAreTop = false;
void updateTop() {
    g_weAreTop = g_hwnd && GetPropW(g_hwnd, kTopOverlay) == selfHandle();
}
void removeTop() {
    g_weAreTop = false;
    if (g_hwnd && GetPropW(g_hwnd, kTopOverlay) == selfHandle()) RemovePropW(g_hwnd, kTopOverlay);
}
// Every frame: take the property when we want the mouse and it is free (or the other mod has it but
// we are on top, so our menu is what the pointer is over), give it back when we don't want it.
void publishMouseOwner(bool want) {
    if (!g_hwnd) return;
    HANDLE owner = GetPropW(g_hwnd, kMouseOwner);
    if (want && owner != selfHandle() && (!owner || g_weAreTop || !foreignOwnsMouse(g_hwnd))) SetPropW(g_hwnd, kMouseOwner, selfHandle());
    else if (!want && owner == selfHandle()) RemovePropW(g_hwnd, kMouseOwner);
}

// ImGui's DX9 renderer draws with the fixed-function pipeline and sets only part of its state.
// The rest is whatever the game's last draw left. In the replay viewer that looks like a
// projected texture transform on stage 0 (my screen 106: the preset pictures smeared
// into a fan from their corner, every fill and every letter, which all sample the font texture,
// gone); the log line below names what was found. The
// states below are set to their defaults for our draw and given back afterwards: the game may
// remember what it set and not set it again. Every state that can change what a fixed-function draw of
// textured triangles writes and that the backend leaves alone is here (ESWC 2026-12-09: the split panel
// flickered while the game left MIPFILTER on in some frames and not in others); the backend sets the
// viewport, shaders, FVF, blending, depth, stencil, fog, alpha test, culling, scissor, stage 0's ops and
// stage 1 off (stages 2+ unused then). Counted per state over a minute (noteStates, the log).
constexpr int kCleanValues = 19;
// After the values: stream 0's frequency (instancing), a depth surface smaller than the screen, another depth
// surface bound, another target bound (ScreenTarget).
constexpr int kStreamFrequency = kCleanValues, kDepthSmaller = kCleanValues + 1, kDepthOther = kCleanValues + 2, kTargetOther = kCleanValues + 3;
unsigned g_stateDiffers[kCleanValues + 4] = {};
unsigned g_stateFrames = 0;
const char* g_cleanNames[kCleanValues] = {}; // the values' names, for the line (filled by the first draw)
DWORD g_stateSince = 0;

struct CleanFixedFunction {
    struct Value {
        int kind; // 0 render state, 1 stage 0, 2 sampler 0
        DWORD state, clean, saved;
        const char* name;
    };
    Value values[kCleanValues] = {
        {1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE, 0, "TEXTURETRANSFORMFLAGS"},
        {1, D3DTSS_TEXCOORDINDEX, 0, 0, "TEXCOORDINDEX"},
        {1, D3DTSS_RESULTARG, D3DTA_CURRENT, 0, "RESULTARG"},
        {2, D3DSAMP_SRGBTEXTURE, FALSE, 0, "SRGBTEXTURE"},
        {2, D3DSAMP_MIPFILTER, D3DTEXF_NONE, 0, "MIPFILTER"},
        {2, D3DSAMP_MAXMIPLEVEL, 0, 0, "MAXMIPLEVEL"},
        {2, D3DSAMP_MIPMAPLODBIAS, 0, 0, "MIPMAPLODBIAS"},
        {0, D3DRS_SRGBWRITEENABLE, FALSE, 0, "SRGBWRITEENABLE"},
        {0, D3DRS_COLORWRITEENABLE, 0xF, 0, "COLORWRITEENABLE"},
        {0, D3DRS_VERTEXBLEND, D3DVBF_DISABLE, 0, "VERTEXBLEND"},
        {0, D3DRS_INDEXEDVERTEXBLENDENABLE, FALSE, 0, "INDEXEDVERTEXBLENDENABLE"},
        {0, D3DRS_CLIPPLANEENABLE, 0, 0, "CLIPPLANEENABLE"},
        {0, D3DRS_WRAP0, 0, 0, "WRAP0"},
        // NVIDIA's alpha to coverage switch (the mod's MSAA sets it on cut-out draws) and its other switch.
        {0, D3DRS_ADAPTIVETESS_Y, 0, 0, "ADAPTIVETESS_Y (alpha to coverage)"},
        {0, D3DRS_ADAPTIVETESS_X, 0, 0, "ADAPTIVETESS_X"},
        {0, D3DRS_MULTISAMPLEMASK, 0xffffffffu, 0, "MULTISAMPLEMASK"},
        {0, D3DRS_POINTSPRITEENABLE, FALSE, 0, "POINTSPRITEENABLE"},
        {2, D3DSAMP_ADDRESSW, D3DTADDRESS_CLAMP, 0, "ADDRESSW"},
        {2, D3DSAMP_ELEMENTINDEX, 0, 0, "ELEMENTINDEX"},
    };
    UINT frequency = 1; // stream 0 (instancing)
    IDirect3DDevice9* device;

    // counted: a frame with the Misc page's windows (the split panel, the minimap), for the minute's count.
    CleanFixedFunction(IDirect3DDevice9* d, bool counted) : device(d) {
        char found[400] = "";
        int n = 0;
        if (counted) g_stateFrames++;
        for (int i = 0; i < kCleanValues; i++) {
            Value& v = values[i];
            g_cleanNames[i] = v.name;
            if (v.kind == 0) device->GetRenderState(static_cast<D3DRENDERSTATETYPE>(v.state), &v.saved);
            else if (v.kind == 1) device->GetTextureStageState(0, static_cast<D3DTEXTURESTAGESTATETYPE>(v.state), &v.saved);
            else device->GetSamplerState(0, static_cast<D3DSAMPLERSTATETYPE>(v.state), &v.saved);
            if (v.saved == v.clean) continue;
            if (counted) g_stateDiffers[i]++;
            if (n < 340) n += snprintf(found + n, sizeof(found) - n, " %s=0x%lx", v.name, v.saved);
            set(v, v.clean);
        }
        if (FAILED(device->GetStreamSourceFreq(0, &frequency))) frequency = 1;
        if (frequency != 1) {
            if (counted) g_stateDiffers[kStreamFrequency]++;
            if (n < 340) n += snprintf(found + n, sizeof(found) - n, " stream 0 frequency=0x%x", frequency);
            device->SetStreamSourceFreq(0, 1);
        }
        // For the log: what the game left, each time it changes (the replay viewer's is the one
        // that broke the menu; which state it was, the log tells).
        static char s_last[400] = "";
        static int s_lines = 0;
        if (strcmp(found, s_last) != 0 && s_lines < 40) {
            s_lines++;
            strcpy_s(s_last, found);
            TMVS_LOG("menu: drawn with the game's fixed-function state set back to defaults:%s", *found ? found : " (nothing to set back)");
        }
    }
    ~CleanFixedFunction() {
        for (const Value& v : values) {
            if (v.saved != v.clean) set(v, v.saved);
        }
        if (frequency != 1) device->SetStreamSourceFreq(0, frequency);
    }
    void set(const Value& v, DWORD value) {
        if (v.kind == 0) device->SetRenderState(static_cast<D3DRENDERSTATETYPE>(v.state), value);
        else if (v.kind == 1) device->SetTextureStageState(0, static_cast<D3DTEXTURESTAGESTATETYPE>(v.state), value);
        else device->SetSamplerState(0, static_cast<D3DSAMPLERSTATETYPE>(v.state), value);
    }
};

// The back buffer as render target 0 for our drawing, and no depth surface (the game's targets, depth and
// viewport given back afterwards). ok: the back buffer is bound now; switched: it wasn't before. The depth
// surface is let go every frame: ImGui draws without depth, but a bound one smaller than the screen or with
// another multisampling than the back buffer (the mod's 4x MSAA depth) makes the draws invalid, and the driver
// may drop them in exactly those frames. note() logs each change of what was found.
struct ScreenTarget {
    IDirect3DDevice9* device;
    IDirect3DSurface9* back = nullptr;
    IDirect3DSurface9* saved[4] = {};
    IDirect3DSurface9* savedDepth = nullptr;
    D3DVIEWPORT9 viewport = {};
    bool ok = false, switched = false, depthLetGo = false;

    ScreenTarget(IDirect3DDevice9* d, bool counted) : device(d) {
        if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back)) || !back) return;
        for (DWORD i = 0; i < 4; i++) {
            if (FAILED(device->GetRenderTarget(i, &saved[i]))) saved[i] = nullptr;
        }
        device->GetViewport(&viewport);
        if (FAILED(device->GetDepthStencilSurface(&savedDepth))) savedDepth = nullptr;
        if (savedDepth) {
            D3DSURFACE_DESC b = {}, z = {};
            back->GetDesc(&b);
            savedDepth->GetDesc(&z);
            if (counted && (z.Width < b.Width || z.Height < b.Height)) g_stateDiffers[kDepthSmaller]++;
            else if (counted && (z.MultiSampleType != b.MultiSampleType || z.MultiSampleQuality != b.MultiSampleQuality))
                g_stateDiffers[kDepthOther]++;
            depthLetGo = SUCCEEDED(device->SetDepthStencilSurface(nullptr));
        }
        if (saved[0] == back) {
            ok = true; // as usual
            return;
        }
        if (counted) g_stateDiffers[kTargetOther]++;
        ok = SUCCEEDED(device->SetRenderTarget(0, back));
        if (!ok) return;
        switched = true;
        for (DWORD i = 1; i < 4; i++) {
            if (saved[i]) device->SetRenderTarget(i, nullptr);
        }
    }
    ~ScreenTarget() {
        if (switched) {
            device->SetRenderTarget(0, saved[0]); // never null: render target 0 was there
            for (DWORD i = 1; i < 4; i++) {
                if (saved[i]) device->SetRenderTarget(i, saved[i]);
            }
        }
        if (depthLetGo) device->SetDepthStencilSurface(savedDepth);
        if (switched || depthLetGo) device->SetViewport(&viewport);
        for (IDirect3DSurface9* t : saved) {
            if (t) t->Release();
        }
        if (savedDepth) savedDepth->Release();
        if (back) back->Release();
    }
    void note(bool began) const {
        static int s_last = -1, s_lines = 0;
        const int state = (!ok ? 1 : switched ? 2 : 0) + (began ? 0 : 4);
        if (state == s_last || s_lines >= 30) return;
        s_last = state;
        s_lines++;
        D3DSURFACE_DESC desc = {};
        if (switched && saved[0]) saved[0]->GetDesc(&desc);
        TMVS_LOG("menu: drawn %s%s", !ok ? "nowhere (the back buffer could not be bound)"
                                    : switched ? "onto the back buffer, bound by us (the game had left another target bound at its Present)"
                                               : "onto the back buffer (the game's target at its Present)",
                 began ? "" : ", into a scene that was still open (BeginScene refused)");
        if (switched && saved[0]) TMVS_LOG("menu: the target the game had left bound: %ux%u format %d", desc.Width, desc.Height, static_cast<int>(desc.Format));
    }
};

// Once a minute, when the Misc page's windows were on screen: in how many of those frames the game had left
// each state other than our draw needs (each set back or let go for the draw), so a flicker that comes and goes
// shows whether a state came and went with it.
void logStates() {
    const DWORD now = GetTickCount();
    if (!g_stateSince) g_stateSince = now;
    if (now - g_stateSince < 60000) return;
    if (g_stateFrames) {
        static const char* const kExtra[] = {"stream 0 frequency (instancing)", "a depth surface smaller than the screen",
                                             "a depth surface multisampled unlike the screen", "another render target"};
        char list[1024] = "";
        int n = 0;
        for (int i = 0; i < kCleanValues + 4; i++) {
            if (!g_stateDiffers[i] || n > 900) continue;
            const char* name = i < kCleanValues ? (g_cleanNames[i] ? g_cleanNames[i] : "?") : kExtra[i - kCleanValues];
            n += snprintf(list + n, sizeof(list) - n, "%s%s %u", n ? ", " : "", name, g_stateDiffers[i]);
        }
        TMVS_LOG("menu: the last %.0f s, %u frames with the Misc windows (split times, minimap): states the game left that our draw sets "
                 "back or lets go: %s", (now - g_stateSince) / 1000.0, g_stateFrames, n ? list : "none");
    }
    memset(g_stateDiffers, 0, sizeof(g_stateDiffers));
    g_stateFrames = 0;
    g_stateSince = now;
}

// Which button a mouse message is about (0 left, 1 right, 2 middle, 3/4 X1/X2), -1 for others;
// up = it is the release.
int mouseButton(UINT msg, WPARAM wparam, bool& up) {
    up = false;
    switch (msg) {
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: return 0;
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: return 1;
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: return 2;
    case WM_XBUTTONDOWN: case WM_XBUTTONDBLCLK: return GET_XBUTTON_WPARAM(wparam) == XBUTTON2 ? 4 : 3;
    case WM_LBUTTONUP: up = true; return 0;
    case WM_RBUTTONUP: up = true; return 1;
    case WM_MBUTTONUP: up = true; return 2;
    case WM_XBUTTONUP: up = true; return GET_XBUTTON_WPARAM(wparam) == XBUTTON2 ? 4 : 3;
    }
    return -1;
}
// A press we swallowed: its release is swallowed too, and only then (a release the game never
// saw the press of is harmless, a press it saw whose release is eaten is a stuck button).
bool g_swallowedButton[5] = {};
// Detached menu windows kept on screen with the menu closed (menu::pinnedWindows): their mouse is
// handled like the compare split's bar.
bool g_pinned = false;

// The mouse for the split's bar with the menu closed: moves always (hover), presses only over it
// (or while ImGui holds one: its release), so the game keeps every other click and its mouse
// capture (the backend takes and releases the capture with each press).
bool splitBarMouse(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (!(g_splitBar || g_photoPanel || g_pinned) || msg < WM_MOUSEFIRST || msg > WM_MOUSELAST || !ImGui::GetCurrentContext()) return false;
    ImGuiIO& io = ImGui::GetIO();
    const bool held = io.MouseDown[0] || io.MouseDown[1] || io.MouseDown[2];
    if (msg != WM_MOUSEMOVE && !io.WantCaptureMouse && !held) return false;
    ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam);
    return msg != WM_MOUSEMOVE;
}

// Photo mode's compact panel, top right: the look's exposure, vignette and grain, the lens (aperture,
// zoom, focus), the colour look-up table's strength, hide car / HUD. Drawn at
// Present like the line at the top left: never in the photos. Its key hides it all.
void drawPhotoPanel() {
    Config& config = Config::get();
    const float s = menu::scale();
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(size.x - 16.0f * s, 16.0f * s), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.7f);
    ImGui::Begin("##photoPanel", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
    ImGui::TextDisabled("Photo   %s hides this", keys::name(keys::get(keys::Action::PhotoPanel)).c_str());
    ImGui::PushItemWidth(170.0f * s);
    // With the effects off photo mode shows the game's own image (lens and sharpening only): the look has no say.
    const bool effects = config.settings.enabled;
    if (!effects) {
        ImGui::TextDisabled("Effects are off");
        ImGui::SameLine();
        if (ImGui::SmallButton("Turn on")) {
            config.settings.enabled = true;
            config.markDirty();
        }
    }
    ImGui::BeginDisabled(!effects);
    if (ImGui::SliderFloat("Exposure", &config.settings.exposure, -2.0f, 2.0f, "%+.1f EV")) {
        config.markDirty();
        menu::lookEdited(config, config.settings);
    }
    char aperture[32];
    snprintf(aperture, sizeof(aperture), "f/%.1f", photo::fNumber(config.photoDof));
    if (ImGui::SliderFloat("Aperture", &config.photoDof, 0.0f, 1.0f, aperture)) config.markDirty();
    ImGui::SliderFloat("Zoom", &photo::zoom(), 1.0f, 8.0f, "%.1fx", ImGuiSliderFlags_Logarithmic);
    if (ImGui::SliderFloat("Vignette", &config.settings.vignette, 0.0f, 1.0f, "%.2f")) {
        config.markDirty();
        menu::lookEdited(config, config.settings);
    }
    if (ImGui::SliderFloat("Film grain", &config.settings.filmGrain, 0.0f, 0.15f, "%.3f")) {
        config.markDirty();
        menu::lookEdited(config, config.settings);
    }
    if (!config.lutFile.empty() && ImGui::SliderFloat("Look strength", &config.lutAmount, 0.0f, 1.0f, "%.2f")) config.markDirty();
    ImGui::EndDisabled();
    ImGui::PopItemWidth();
    if (ImGui::Button("Clear focus")) photo::clearFocus();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Back to automatic focus. Middle click in the picture sets it.");
    if (ImGui::Checkbox("Hide car", &config.photoHideCar)) config.markDirty();
    // The 2006 engine: no hooks for the editor or the interface (photos never include the HUD anyway).
    if (!engine::legacy()) {
        if (ImGui::Checkbox("Hide editor", &config.photoHideEditor)) config.markDirty();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The replay editor's panels (the game's Tab key); the 3D view fills the screen.");
        if (ImGui::Checkbox("Hide HUD", &config.photoHideHud)) config.markDirty();
    }
    ImGui::End();
}

// Why the menu opened or closed this frame, for the log (null: its own close button).
const char* g_menuWhy = nullptr;

// A hotkey's window message (handleHotkeys does the action when polling sees the key). One nobody
// pressed (scan code 0: dev.ini's key actions, posted) is never seen by polling: it is done from
// here. For the log: how old the message is and when polling saw the key, so a late message
// pump shows (my report: in the replay viewer the menu came seconds late).
void hotkeyMessage(unsigned vk, keys::Action action, LPARAM lparam) {
    const bool posted = ((lparam >> 16) & 0xFF) == 0;
    if (posted) keys::push(action);
    else keys::messageKey(vk, action); // a real press: done from here if polling is blind (RivaTuner)
    static int s_lines = 0;
    if (s_lines >= 100) return;
    s_lines++;
    const DWORD now = GetTickCount();
    const long age = static_cast<long>(now - static_cast<DWORD>(GetMessageTime()));
    const DWORD polled = keys::polledAt(vk);
    char seen[64] = "not yet";
    if (polled && now - polled < 60000) snprintf(seen, sizeof(seen), "%lu ms before", now - polled);
    TMVS_LOG("keys: window message for %s (%s)%s, %ld ms old; polling saw the key %s", keys::name(keys::get(action)).c_str(),
             keys::info(action).name, posted ? " nobody pressed (done from the message)" : "", age, seen);
}

// TMVS as Horizon modules: our own full menu asked for (toggleHostedMenu).
bool g_hostedFullMenu = false;

// Once a frame (draw): the hotkeys polled, the menu, effects and photo ones done here; Capture,
// Reload and Trace wait for plugin.cpp's take().
void handleHotkeys() {
    Config& config = Config::get();
    const bool typing = g_initialized && config.showOverlay && ImGui::GetCurrentContext() && ImGui::GetIO().WantTextInput;
    keys::poll(typing);
    if (g_horizonHides) {
        // The keys of things that would draw over Horizon's menu, or that only make sense with ours,
        // wait until it closes (dropped, not kept for later). Capture, Reload and Trace too: plugin.cpp
        // takes them after this.
        for (keys::Action a : {keys::Action::Menu, keys::Action::Photo, keys::Action::PhotoSplit, keys::Action::PhotoPanel,
                               keys::Action::Capture, keys::Action::Reload, keys::Action::Trace})
            keys::take(a);
    }
    if (keys::take(keys::Action::Menu) && !modules::hosted()) { // TMVS 2.0 as Horizon modules: Horizon's menu only
        config.showOverlay = !config.showOverlay;
        g_menuWhy = "its key";
    }
    if (keys::take(keys::Action::Effects)) {
        config.settings.enabled = !config.settings.enabled;
        config.markDirty();
        TMVS_LOG("effects: %s (its key)", config.settings.enabled ? "on" : "off");
    }
    if (keys::take(keys::Action::PhotoSplit)) photo::toggleSplit();
    if (keys::take(keys::Action::Photo)) photo::toggle();
    if (keys::take(keys::Action::PhotoPanel)) photo::togglePanel();
}


// Our part of a message: true = we take it, the game must not see it.
bool ours(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    Config& config = Config::get();
    bool releaseUp = false;
    const int button = mouseButton(msg, wparam, releaseUp);
    // The other mod has the mouse: its menu is under the pointer. Not ours, not photo mode's.
    // (A release of a press ImGui already took is still shown to it, so nothing sticks.)
    if (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST && foreignOwnsMouse(hwnd)) {
        if (ImGui::GetCurrentContext()) {
            // On top of the other mod's window we keep hovering (moves only, no buttons), so we can take
            // the mouse next frame when the pointer is over our menu. Underneath we stay out of sight.
            if (msg == WM_MOUSEMOVE && g_weAreTop) ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam);
            else if (msg == WM_MOUSEMOVE) ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX);
            else if (releaseUp && ImGui::GetIO().MouseDown[button]) ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam);
        }
        return false;
    }
    if (keys::capturing() && (!config.showOverlay || g_horizonHides)) keys::cancelCapture(); // the menu was closed or hidden meanwhile
    if (g_horizonHides) {
        if ((msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) && !(lparam & (1 << 30)) &&
            keys::resolve(static_cast<unsigned>(wparam), false) == keys::Action::Effects) {
            hotkeyMessage(static_cast<unsigned>(wparam), keys::Action::Effects, lparam);
            return true;
        }
        return false;
    }
    // The menu's "Change" button waits for the next key: nothing else sees it (not the hotkeys,
    // not the menu, not the game's window procedure). Esc cancels; the game's Esc is held back
    // the way it is for closing the menu.
    if (keys::capturing() && (msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP || msg == WM_CHAR ||
                              msg == WM_SYSCHAR || msg == WM_DEADCHAR)) {
        if (wparam == VK_ESCAPE && (msg == WM_KEYDOWN || msg == WM_KEYUP)) engine::swallowEscape();
        if (keys::feed(msg, wparam, lparam)) return true;
    }
    if ((msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) && !(lparam & (1 << 30))) {
        // The menu, effects and photo keys: done once a frame by polling (handleHotkeys), as Capture,
        // Reload and Trace are; their messages are only kept from the game here. In the replay viewer
        // the messages came seconds late (my report), polling sees the key at the next frame.
        // With a text field in the menu focused only F keys count, so typing can't trigger them.
        const bool typing = config.showOverlay && ImGui::GetIO().WantTextInput;
        const keys::Action action = keys::resolve(static_cast<unsigned>(wparam), typing);
        switch (action) {
        case keys::Action::Menu:
        case keys::Action::Effects:
        case keys::Action::PhotoSplit:
        case keys::Action::Photo:
        case keys::Action::PhotoPanel:
            hotkeyMessage(static_cast<unsigned>(wparam), action, lparam);
            return true;
        case keys::Action::Capture:
        case keys::Action::Reload:
        case keys::Action::Trace:
            keys::messageKey(static_cast<unsigned>(wparam), action); // the game still gets the key
            break;
        default:
            break;
        }
        // Esc closes the menu first, then leaves photo mode; only then does the game get it.
        if (wparam == VK_ESCAPE && (config.showOverlay || photo::active())) {
            if (config.showOverlay) {
                config.showOverlay = false;
                g_menuWhy = "Esc";
            } else {
                photo::toggle();
            }
            engine::swallowEscape();
            return true;
        }
    }
    if ((msg == WM_KEYDOWN || msg == WM_KEYUP) && wparam == VK_ESCAPE && GetAsyncKeyState(VK_ESCAPE) < 0 && engine::escapeSwallowed()) return true;
    if (config.showOverlay) {
        // The game reads its keys itself and never turns key presses into characters, so the
        // menu's text fields stayed empty: while one has the focus, make the WM_CHAR here
        // (unless the game's own loop already did).
        if (msg == WM_KEYDOWN && ImGui::GetIO().WantTextInput) {
            MSG queued;
            if (!PeekMessageW(&queued, hwnd, WM_CHAR, WM_CHAR, PM_NOREMOVE)) {
                MSG key{hwnd, msg, wparam, lparam, 0, {}};
                TranslateMessage(&key);
            }
        }
        if (msg == WM_MOUSEWHEEL) {
            // My report: the wheel didn't scroll the menu. Once: does it get here at all?
            static bool logged = false;
            if (!logged) {
                logged = true;
                const ImGuiWindow* hovered = ImGui::GetCurrentContext() ? ImGui::GetCurrentContext()->HoveredWindow : nullptr;
                TMVS_LOG("menu: mouse wheel %d over %s", static_cast<int>(GET_WHEEL_DELTA_WPARAM(wparam)), hovered ? hovered->Name : "nothing");
            }
        }
        if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam)) return true;
        // Only swallow the mouse over the menu itself, so the game's own menus stay clickable.
        if (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST && ImGui::GetIO().WantCaptureMouse) return true;
        if ((msg == WM_KEYDOWN || msg == WM_CHAR) && ImGui::GetIO().WantCaptureKeyboard) return true;
    }
    if (!config.showOverlay && splitBarMouse(hwnd, msg, wparam, lparam)) return true;
    // Photo mode: focus click and depth of field on the wheel (the game doesn't see them).
    if (photo::handleMessage(hwnd, msg, wparam, lparam)) return true;
    return false;
}

LRESULT CALLBACK hookedWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == WM_ACTIVATEAPP) {
        // F keys pressed in another program must not count when the game is back (polling reads
        // the keyboard, not the game's messages). For the log: device resets follow these.
        if (!wparam) keys::focusLost();
        static int s_lines = 0;
        if (s_lines < 100) {
            s_lines++;
            TMVS_LOG("window: the game %s", wparam ? "is in front again" : "lost the focus");
        }
    }
    bool up = false;
    const int button = mouseButton(msg, wparam, up);
    bool taken = ours(hwnd, msg, wparam, lparam);
    if (button >= 0) {
        // A release goes where its press went: swallowed only if the press was.
        if (up) {
            taken = g_swallowedButton[button];
            g_swallowedButton[button] = false;
        } else {
            g_swallowedButton[button] = taken;
        }
    }
    if (taken) return 0;
    return CallWindowProcW(g_originalWndProc, hwnd, msg, wparam, lparam);
}

void init(IDirect3DDevice9* device) {
    D3DDEVICE_CREATION_PARAMETERS cp{};
    if (FAILED(device->GetCreationParameters(&cp))) return;
    g_hwnd = cp.hFocusWindow;
    if (!g_hwnd) return;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    // The game drives its own (hardware) cursor and hides it in many states, so the menu
    // draws its own pointer and never touches the OS cursor.
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;

    menu::setupStyle(g_hwnd);

    // Is there a newer version on GitHub? (Background; the answer shows in the menu.)
    if (Config::get().checkUpdates) update::check();

    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX9_Init(device);
    g_originalWndProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(hookedWndProc)));
    keys::setGameWindow(g_hwnd); // hotkeys only react while the game is in front
    g_initialized = true;
}

// The Resource packs page's packs: the Mod folders read when the page first shows and on
// Refresh; their pictures are made on a thread (thumbnails::packPreview).
struct GamePacks : menu::ResourcePacks {
    IDirect3DDevice9* device = nullptr;
    std::vector<modpack::Pack> found;
    std::vector<Pack> shown;
    bool scanned = false;

    void ensure() {
        if (!scanned) refresh();
    }
    const std::vector<Pack>& packs() override {
        ensure();
        return shown;
    }
    std::vector<std::string> environments() override {
        ensure();
        return modpack::environments(found);
    }
    void refresh() override {
        scanned = true;
        found = modpack::scan();
        shown.clear();
        for (const modpack::Pack& p : found) {
            Pack s;
            s.environment = p.environment;
            s.name = p.name;
            const int n = WideCharToMultiByte(CP_UTF8, 0, p.file.c_str(), static_cast<int>(p.file.size()), nullptr, 0, nullptr, nullptr);
            s.file.assign(n > 0 ? n : 0, '\0');
            if (n > 0) WideCharToMultiByte(CP_UTF8, 0, p.file.c_str(), static_cast<int>(p.file.size()), &s.file[0], n, nullptr, nullptr);
            char detail[96];
            snprintf(detail, sizeof(detail), "%.1f MB%s", static_cast<double>(p.size) / (1024.0 * 1024.0), p.linked ? ", downloaded for a map" : "");
            s.detail = detail;
            s.usable = !engine::modPacksHooked() || engine::modPackKnown(p.environment.c_str(), p.file);
            shown.push_back(s);
        }
        TMVS_LOG("modpack: %u packs in %ls", static_cast<unsigned>(found.size()), modpack::skinsFolder().c_str());
    }
    ImTextureID preview(size_t index, int& width, int& height) override {
        width = height = 0;
        if (index >= found.size()) return ImTextureID{};
        IDirect3DTexture9* texture = thumbnails::packPreview(device, found[index].path, found[index].written, width, height);
        return static_cast<ImTextureID>(reinterpret_cast<intptr_t>(texture));
    }
    void openFolder(const std::string& environment) override {
        int n = MultiByteToWideChar(CP_UTF8, 0, environment.c_str(), -1, nullptr, 0);
        std::wstring env(n > 0 ? n - 1 : 0, L'\0');
        if (n > 1) MultiByteToWideChar(CP_UTF8, 0, environment.c_str(), -1, &env[0], n);
        const std::wstring folder = modpack::skinsFolder() + L"\\" + env + L"\\Mod";
        CreateDirectoryW((modpack::skinsFolder() + L"\\" + env).c_str(), nullptr);
        CreateDirectoryW(folder.c_str(), nullptr);
        ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    std::string status() override { return engine::modPackStatus(); }
    Live live() override {
        const engine::ModPackLive l = engine::modPackLive();
        Live out;
        out.possible = l.possible;
        out.differs = l.differs;
        out.environment = l.environment;
        out.shown = l.shown;
        out.wanted = l.wanted;
        return out;
    }
    std::string applyNow() override {
        std::string status;
        engine::applyModPackNow(status);
        return status;
    }
    bool hooked() override { return engine::modPacksHooked(); }
};
GamePacks g_packs;

} // namespace


void shutdown() {
    if (g_hwnd) {
        publishMouseOwner(false); // never leave the other mod deaf
        removeTop();
    }
}

void preReset() {
    if (g_initialized) ImGui_ImplDX9_InvalidateDeviceObjects();
}

void postReset() {
    if (g_initialized) ImGui_ImplDX9_CreateDeviceObjects();
}

void setStatus(const Status& status) {
    g_status = status;
}

bool consumeReloadRequest() {
    return menu::consumeReloadRequest();
}

// The compare split's bar: your look's name on its side of the line, the other side's (the game's
// image or a preset) as a list on the other (menu::drawSplitBar, TrackMania 2's too). A line above
// the list when the frame, lit for your look, can't show the preset's light (photo::splitLightNote).
void drawSplitBar() {
    const Config& config = Config::get();
    menu::drawSplitBar(config.preset.empty() ? std::string("Your look") : config.preset, photo::splitPreset(), photo::splitPosition(),
                       photo::splitSwapped(), photo::splitLightNote());
}

// The welcome badge: a notch at the top centre with the logo, the mod's name and version and the
// keys for the menu and the effects (the menu's key is F5 when CenterSpeed has F8, keys.cpp), for
// 10 s from the first time the game shows its menus or login screen after starting, as TrackMania 2's
// build greets. Never in a race, a replay, the editor, the video export or photos.
constexpr DWORD kWelcomeMs = 10000, kWelcomeFadeMs = 800;
DWORD g_welcomeStart = 0;
bool g_welcomeDone = false;

bool statusLineWanted() {
    if (g_welcomeDone) return false;
    if (!engine::active() || engine::mapOpen() || photo::active() || g_status.hideTools) {
        if (g_welcomeStart) g_welcomeDone = true; // gone once something else takes the screen
        return false;
    }
    const DWORD now = GetTickCount();
    if (!g_welcomeStart) g_welcomeStart = now;
    if (now - g_welcomeStart >= kWelcomeMs) {
        g_welcomeDone = true;
        return false;
    }
    return true;
}

void drawStatusLine(IDirect3DDevice9* device) {
    const float scale = menu::scale();
    const DWORD shown = GetTickCount() - g_welcomeStart;
    const float alpha = shown + kWelcomeFadeMs > kWelcomeMs ? static_cast<float>(kWelcomeMs - shown) / kWelcomeFadeMs : 1.0f;
    const float round = 14.0f * scale;
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, round);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0f * scale, 10.0f * scale));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    // Its top edge (with the upper rounding) above the screen: a notch hanging from the top.
    ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x * 0.5f, -round), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.82f);
    ImGui::Begin("##statusLine", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                     ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::Dummy(ImVec2(0.0f, round));
    ImFont* title = menu::titleFont();
    const float line = (title ? title->FontSize : ImGui::GetFontSize()) + ImGui::GetFontSize() + ImGui::GetStyle().ItemSpacing.y;
    const int iconSize = static_cast<int>(line + 0.5f);
    if (IDirect3DTexture9* logo = thumbnails::icon(device, iconSize)) {
        ImGui::Image(static_cast<ImTextureID>(reinterpret_cast<intptr_t>(logo)), ImVec2(line, line));
        ImGui::SameLine(0.0f, 12.0f * scale);
    }
    ImGui::BeginGroup();
    if (title) ImGui::PushFont(title);
    ImGui::TextColored(ImVec4(1.0f, 0.63f, 0.24f, 1.0f), "TM Vibrant Shaders");
    ImGui::SameLine();
    ImGui::TextDisabled("%s", TM_SHADERS_VERSION_A);
    if (title) ImGui::PopFont();
    const std::string menuKey = keys::name(keys::get(keys::Action::Menu)), effectsKey = keys::name(keys::get(keys::Action::Effects));
    ImGui::Text("%s menu   %s effects on/off", menuKey.c_str(), effectsKey.c_str());
    ImGui::EndGroup();
    ImGui::End();
    ImGui::PopStyleVar(4);
}

// The 2006 engine (engine::legacy: TrackMania Nations ESWC, Sunrise, Original), hooked for its frame
// and cameras, its map loads, and its race and local car read once a frame. What needs the game's
// materials, its light or a hook not found in this exe is not shown (nothing there would happen); the
// rest works as in Nations Forever. Per game: Sunrise and Original have the sea, ESWC's Stadium none.
static bool legacySupports(const Field& f) {
    const auto is = [&f](const char* key) { return !strcmp(f.key, key); };
    static const char* const kHidden[] = {
        // the map's light and weather (the time of day is the decoration's mood there, no load hook), the
        // game's material shaders (compiled by its own static D3DX, no import to patch), the block order
        // (TMUnlimiter is Forever's), the tone curve (TrackMania 2's)
        "GameNight", "EngineMoon", "GameSkyClouds", "GameMaterials", "GameGBuffer", "GameLight", "OverlapFix", "EvenBlockLight", "ToneCurve",
        // Forever's clear water went with Water look Clear (2.0); TrackMania 2 only
        "WaterClarity",
        // the sea's mirror texture is found through Forever's texture keeper
        "SharpWaterMirror",
        // Road sheen fix: only darkened the road there (my ESWC test 2026-12-01), off on these games
        "RoadSheenFix",
        // their grass has the game's own mowing stripes; ours are off there (pipeline.cpp, c25)
        "MowingStripes"};
    if (!strncmp(f.key, "Vr", 2)) return false; // the VR mod is TMNF's
    for (const char* key : kHidden) {
        if (is(key)) return false;
    }
    // The water: Sunrise's and Original's sea, known by its own shader with Ground materials (the water
    // effects run on it and nowhere else). ESWC's Stadium has no water.
    if (is("WaterSurfaces") || is("WaterLook") || is("WaterCalm") || is("CleanWater") || is("WaterFarReflections") || is("WaterSplash"))
        return engine::legacyGame() != 0;
    // Engine hooks found at install (each logged in tmvs-<game>.log): shown only where found.
    const engine::LegacyFeatures found = engine::legacyFeatures();
    if (is("ViewDistance")) return found.viewDistance;
    if (is("BlockDetail")) return found.blockDetail;
    if (is("GrassReach")) return found.grassReach;
    if (is("DisableGameFX")) return found.gameFx;
    return true;
}

static void legacyHost(menu::Host& host) {
    host.resourcePacks = nullptr; // no mod packs hook
    host.vrState = nullptr;
    host.smoothCopyStart = nullptr; // ForeverValidator knows only the Forever games' physics
    host.photoHideCar = true;     // the game's own visible bit of each car (engine.cpp, legacyHideCars)
    host.photoHideEditor = false; // no hook on the replay editor's panels
    host.photoAutoMode = engine::legacyFeatures().freeCam; // its free camera's switch, where found
    host.photoHideHud = false;    // nor on its interface (photos never include the HUD anyway)
    // The minimap too (2.1.1: their blocks and the replay's car read, misc/mapview.cpp), with Real look (their
    // block meshes read, misc/meshread.h).
    host.supports = legacySupports;
}

static ExternalTarget* g_ext = nullptr;
static bool g_extSeen = false;
static bool g_extThisFrame = false;
void setExternal(ExternalTarget* target) {
    g_ext = target;
    if (target) g_extSeen = g_extThisFrame = true;
}
bool externalActive() { return g_extSeen; }
bool takeExternalFrame() {
    const bool drawn = g_extThisFrame;
    g_extThisFrame = false;
    return drawn;
}
void pollHotkeys() { handleHotkeys(); }

// The pipeline's GPU timings for the Performance page.
struct Timings : menu::PassTimings {
    const Pipeline* p = nullptr;
    int count() const override { return p->passCount(); }
    const char* name(int pass) const override { return Pipeline::passName(pass); }
    float time(int pass) const override { return p->passTime(pass); }
    float total() const override { return p->totalTime(); }
} g_timings;

// What the menu's pages get from this game (the F8 menu, and a page shown in Horizon's menu).
// The game, for the Exchange theme's colour.
static menu::GameColour gameColour() {
    return menu::gameColourOf(engine::gameName());
}

// The Stadium theme's glass: the game behind the F8 menu, blurred. Horizon Host's own blur when it is there (the
// same as behind its menu; host-owned, valid until its next call or a Reset), else the pipeline's (StretchRect
// halvings). Null: the tint alone. Outside BeginScene/EndScene.
typedef void*(__cdecl* BlurNowFn)(void* device, int* w, int* h);
static ImTextureID menuBackdrop(IDirect3DDevice9* device) {
    static BlurNowFn s_blurNow = nullptr;
    if (!s_blurNow) {
        for (const wchar_t* dll : {L"host.dll", L"HorizonHost.dll"}) {
            if (HMODULE module = GetModuleHandleW(dll)) s_blurNow = reinterpret_cast<BlurNowFn>(GetProcAddress(module, "HorizonHost_BlurNow"));
            if (s_blurNow) break;
        }
    }
    int w = 0, h = 0;
    if (void* blurred = s_blurNow ? s_blurNow(device, &w, &h) : nullptr) return static_cast<ImTextureID>(reinterpret_cast<intptr_t>(blurred));
    IDirect3DTexture9* own = g_status.menuBackdrop ? g_status.menuBackdrop(device) : nullptr;
    return static_cast<ImTextureID>(reinterpret_cast<intptr_t>(own));
}

void fillHost(menu::Host& host, IDirect3DDevice9* device, bool capturing) {
    g_timings.p = g_status.pipeline;
    // The F8 menu's theme (Settings; a page for Horizon's menu takes the host's instead, drawPageForHorizon).
    host.themeChoice = true;
    host.theme = menu::ownTheme(Config::get().menuTheme, gameColour());
    host.depthAvailable = g_status.depthAvailable;
    host.engineHooks = g_status.engineHooks;
    host.sunKnown = g_status.sunKnown;
    memcpy(host.sunDirection, g_status.sunDirection, sizeof(host.sunDirection));
    host.shaderError = g_status.shaderError;
    host.timings = g_status.pipeline ? &g_timings : nullptr;
    host.picture = [device](const std::string& preset) {
        return static_cast<ImTextureID>(reinterpret_cast<intptr_t>(thumbnails::get(device, preset)));
    };
    host.icon = [device](int size) { return static_cast<ImTextureID>(reinterpret_cast<intptr_t>(thumbnails::icon(device, size))); };
    const AutoQuality* aq = g_status.autoQuality;
    host.autoQualityReduced = [aq]() -> const char* { return aq && aq->reducedCount() ? aq->summary() : nullptr; };
    host.mapLightNote = []() -> const char* {
        if (!engine::lightmapStale()) return nullptr;
        return engine::mapLitAtNight() ? "This map keeps its day shadows until you load it again."
                                       : "This map keeps its night shadows until you load it again.";
    };
    host.mapComments = [](std::string& comments) { return engine::currentMapComments(comments); };
    host.setMapComments = [](const std::string& comments) { return engine::setCurrentMapComments(comments); };
    host.fNumber = [](float dof) { return photo::fNumber(dof); };
    host.splitOn = &photo::splitOn();
    host.splitPosition = &photo::splitPosition();
    host.splitSwapped = &photo::splitSwapped();
    host.splitPreset = &photo::splitPreset();
    host.photoHideCar = true;
    host.photoOn = [] {
        if (!photo::active()) photo::toggle();
    };
    host.supports = [](const Field& f) {
        if (!strncmp(f.key, "Vr", 2)) return hook::handedOver(); // only with the VR mod
        return strcmp(f.key, "ToneCurve") != 0 && strncmp(f.key, "Legacy", 6) != 0; // ManiaPlanet / the 2006-engine games only
    };
    g_packs.device = device;
    host.resourcePacks = &g_packs;
    if (misc::kAvailable) host.miscPage = [] { misc::drawPage(); };
    host.clipsPanel = [] { clips::drawRecording(); };
    host.clipsSaving = [] { clips::drawSaving(); };
    host.smoothCopyStart = [] { smoothcopy::start(); };
    host.smoothCopyBusy = [] { return smoothcopy::busy(); };
    host.smoothCopyStatus = [] { return smoothcopy::status(); };
    host.smoothCopyTool = [] { return smoothcopy::toolFound(); };
    host.vrState = [] { return !hook::handedOver() ? 0 : (hook::observeOnly() ? 1 : 2); };
    if (engine::legacy()) legacyHost(host);
    host.hideDetached = capturing;
    host.horizon = horizon::found();
}

IDirect3DDevice9* g_drawDevice = nullptr; // the device draw() last ran on

void toggleHostedMenu(const char* why) {
    Config& config = Config::get();
    g_hostedFullMenu = !(g_hostedFullMenu && config.showOverlay);
    config.showOverlay = g_hostedFullMenu;
    g_menuWhy = why;
    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        TMVS_LOG("menu: TMVS's own menu asked for inside Horizon (%s); it takes the mouse and keys while it is open", why);
    }
}

bool hostedMenuOpen() {
    return g_hostedFullMenu && Config::get().showOverlay;
}

// Before a page is drawn in Horizon's context: our font atlas (the title font the pages push) must be
// built and on the GPU. Our own frames build it, but only once something of ours was on screen; a
// page drawn before that pushed a font of an atlas never built (no ContainerAtlas: a crash in
// SetCurrentFont, the Horizon menu preview found it). The backend's NewFrame builds it and makes its
// texture; no frame is begun. Our own context must be current.
bool readyForHorizon() {
    if (!g_initialized || !g_drawDevice || !ImGui::GetCurrentContext()) return false;
    ImGui_ImplDX9_NewFrame();
    return ImGui::GetIO().Fonts->IsBuilt();
}

bool drawPageForHorizon(int page, ImFont* titleFont, float uiScale, float room, const menu::Theme* theme, bool (*selectPage)(int)) {
    if (!g_initialized || !g_drawDevice) return false;
    menu::Host host;
    fillHost(host, g_drawDevice, false);
    host.uiScale = uiScale;
    host.uiRoom = room;
    if (theme) host.theme = *theme;
    if (selectPage) host.selectPage = selectPage;
    return menu::drawPageForHost(page, host, titleFont);
}

void abortPageForHorizon() {
    menu::abortHostDraw();
}

void draw(IDirect3DDevice9* device) {
    g_drawFrame++;
    g_drawDevice = device;
    if (!g_initialized) init(device);
    {
        const bool hides = Config::get().hideForHorizon && horizon::menuOpen();
        if (hides != g_horizonHides) {
            static int s_lines = 0;
            if (s_lines++ < 100) TMVS_LOG("menu: %s", hides ? "hidden while the Horizon menu is open" : "back (the Horizon menu closed)");
            // What our ImGui held when it stopped getting messages (a button, a key) is let go, so
            // nothing sticks when it is back.
            if (ImGui::GetCurrentContext()) {
                ImGuiIO& io = ImGui::GetIO();
                for (int b = 0; b < ImGuiMouseButton_COUNT; b++) io.AddMouseButtonEvent(b, false);
                io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
                io.ClearInputKeys();
            }
        }
        g_horizonHides = hides;
    }
    handleHotkeys(); // also without the overlay (Capture, Reload and Trace)
    // TMVS 2.0 as Horizon modules: the pages are Horizon's panels; the F8 menu and its windows show only when
    // asked for (toggleHostedMenu: the "TMVS menu" hotkey, the module page's button). Closed (its button,
    // Esc): back to the host.
    if (modules::hosted()) {
        if (!Config::get().showOverlay) g_hostedFullMenu = false;
        else if (!g_hostedFullMenu) Config::get().showOverlay = false;
    }
    // A text field of ours (or the key capture) has the keyboard: the game reads none of it.
    engine::blockGameKeyboard(g_initialized && Config::get().showOverlay && !g_horizonHides && ImGui::GetCurrentContext() &&
                              (ImGui::GetIO().WantTextInput || keys::capturing()));
    if (!g_initialized) return;
    {
        // The menu opening and closing, for the log (my report: it closed by itself).
        static bool s_shown = false;
        if (Config::get().showOverlay != s_shown) {
            s_shown = Config::get().showOverlay;
            static int s_lines = 0;
            if (s_lines < 200) {
                s_lines++;
                TMVS_LOG("menu: %s (%s)", s_shown ? "open" : "closed", g_menuWhy ? g_menuWhy : "its close button");
            }
        }
        g_menuWhy = nullptr;
    }
    const bool menu = Config::get().showOverlay;
    const char* photoHint = photo::status();
    misc::Frame tools;
    tools.device = device;
    tools.menuOpen = menu;
    tools.hide = g_status.hideTools || photo::active() || g_horizonHides;
    const bool toolsWanted = misc::wantsOverlay(tools); // once a frame: it also follows the race
    if (g_horizonHides) {
        // Nothing of ours over Horizon's menu: not the menu, its windows, photo mode's line and panel,
        // the split's bar, the Misc page's windows, the welcome badge or the clip message.
        g_splitBar = false;
        g_photoPanel = false;
        g_pinned = false;
        publishMouseOwner(false);
        removeTop();
        return;
    }
    const bool statusLine = statusLineWanted();
    // Detached windows: never in a hi-res photo's tiles or the video export's frames.
    engine::VideoExport exporting;
    const bool capturing = photo::tiling() || engine::videoExport(exporting);
    const bool pinned = !capturing && !modules::hosted() && menu::pinnedWindows();
    g_pinned = pinned && !menu;
    if (!menu) {
        Config::get().previewPreset.clear();
        if (!*photoHint && !pinned && !toolsWanted && !statusLine && !clips::toastActive()) {
            g_splitBar = false;
            g_photoPanel = false;
            publishMouseOwner(false);
            removeTop(); // nothing of ours on screen: the other mod is on top
            return;
        }
    }

    updateTop(); // the previous frame's last writer, before anything of this frame
    ImGui_ImplDX9_NewFrame();
    ImGui_ImplWin32_NewFrame();
    // Draw ImGui's cursor over the menu or the split's bar (the game hides the OS cursor), the game's elsewhere.
    // Only while we own the mouse: with both mods' menus open only one pointer is drawn.
    ImGui::GetIO().MouseDrawCursor = (menu || pinned || g_splitBar || g_photoPanel) && ImGui::GetIO().WantCaptureMouse && !foreignOwnsMouse(g_hwnd);
    ImGui::NewFrame();
    if (statusLine) drawStatusLine(device);
    if (clips::toastActive()) clips::drawToast(); // never in a clip: the clip's picture was taken before
    if (toolsWanted) misc::drawOverlay(tools); // before the menu: it stays on top
    if (menu || pinned) {
        menu::Host host;
        fillHost(host, device, capturing);
        if (menu && host.theme.kind == menu::Theme::Stadium) host.theme.blur = menuBackdrop(device);
        menu::draw(host);
    }
    if (*photoHint) {
        // Photo mode line, top left. Drawn at Present: never in the photos.
        ImGui::SetNextWindowPos(ImVec2(16.0f * menu::scale(), 16.0f * menu::scale()));
        ImGui::SetNextWindowBgAlpha(0.55f);
        ImGui::Begin("##photo", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                         ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings);
        ImGui::TextUnformatted(photoHint);
        ImGui::End();
    }
    // The compare split: which side is which, at the line near the bottom, the other side a list
    // to switch it without the menu. With photo mode's line on screen only (drawn at Present:
    // never in the photos).
    g_splitBar = photo::splitShown() && !photo::tiling() && *photoHint; // not over a hi-res photo's tiles
    if (g_splitBar) drawSplitBar();
    g_photoPanel = photo::panelShown();
    if (g_photoPanel) drawPhotoPanel();
    ImGui::EndFrame();
    // Does one of our windows want the mouse (hovered or held)? Then the other mod stays out of it.
    publishMouseOwner((menu || pinned || g_splitBar || g_photoPanel) && ImGui::GetIO().WantCaptureMouse);
    if (g_ext && g_ext->prepare) {
        // The VR mod owns the target: the same draw data to its headset layer and its desktop mirror.
        ImGui::Render();
        for (int pass = 0; pass < 2; pass++) {
            if (!g_ext->prepare(g_ext->user, pass)) continue;
            {
                CleanFixedFunction clean(device, toolsWanted && pass == 0);
                ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
            }
            if (pass == 0) g_ext->drew = true;
            if (g_ext->finish) g_ext->finish(g_ext->user, pass);
        }
        if (ImGui::GetDrawData()->TotalVtxCount > 0 && (menu || pinned || g_splitBar)) SetPropW(g_hwnd, kTopOverlay, selfHandle());
        else if (!menu && !pinned && !g_splitBar) removeTop();
    } else {
        // Onto the back buffer, whatever the game left bound at its Present: drawn into another target, our
        // windows would land in a texture nobody sees (Horizon Host binds the back buffer for its menu for that
        // reason). And into a scene that is still open (BeginScene refused) rather than not at all, where the
        // frame was lost before. Both suspects for my ESWC test of 2026-12-09 (the Misc page's panels flickered,
        // the minimap of the replay after a race was never seen); the log's frame counts tell which it was.
        ScreenTarget screen(device, toolsWanted);
        const bool began = SUCCEEDED(device->BeginScene());
        ImGui::Render();
        {
            CleanFixedFunction clean(device, toolsWanted); // given back to the game at the end of this block
            ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
        }
        // Drawn last: on top. Only windows that take the mouse count (the Misc page's windows and the
        // status line ignore it with the menu closed: the other mod keeps its place then).
        if (ImGui::GetDrawData()->TotalVtxCount > 0 && (menu || pinned || g_splitBar)) SetPropW(g_hwnd, kTopOverlay, selfHandle());
        else if (!menu && !pinned && !g_splitBar) removeTop();
        if (began) device->EndScene();
        if (toolsWanted) {
            misc::noteRender(!screen.ok ? misc::Render::NotDrawn
                             : !began   ? misc::Render::OpenScene
                             : screen.switched ? misc::Render::Retargeted
                                               : misc::Render::Drawn);
        }
        screen.note(began);
    }
    logStates();
}

} // namespace overlay
} // namespace tmshaders
