#include "photo.h"
#include "modules/modules.h"
#include "clips/race.h"
#include "config.h"
#include "engine.h"
#include "hook.h"
#include "horizon.h"
#include "image.h"
#include "log.h"
#include "photoauto.h"
#include "pipeline.h"
#include "settings.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <vector>

namespace tmshaders {
namespace photo {
namespace {

int g_manual = -1;          // F6: -1 follow the free camera, 0 off, 1 on
bool g_wasFreeCam = false;
AutoGate g_gate;            // auto photo mode only offline (photoauto.h)
bool g_wasOnline = false;

RaceKind gateKind(engine::RaceKind k) {
    switch (k) {
    case engine::RaceKind::None: return RaceKind::None;
    case engine::RaceKind::Solo: return RaceKind::Solo;
    case engine::RaceKind::Net: return RaceKind::Net;
    case engine::RaceKind::Other: return RaceKind::Other;
    default: return RaceKind::Unknown;
    }
}
bool g_panel = true;        // the compact panel (its key hides it)
bool g_active = false;
float g_focus[2] = {-1.0f, -1.0f};
float g_zoom = 1.0f;        // Shift+wheel, 1..8
float g_view[4] = {0.0f, 0.0f, 1.0f, 1.0f}; // the 3D view in fractions of the back buffer: x, y, width, height
bool g_viewPart = false;    // a part of the screen (the replay editor), not the whole
bool g_split = false;       // Shift+F6: the game's image on one side of a line
float g_splitAt = 0.5f;     // the line, 0..1 from the left
bool g_splitSwap = false;   // the game's image on the right
std::string g_splitPreset;  // the other side: "" the game's image, else this preset's look

enum class Job { None, Single, Tiles };
Job g_job = Job::None;
int g_tiles = 2;            // per side
int g_tile = 0;             // the tile being taken (row by row, top left first)
int g_settle = 0;           // frames rendered with this tile's projection
UINT g_width = 0, g_height = 0;   // the screen
UINT g_marginX = 0, g_marginY = 0; // cropped off every tile (screen effects need room)
UINT g_innerW = 0, g_innerH = 0;
std::vector<unsigned char> g_rgb;  // the whole photo
// TAA, GI and the bounce light build up over a few frames after the projection changed.
constexpr int kSettleFrames = 12;

SRWLOCK g_statusLock = SRWLOCK_INIT;
std::string g_status;
DWORD g_statusUntil = 0;   // tick count when it goes, 0 = until replaced
char g_statusCopy[256] = {};

void setStatus(const std::string& text, DWORD seconds) {
    AcquireSRWLockExclusive(&g_statusLock);
    g_status = text;
    g_statusUntil = seconds ? GetTickCount() + seconds * 1000 : 0;
    ReleaseSRWLockExclusive(&g_statusLock);
}

std::string hint() {
    char text[200];
    const Config& config = Config::get();
    const float factor = static_cast<float>(config.photoTiles) * 0.84f;
    snprintf(text, sizeof(text),
             "Photo mode   F12 photo   Shift+F12 %.1fx photo   middle click: focus   Ctrl+wheel: aperture   Shift+wheel: zoom   Shift+F6: compare   F6: off",
             factor);
    return text;
}

struct SaveJob {
    std::wstring path;
    std::vector<unsigned char> rgb;
    int width;
    int height;
    // The compare split's names (SplitPhotoLabels), "" = none.
    std::string left, right;
    float splitAt = 0.5f;
};

DWORD WINAPI saveThread(LPVOID param) {
    SaveJob* job = static_cast<SaveJob*>(param);
    // On this thread too: GDI draws the names in a few ms, a hi-res photo's in a few more.
    if (!job->left.empty() || !job->right.empty())
        image::drawSplitLabels(job->rgb.data(), job->width, job->height, 3, static_cast<size_t>(job->width) * 3, job->splitAt, job->left, job->right);
    const bool ok = image::writePng(job->path, job->rgb.data(), job->width, job->height);
    const size_t slash = job->path.find_last_of(L"\\/");
    const std::wstring file = slash == std::wstring::npos ? job->path : job->path.substr(slash + 1);
    TMVS_LOG("photo: %ls (%dx%d) %s", file.c_str(), job->width, job->height, ok ? "saved" : "failed");
    char text[200];
    snprintf(text, sizeof(text), ok ? "Saved %ls (%dx%d)" : "Could not save %ls", file.c_str(), job->width, job->height);
    setStatus(text, 4);
    delete job;
    return 0;
}

// The photo has the compare split (the line and the other side are in the frame): which side
// shows what, as the bar at the line names them on the screen (never in photos).
void splitLabels(SaveJob& job) {
    const Config& config = Config::get();
    if (!g_split || !g_active || !config.splitPhotoLabels) return;
    const std::string mine = !config.settings.enabled ? std::string("Shaders off") : (config.preset.empty() ? std::string("Your look") : config.preset);
    const std::string other = g_splitPreset.empty() ? std::string("Game") : g_splitPreset;
    job.splitAt = g_splitAt;
    job.left = g_splitSwap ? mine : other;
    job.right = g_splitSwap ? other : mine;
}

void save(std::vector<unsigned char>&& rgb, int width, int height) {
    SaveJob* job = new SaveJob{L"", std::move(rgb), width, height};
    splitLabels(*job);
    const std::wstring stem = Config::get().mapFileNames ? clips::captureStemNow() : std::wstring();
    if (!stem.empty()) {
        // Two photos in the same second: the first file may not be written yet, so its name is kept back too.
        static std::set<std::wstring> reserved;
        job->path = clips::uniqueFilePath(log::dataDir(), stem, L".png", [](const std::wstring& p) {
            return reserved.count(p) > 0 || GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
        });
        reserved.insert(job->path);
    } else {
        wchar_t name[64];
        for (int n = 0;; n++) {
            swprintf(name, 64, L"\\photo_%03d.png", n);
            if (GetFileAttributesW((log::dataDir() + name).c_str()) == INVALID_FILE_ATTRIBUTES) break;
        }
        job->path = log::dataDir() + name;
    }
    setStatus("Saving photo...", 0);
    // PNG of a large photo takes seconds: not on the game's thread.
    HANDLE thread = CreateThread(nullptr, 0, saveThread, job, 0, nullptr);
    if (thread) CloseHandle(thread);
    else saveThread(job);
}

// Where Horizon's widgets chosen for photos ("Show in photos", host 0.4.3) go: the picture's rect in the frame. A hi-res
// photo's tile shows a part of the whole picture (part): its corner lies outside the frame, the picture is the whole photo.
struct WidgetRect {
    int x, y, w, h;
    bool part;
};

// Copies `rect` of the frame as RGB to dst (pitch in bytes). widgets: drawn into the copy before it is read (null: none).
bool readFrame(IDirect3DDevice9* device, IDirect3DSurface9* frame, const RECT& rect, unsigned char* dst, size_t pitch,
               const WidgetRect* widgets = nullptr) {
    D3DSURFACE_DESC desc{};
    frame->GetDesc(&desc);
    IDirect3DSurface9* copy = nullptr;
    IDirect3DSurface9* readback = nullptr;
    bool ok = SUCCEEDED(device->CreateRenderTarget(desc.Width, desc.Height, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &copy, nullptr)) &&
              SUCCEEDED(device->CreateOffscreenPlainSurface(desc.Width, desc.Height, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &readback, nullptr)) &&
              SUCCEEDED(device->StretchRect(frame, nullptr, copy, nullptr, D3DTEXF_POINT));
    if (ok && widgets) {
        hook::InternalScope internal; // the host's device calls are not the game's
        if (widgets->part) horizon::drawWidgetsPart(device, copy, widgets->x, widgets->y, widgets->w, widgets->h, horizon::kPhoto, -1);
        else horizon::drawWidgets(device, copy, widgets->x, widgets->y, widgets->w, widgets->h, horizon::kPhoto, -1);
    }
    ok = ok && SUCCEEDED(device->GetRenderTargetData(copy, readback));
    if (ok) {
        D3DLOCKED_RECT locked{};
        ok = SUCCEEDED(readback->LockRect(&locked, &rect, D3DLOCK_READONLY));
        if (ok) {
            const LONG w = rect.right - rect.left, h = rect.bottom - rect.top;
            for (LONG y = 0; y < h; y++) {
                const unsigned char* src = static_cast<const unsigned char*>(locked.pBits) + static_cast<size_t>(y) * locked.Pitch;
                unsigned char* out = dst + static_cast<size_t>(y) * pitch;
                for (LONG x = 0; x < w; x++) {
                    out[x * 3 + 0] = src[x * 4 + 2];
                    out[x * 3 + 1] = src[x * 4 + 1];
                    out[x * 3 + 2] = src[x * 4 + 0];
                }
            }
            readback->UnlockRect();
        }
    }
    if (copy) copy->Release();
    if (readback) readback->Release();
    return ok;
}

void cancel(const char* why) {
    if (g_job == Job::None) return;
    TMVS_LOG("photo: cancelled (%s)", why);
    g_job = Job::None;
    g_rgb.clear();
    g_rgb.shrink_to_fit();
    engine::setProjectionTile(1.0f, 1.0f, 0.0f, 0.0f);
    setStatus(std::string("Photo cancelled: ") + why, 4);
}

} // namespace

bool active() {
    return g_active;
}

bool panelShown() {
    return g_active && g_panel && g_job == Job::None;
}

void togglePanel() {
    g_panel = !g_panel;
    if (g_active) setStatus(g_panel ? "Photo panel on" : "Photo panel off", 2);
}

float& zoom() {
    return g_zoom;
}

void clearFocus() {
    g_focus[0] = g_focus[1] = -1.0f;
}

float fNumber(float dof) {
    return 1.4f * powf(16.0f / 1.4f, 1.0f - (dof < 0.0f ? 0.0f : (dof > 1.0f ? 1.0f : dof)));
}

void toggle() {
    g_manual = g_active ? 0 : 1;
}

void setView(bool part, const RECT& area, UINT bufferWidth, UINT bufferHeight) {
    float v[4] = {0.0f, 0.0f, 1.0f, 1.0f};
    if (part && bufferWidth > 0 && bufferHeight > 0) {
        v[0] = static_cast<float>(area.left) / bufferWidth;
        v[1] = static_cast<float>(area.top) / bufferHeight;
        v[2] = static_cast<float>(area.right - area.left) / bufferWidth;
        v[3] = static_cast<float>(area.bottom - area.top) / bufferHeight;
    } else {
        part = false;
    }
    bool changed = part != g_viewPart;
    for (int i = 0; i < 4; i++) changed = changed || fabsf(v[i] - g_view[i]) > 0.0005f;
    if (!changed) return;
    memcpy(g_view, v, sizeof(g_view));
    g_viewPart = part;
    g_focus[0] = g_focus[1] = -1.0f; // a click in the old view means nothing in the new
    static int s_lines = 0;
    if (part && s_lines < 20) {
        s_lines++;
        TMVS_LOG("photo: 3D view is %ld,%ld,%ld,%ld of %u,%u (replay editor)", area.left, area.top, area.right - area.left, area.bottom - area.top,
                 bufferWidth, bufferHeight);
    }
}

bool viewArea(UINT bufferWidth, UINT bufferHeight, RECT& out) {
    if (!g_viewPart || !bufferWidth || !bufferHeight) return false;
    out.left = static_cast<LONG>(lroundf(g_view[0] * bufferWidth));
    out.top = static_cast<LONG>(lroundf(g_view[1] * bufferHeight));
    out.right = static_cast<LONG>(lroundf((g_view[0] + g_view[2]) * bufferWidth));
    out.bottom = static_cast<LONG>(lroundf((g_view[1] + g_view[3]) * bufferHeight));
    return out.right > out.left && out.bottom > out.top && out.right <= static_cast<LONG>(bufferWidth) && out.bottom <= static_cast<LONG>(bufferHeight);
}

void beginFrame() {
    const bool freeCam = engine::freeCamActive();
    // Auto photo mode only offline: on a server the game switches to the free camera by itself (spectator,
    // the end of a round). The replay editor, a solo race, a replay watched: yes.
    const bool autoAllowed = g_gate.update(GetTickCount(), engine::mapOpen(), engine::replayEditorOpen(), gateKind(engine::raceKind()));
    if (g_gate.online() != g_wasOnline) {
        g_wasOnline = g_gate.online();
        TMVS_LOG("photo: %s (race %s): auto photo mode %s", g_wasOnline ? "online" : "offline", engine::raceClassName()[0] ? engine::raceClassName() : "none",
                 g_wasOnline ? "off, F6 still works" : "with the free camera");
    }
    if (freeCam != g_wasFreeCam) {
        g_wasFreeCam = freeCam;
        g_manual = -1; // entering or leaving cam 7 hands it back to the automatic
        TMVS_LOG("photo: free camera %s%s", freeCam ? "on" : "off", freeCam && !autoAllowed ? " (online or not known offline: photo mode stays off)" : "");
    }
    const Config& config = Config::get();
    // Also with the shaders off (F7): free camera, zoom and photos of the game's own image.
    // TMVS 2.0 as Horizon modules: photo mode belongs to the Capture module.
    const bool wanted = modules::on(modules::kCapture) && photo::wanted(g_manual, config.photoAuto, freeCam, autoAllowed);
    if (wanted != g_active) {
        g_active = wanted;
        TMVS_LOG("photo: mode %s", wanted ? "on" : "off");
        if (wanted) {
            setStatus(hint(), 6); // the keys, for a few seconds
        } else {
            cancel("photo mode off");
            g_focus[0] = g_focus[1] = -1.0f;
            g_zoom = 1.0f;
            setStatus("", 0);
        }
    }
    engine::hideOverlay(g_active && config.photoHideHud);
    engine::hideCars(g_active && config.photoHideCar);
    engine::hideEditor(g_active && config.photoHideEditor);
    engine::fullViewDistance(g_active);
    engine::setProjectionZoom(g_active ? g_zoom : 1.0f);

    // The screen size comes with the first frame after the request (no 0 / 0 before).
    if (g_job == Job::Tiles && g_width > 0 && g_height > 0) {
        const int n = g_tiles;
        const int i = g_tile % n, j = g_tile / n;
        const float sx = static_cast<float>(n) * g_innerW / g_width;
        const float sy = static_cast<float>(n) * g_innerH / g_height;
        const float cx = -1.0f + (2.0f * i + 1.0f) / n;
        const float cy = 1.0f - (2.0f * j + 1.0f) / n;
        engine::setProjectionTile(sx, sy, -sx * cx, -sy * cy);
    } else {
        engine::setProjectionTile(1.0f, 1.0f, 0.0f, 0.0f);
    }
}

// The pointer of a mouse message in the 3D view's own UV; false when it is outside the view (on the
// editor's panels: the game keeps those clicks and wheel turns). A wheel message has screen coordinates.
bool pointerInView(HWND hwnd, UINT msg, LPARAM lparam, float& u, float& v) {
    RECT client{};
    GetClientRect(hwnd, &client);
    if (client.right <= 0 || client.bottom <= 0) return false;
    POINT p = {static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam))};
    if (msg == WM_MOUSEWHEEL) ScreenToClient(hwnd, &p);
    u = (static_cast<float>(p.x) / client.right - g_view[0]) / g_view[2];
    v = (static_cast<float>(p.y) / client.bottom - g_view[1]) / g_view[3];
    return u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f;
}

bool handleMessage(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (!g_active || g_job != Job::None) return false;
    float viewU = 0.0f, viewV = 0.0f;
    if (g_viewPart && (msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP || msg == WM_MOUSEWHEEL) && !pointerInView(hwnd, msg, lparam, viewU, viewV)) return false;
    if (msg == WM_MBUTTONDOWN) {
        if (wparam & MK_SHIFT) {
            g_zoom = 1.0f;
            setStatus("Zoom off", 2);
            return true;
        }
        if (wparam & MK_CONTROL) {
            g_focus[0] = g_focus[1] = -1.0f;
            setStatus("Focus off", 2);
            return true;
        }
        // In the view's own UV (the whole screen's when the game draws all of it).
        if (!pointerInView(hwnd, msg, lparam, viewU, viewV) && g_viewPart) return false;
        RECT client{};
        GetClientRect(hwnd, &client);
        if (client.right <= 0 || client.bottom <= 0) return false;
        g_focus[0] = viewU;
        g_focus[1] = viewV;
        if (Config::get().photoDof <= 0.0f) {
            Config::get().photoDof = 0.5f;
            Config::get().markDirty();
        }
        setStatus("Focus set", 2);
        return true;
    }
    // Ctrl+Shift+wheel: the compare line, 2 % of the screen per step (before the Ctrl and Shift
    // wheels below, which would take it).
    if (msg == WM_MOUSEWHEEL && g_split && (GET_KEYSTATE_WPARAM(wparam) & MK_CONTROL) && (GET_KEYSTATE_WPARAM(wparam) & MK_SHIFT)) {
        const float steps = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam)) / WHEEL_DELTA;
        const float at = g_splitAt + steps * 0.02f;
        g_splitAt = at < 0.0f ? 0.0f : (at > 1.0f ? 1.0f : at);
        return true;
    }
    if (msg == WM_MOUSEWHEEL && (GET_KEYSTATE_WPARAM(wparam) & MK_CONTROL)) {
        Config& config = Config::get();
        const float steps = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam)) / WHEEL_DELTA;
        float v = config.photoDof + steps * 0.05f;
        config.photoDof = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
        config.markDirty();
        char text[64];
        snprintf(text, sizeof(text), "Aperture f/%.1f", fNumber(config.photoDof));
        setStatus(text, 2);
        return true;
    }
    // Zoom: 10 % per wheel step, up to 8x (a telephoto lens from the free camera).
    if (msg == WM_MOUSEWHEEL && (GET_KEYSTATE_WPARAM(wparam) & MK_SHIFT)) {
        const float steps = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam)) / WHEEL_DELTA;
        const float z = g_zoom * powf(1.1f, steps);
        g_zoom = z < 1.0f ? 1.0f : (z > 8.0f ? 8.0f : z);
        char text[64];
        snprintf(text, sizeof(text), "Zoom %.1fx", g_zoom);
        setStatus(text, 2);
        return true;
    }
    if (msg == WM_MBUTTONUP) return true;
    return false;
}

void request(bool hiRes) {
    if (!g_active || g_job != Job::None) return;
    if (hiRes) {
        const int n = Config::get().photoTiles;
        g_tiles = n < 2 ? 2 : (n > 4 ? 4 : n);
        g_tile = 0;
        g_settle = 0;
        g_width = 0; // known with the first frame
        g_job = Job::Tiles;
        TMVS_LOG("photo: hi-res, %dx%d tiles", g_tiles, g_tiles);
    } else {
        g_job = Job::Single;
    }
}

void adjust(Settings& s) {
    if (!g_active) return;
    // Stills: the most of every effect, and no smear of a moving camera.
    s.quality = 2;
    s.motionBlur = 0.0f;
    s.spray = 0.0f;
    const Config& config = Config::get();
    if (config.photoDof > 0.0f) {
        s.depthOfField = config.photoDof;
        s.focusDistance = 0.0f;
    } else {
        s.depthOfField = 0.0f;
    }
    if (g_job == Job::Tiles) {
        // Effects of the whole frame would repeat in every tile.
        s.vignette = 0.0f;
        s.filmGrain = 0.0f;
        s.chromaticAberration = 0.0f;
        s.lensFlare = 0.0f;
        s.godRays = 0.0f;
        s.taaJitter = false;
        // The blur is measured in pixels: the photo has more of them.
        s.bokehSize *= static_cast<float>(g_tiles) * (g_innerW ? static_cast<float>(g_innerW) / g_width : 0.84f);
    }
}

bool tiling() {
    return g_job == Job::Tiles;
}

void focusPoint(float out[2]) {
    // Tiles keep the focus measured before (it is frozen): the point is in screen space.
    out[0] = g_focus[0];
    out[1] = g_focus[1];
}

bool pending() {
    return g_active && g_job != Job::None;
}

void afterRender(IDirect3DDevice9* device, IDirect3DSurface9* frame) {
    if (g_job == Job::None || !frame) return;
    D3DSURFACE_DESC desc{};
    frame->GetDesc(&desc);
    if (g_job == Job::Single) {
        g_job = Job::None;
        std::vector<unsigned char> rgb(static_cast<size_t>(desc.Width) * desc.Height * 3);
        const RECT all{0, 0, static_cast<LONG>(desc.Width), static_cast<LONG>(desc.Height)};
        const WidgetRect whole{0, 0, static_cast<int>(desc.Width), static_cast<int>(desc.Height), false};
        if (readFrame(device, frame, all, rgb.data(), static_cast<size_t>(desc.Width) * 3, &whole)) save(std::move(rgb), desc.Width, desc.Height);
        else setStatus("Could not read the frame", 4);
        return;
    }
    // Tiles.
    if (g_width == 0) {
        g_width = desc.Width;
        g_height = desc.Height;
        g_marginX = static_cast<UINT>(desc.Width * 0.08f);
        g_marginY = static_cast<UINT>(desc.Height * 0.08f);
        g_innerW = desc.Width - 2 * g_marginX;
        g_innerH = desc.Height - 2 * g_marginY;
        const size_t bytes = static_cast<size_t>(g_innerW) * g_tiles * g_innerH * g_tiles * 3;
        try {
            g_rgb.assign(bytes, 0);
        } catch (...) {
            cancel("not enough memory");
            return;
        }
        g_settle = 0;
        return; // the tile projection starts with the next frame
    }
    if (desc.Width != g_width || desc.Height != g_height) {
        cancel("the window changed size");
        return;
    }
    if (++g_settle < kSettleFrames) return;
    const int n = g_tiles;
    const int i = g_tile % n, j = g_tile / n;
    const size_t pitch = static_cast<size_t>(g_innerW) * n * 3;
    unsigned char* dst = g_rgb.data() + static_cast<size_t>(j) * g_innerH * pitch + static_cast<size_t>(i) * g_innerW * 3;
    const RECT inner{static_cast<LONG>(g_marginX), static_cast<LONG>(g_marginY), static_cast<LONG>(g_marginX + g_innerW),
                     static_cast<LONG>(g_marginY + g_innerH)};
    // the widgets laid out on the whole photo (n tiles' inner parts a side), this tile's part of it: the photo's corner
    // sits up and left of the tile's inner part by the tiles before it
    const WidgetRect part{static_cast<int>(g_marginX) - i * static_cast<int>(g_innerW), static_cast<int>(g_marginY) - j * static_cast<int>(g_innerH),
                          static_cast<int>(g_innerW) * n, static_cast<int>(g_innerH) * n, true};
    if (!readFrame(device, frame, inner, dst, pitch, &part)) {
        cancel("could not read the frame");
        return;
    }
    g_settle = 0;
    char text[64];
    snprintf(text, sizeof(text), "Hi-res photo: tile %d of %d (keep still)", g_tile + 1, n * n);
    setStatus(text, 0);
    if (++g_tile < n * n) return;
    g_job = Job::None;
    engine::setProjectionTile(1.0f, 1.0f, 0.0f, 0.0f);
    save(std::move(g_rgb), static_cast<int>(g_innerW) * n, static_cast<int>(g_innerH) * n);
    g_rgb.clear();
}

void toggleSplit() {
    g_split = !g_split;
    if (g_split && !g_active) g_manual = 1; // comparing is a photo mode thing: it comes on too
    TMVS_LOG("photo: compare split %s", g_split ? "on" : "off");
    const std::string other = g_splitPreset.empty() ? std::string("the game's image") : g_splitPreset;
    setStatus(g_split ? "Compare: " + other + " | your look   Ctrl+Shift+wheel: move the line" : std::string("Compare off"), 3);
}

bool splitShown() {
    return g_split && g_active;
}

bool& splitOn() {
    return g_split;
}

float& splitPosition() {
    return g_splitAt;
}

bool& splitSwapped() {
    return g_splitSwap;
}

std::string& splitPreset() {
    return g_splitPreset;
}

void applySplit(IDirect3DDevice9* device, IDirect3DSurface9* original, IDirect3DSurface9* shaded) {
    if (!splitShown() || !original || !shaded) return;
    D3DSURFACE_DESC out{}, in{};
    shaded->GetDesc(&out);
    original->GetDesc(&in);
    if (out.Width != in.Width || out.Height != in.Height) return;
    const LONG w = static_cast<LONG>(out.Width), h = static_cast<LONG>(out.Height);
    const float at = g_splitAt < 0.0f ? 0.0f : (g_splitAt > 1.0f ? 1.0f : g_splitAt);
    LONG x = static_cast<LONG>(lroundf(at * static_cast<float>(w)));
    LONG photoHeight = h;
    // A hi-res photo's tile: the line where it falls in the whole photo (the tiles' inner parts
    // put together show the screen's view), so it runs straight through the stitched photo and
    // not through every tile. Not before the first tile's projection (that frame isn't kept).
    if (g_job == Job::Tiles && g_width == out.Width && g_height == out.Height && g_innerW > 0) {
        const LONG n = g_tiles, i = g_tile % g_tiles;
        x = static_cast<LONG>(g_marginX) + static_cast<LONG>(lroundf(at * static_cast<float>(g_innerW * n))) - i * static_cast<LONG>(g_innerW);
        photoHeight = static_cast<LONG>(g_innerH) * n;
    }
    const LONG cut = x < 0 ? 0 : (x > w ? w : x);
    const RECT game = g_splitSwap ? RECT{cut, 0, w, h} : RECT{0, 0, cut, h};
    if (game.right > game.left) device->StretchRect(original, &game, shaded, &game, D3DTEXF_NONE);
    // The line: light with dark edges, so it shows on sky and snow as on asphalt. 2 px at 1080p
    // (of the photo: a hi-res one gets it as wide, relative to its size).
    const LONG t = photoHeight >= 1080 ? photoHeight / 540 : 1;
    const auto fill = [&](LONG left, LONG right, D3DCOLOR colour) {
        const RECT r{left < 0 ? 0 : left, 0, right > w ? w : right, h};
        if (r.right > r.left) device->ColorFill(shaded, &r, colour);
    };
    fill(x - 2 * t, x + 2 * t, D3DCOLOR_XRGB(16, 16, 16));
    fill(x - t, x + t, D3DCOLOR_XRGB(235, 235, 235));
}

std::string splitLightNote() {
    const Config& config = Config::get();
    const Settings& mine = config.settings;
    if (!mine.enabled) return std::string();
    // Stadium's cloud sprites are drawn once for both sides (engine::hideGameClouds).
    const bool cloudsHidden = !engine::legacy() && engine::stadium() && Pipeline::replacesGameClouds(mine);
    if (g_splitPreset.empty()) return cloudsHidden ? "The game's clouds are hidden for your look: its own image can't show them" : std::string();
    // Asked every frame by the bar at the bottom: your own presets are files, read again only
    // when another one is picked or after a second.
    static std::string s_name;
    static DWORD s_read = 0;
    static Settings s_other;
    static bool s_known = false;
    if (s_name != g_splitPreset || GetTickCount() - s_read > 1000) {
        s_name = g_splitPreset;
        s_read = GetTickCount();
        s_other = mine;
        s_known = config.presetSettings(g_splitPreset, s_other);
    }
    if (!s_known) return std::string();
    const Settings& other = s_other;
    // As the plugin decides them: real night and the moon at map load (or on a switch), the
    // game's sky and its sun's halo every frame (onFrameBegin), all from your look.
    const float dayTime = engine::mapDayTime();
    const bool ownNight = dayTime >= 0.0f && moodOfDayTime(dayTime) == Mood::Night;
    const bool otherNightSky = Pipeline::skyReplacesSun(other);
    if (engine::mapLitAtNight() && !otherNightSky && !ownNight)
        return "Lit at midnight for your look: " + g_splitPreset + "'s sun can't show here";
    if (engine::moonReplaced() && !Pipeline::blackHoleLights(other))
        return "The game's moon is changed for your look: " + g_splitPreset + " can't show it";
    if (Pipeline::skyReplacesSun(mine) && !otherNightSky)
        return "The game's sky and sun are hidden for your look: " + g_splitPreset + " can't show them";
    if (!Pipeline::skyReplacesSun(mine) && otherNightSky && mine.gameNight && !ownNight)
        return "Lit by the game's sun for your look: " + g_splitPreset + "'s real night can't show here";
    if (cloudsHidden && other.skyMode < 1 && other.volumetricClouds <= 0.0f)
        return "The game's clouds are hidden for your look: " + g_splitPreset + " can't show them";
    return std::string();
}

void notify(const char* text, DWORD seconds) {
    setStatus(text, seconds);
}

const char* status() {
    AcquireSRWLockExclusive(&g_statusLock);
    if (g_statusUntil && GetTickCount() > g_statusUntil) {
        g_status.clear();
        g_statusUntil = 0;
    }
    if (g_active) {
        // The camera's settings stay on screen like on a camera's display (drawn at Present:
        // never in the photos), messages below them.
        const float dof = Config::get().photoDof;
        char aperture[32] = "Depth of field off";
        if (dof > 0.0f) snprintf(aperture, sizeof(aperture), "f/%.1f", fNumber(dof));
        char line[160];
        snprintf(line, sizeof(line), "%s   Zoom %.1fx   Focus %s%s%s", aperture, g_zoom, g_focus[0] >= 0.0f ? "point" : "auto",
                 g_split ? "   Compare" : "", g_split && !g_splitPreset.empty() ? (" with " + g_splitPreset).c_str() : "");
        std::string text = line;
        if (!g_status.empty()) text += "\n" + g_status;
        strncpy_s(g_statusCopy, text.c_str(), _TRUNCATE);
        ReleaseSRWLockExclusive(&g_statusLock);
        return g_statusCopy;
    }
    strncpy_s(g_statusCopy, g_status.c_str(), _TRUNCATE);
    ReleaseSRWLockExclusive(&g_statusLock);
    return g_statusCopy;
}

} // namespace photo
} // namespace tmshaders
