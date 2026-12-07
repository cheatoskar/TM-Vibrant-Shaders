// D3D11/DXGI vtable hooks and the frame logic: which draw is the engine's tone map, where its post
// effects end and its interface begins, and the scene's depth buffer.
//
// The engine's pixel shaders are known by their DXBC checksum (shaderdb), so a frame reads like:
//   scene draws (G-buffer, lights, particles; the main depth buffer bound)
//   -> tone map (HDR -> 8-bit) -> post effects (FXAA, colour grading, bloom ...)
//   -> the first other draw on that image: the interface starts here, the mod's pass goes in front.
// When the interface start can't be found, the pass runs at Present (interface graded too).
#include "hooks.h"
#include "autoquality11.h"
#include "capture.h"
#include "engine_lights.h"
#include "engine_tweaks.h"
#include "engine_frame.h"
#include "log.h"
#include "overlay.h"
#include "renderer.h"
#include "options.h"
#include "config.h"
#include "thumbnails11.h"
#include "photo11.h"
#include "maplook.h"
#include "game.h"
#include "gamecamera.h"
#include "splits11.h"
#include "shaderdb.h"
#include "softshadow.h"
#include "water11.h"
#include "watercalm11.h"
#include <windows.h>
#include <atomic>
#include <dxgi1_2.h>
#include <d3d11_4.h>
#include <mutex>
#include <shared_mutex>
#include <algorithm>
#include <unordered_map>

namespace tmvs_mp {
namespace hooks {
namespace {

// vtable slots (d3d11.h / dxgi.h, checked against the 10.0.26100 SDK headers)
enum DeviceSlot { kCreatePixelShader = 15, kCreateDeferredContext = 27 };
enum ContextSlot {
    kPSSetShader = 9,
    kDrawIndexed = 12,
    kDraw = 13,
    kMap = 14,
    kUnmap = 15,
    kDrawIndexedInstanced = 20,
    kDrawInstanced = 21,
    kOMSetRenderTargets = 33,
    kOMSetRenderTargetsAndUAVs = 34,
    kUpdateSubresource = 48,
    kExecuteCommandList = 58
};
enum SwapSlot { kPresent = 8, kResizeBuffers = 13, kPresent1 = 22 };
enum FactorySlot { kCreateSwapChain = 10, kCreateSwapChainForHwnd = 15 };
// ID3D10Multithread / ID3D11Multithread: IUnknown, Enter, Leave, SetMultithreadProtected.
enum MultithreadSlot { kSetMultithreadProtected = 5 };

thread_local int t_inside = 0;

// One hooked vtable slot. Objects of different classes (a debug-layer device, another runtime's
// swap chain) have their own vtables, so the original is kept per vtable.
//
// The D3D11 runtime keeps a device's and a context's vtable inside the object and rewrites all of
// it when the game calls ID3D10Multithread::SetMultithreadProtected (the entries become locking
// wrappers). ManiaPlanet does that after creating the device, which silently removed every hook.
// install() is therefore repeated at every Present (refresh()): a slot that no longer holds the
// detour takes the runtime's new function as its original and gets the detour again.
struct Hook {
    void** vtables[4] = {};
    void* originals[4] = {};
    int count = 0;

    // True when the slot had to be (re)patched.
    bool install(void* object, int slot, void* detour) {
        void** vtable = *reinterpret_cast<void***>(object);
        int index = -1;
        for (int i = 0; i < count; i++)
            if (vtables[i] == vtable) index = i;
        if (vtable[slot] == detour) return false;
        if (index < 0) {
            if (count == 4) return false;
            index = count;
        }
        DWORD old = 0;
        if (!VirtualProtect(&vtable[slot], sizeof(void*), PAGE_EXECUTE_READWRITE, &old)) return false;
        originals[index] = vtable[slot];
        vtable[slot] = detour;
        VirtualProtect(&vtable[slot], sizeof(void*), old, &old);
        if (index == count) vtables[count++] = vtable;
        return true;
    }

    template <typename F> F get(const void* object) const {
        void** vtable = *reinterpret_cast<void** const*>(object);
        for (int i = 1; i < count; i++)
            if (vtables[i] == vtable) return reinterpret_cast<F>(originals[i]);
        return reinterpret_cast<F>(originals[0]);
    }
};

void repairDraws(ID3D11DeviceContext* ctx);

using CreatePixelShaderFn = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*, const void*, SIZE_T, ID3D11ClassLinkage*,
                                                         ID3D11PixelShader**);
using CreateDeferredContextFn = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*, UINT, ID3D11DeviceContext**);
using PSSetShaderFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11PixelShader*, ID3D11ClassInstance* const*, UINT);
using DrawIndexedFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT, INT);
using DrawFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT);
using DrawIndexedInstancedFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT, UINT, INT, UINT);
using DrawInstancedFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT, UINT, UINT);
using OMSetRenderTargetsFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, ID3D11RenderTargetView* const*,
                                                      ID3D11DepthStencilView*);
using OMSetRenderTargetsAndUAVsFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, ID3D11RenderTargetView* const*,
                                                             ID3D11DepthStencilView*, UINT, UINT,
                                                             ID3D11UnorderedAccessView* const*, const UINT*);
using ExecuteCommandListFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11CommandList*, BOOL);
using MapFn = HRESULT(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Resource*, UINT, D3D11_MAP, UINT,
                                          D3D11_MAPPED_SUBRESOURCE*);
using UnmapFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Resource*, UINT);
using UpdateSubresourceFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Resource*, UINT, const D3D11_BOX*, const void*,
                                                     UINT, UINT);
using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Present1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
using ResizeBuffersFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using CreateSwapChainFn = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);
using CreateSwapChainForHwndFn = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*,
                                                             const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*,
                                                             IDXGISwapChain1**);

Hook g_createPixelShader;
Hook g_createDeferredContext;
Hook g_psSetShader;
Hook g_drawIndexed;
Hook g_draw;
Hook g_drawIndexedInstanced;
Hook g_drawInstanced;
Hook g_omSetRenderTargets;
Hook g_omSetRenderTargetsAndUAVs;
Hook g_executeCommandList;
Hook g_map;
Hook g_unmap;
Hook g_updateSubresource;
Hook g_present;
Hook g_present1;
Hook g_resizeBuffers;
Hook g_createSwapChain;
Hook g_createSwapChainForHwnd;
Hook g_setMultithreadProtected;

// Pixel shader -> what it is. Written by the game's loading threads, read on the render thread.
std::shared_mutex g_shaderLock;
std::unordered_map<ID3D11PixelShader*, ShaderInfo> g_shaders;
int g_unknownLogged = 0;

Stats g_stats;

// The device whose swap chain presents; its immediate context is the one we follow.
ID3D11Device* g_device = nullptr;
ID3D11DeviceContext* g_ctx = nullptr;
IDXGISwapChain* g_swapChain = nullptr;
Renderer g_renderer;
bool g_rendererReady = false;
ID3D11RenderTargetView* g_backBufferRtv = nullptr;
ID3D11Resource* g_backBuffer = nullptr; // identity only

enum class Phase { Scene, Post, Done };

// Render-thread state of the current frame.
struct Frame {
    ShaderInfo ps;
    ID3D11RenderTargetView* rtv = nullptr; // render target 0 as bound (not owned)
    ID3D11Resource* rt = nullptr;          // its resource (identity only)
    UINT rtW = 0, rtH = 0;
    ID3D11Resource* ds = nullptr;          // bound depth buffer (identity only)
    UINT dsW = 0, dsH = 0;
    Phase phase = Phase::Scene;
    ID3D11Resource* postImage = nullptr;   // where the tone map / post effects wrote last
    ID3D11RenderTargetView* postRtv = nullptr; // the view they wrote it through (not owned)
    bool toneMapped = false;               // the mod's HDR stage replaced the engine's tone map
    bool sideB = false;                    // and the compare split's preset drew its side in it
    bool toneMapSeen = false;
    bool injected = false;
    unsigned texturesTaken = 0;            // the engine textures taken this frame (bit 1 << kTex*)
    Placed placed = Placed::None;
    const char* hudShader = nullptr;
    uint32_t draws = 0;
    uint32_t commandLists = 0;
    lights::Draw light;                    // EngineLightDraws: the current draw's redraws (engine_lights.cpp)
};
Frame g_frame;
// The look of the frame being drawn: your settings, or the preset the menu points at (prepareLook).
tmshaders::Settings g_lookSettings;
Look g_look;
// Photo mode's compare split with a preset on the other side (TMNF's renderSideB): that look
// from a Renderer of its own, on the same engine inputs. Its TAA, exposure, bounce light, focus
// and sky history stay its own: one renderer's history shared by two looks would blend each
// into the other. Each draws only its side of the line. Only while shown (it doubles the
// effects' cost and memory); with no preset chosen nothing of it runs.
Renderer g_rendererB;
bool g_rendererBReady = false;
bool g_rendererBFailed = false;  // not retried every frame (another preset tries again)
std::string g_sideBPreset;       // the preset g_rendererB's history belongs to
tmshaders::Settings g_lookSettingsB;
Look g_lookB;
bool g_sideBWanted = false;      // this frame's split shows a preset (prepareLook)
AutoQuality g_autoQuality;
unsigned g_frameCounter = 0;
tmshaders::Mood g_seenMood = tmshaders::Mood::Unknown;
int g_moodFrames = 0;
void prepareLook();

// Seconds since the mod started (animated effects).
double nowSeconds() {
    static LARGE_INTEGER frequency = {}, start = {};
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!frequency.QuadPart) {
        QueryPerformanceFrequency(&frequency);
        start = now;
    }
    return static_cast<double>(now.QuadPart - start.QuadPart) / static_cast<double>(frequency.QuadPart);
}

// ManiaPlanet's video export (replay editor, Shoot video: WebM, VP8, its own encoder), seen from the
// D3D11 side only, nothing in the game's memory. To encode a frame the game must bring it to the
// CPU, and in D3D11 the only way is Map(READ) of a staging texture on the immediate context. A
// staging texture of picture size read back frame after frame is taken for the export (a
// screenshot or the mod's own F12 reads one; the mod's other read-back is a buffer).
// While it runs, with VideoExportBest on (TMNF's): the effects on the video's clock, one step of
// 1/VideoFps (maniaplanet.ini) per video frame, spread evenly over the renders between two
// read-backs (the game may render several per frame for its HQ options); full quality (auto
// quality neither cuts nor measures) and the cinematic effects as in a replay. On the real clock
// a frame that took half a second to render and encode moved the rain, the exposure, the focus
// and the trail by half a second. After the export the clock goes on from where the video ended.
// Unconfirmed in the game: the log says what was seen (size and format of the read-back, renders
// per read-back and per Present).
struct VideoWatch {
    std::atomic<unsigned> readbacks{0}; // picture-sized read-backs since the last tone map
    std::atomic<unsigned> lastW{0}, lastH{0}, lastFormat{0};
    unsigned sinceReadback = 1000;      // tone maps since the last read-back
    unsigned gap = 1;                   // tone maps between the last two read-backs
    int streak = 0;                     // read-backs in a row with at most kMaxGap tone maps between
    bool active = false;
    double clock = 0.0;                 // the effects' clock while active (s)
    double offset = 0.0;                // added to the real clock after an export
    unsigned frames = 0;                // tone maps of this export
    unsigned videoFrames = 0;           // read-backs of this export
    unsigned perPresent = 0, mostPerPresent = 0; // tone maps between two Presents (most during it)
    double startedAt = 0.0;
    // Recorders (OBS's memory capture and the like) read the frame back every frame too, also in a
    // race; TM2 has no replay signal to rule that out. An export renders far slower than real time
    // (encoding, the HQ samples) or doesn't present at all, a recorder doesn't slow the game much:
    // the Present rate over a second of read-backs against the second before them decides.
    enum class Verdict { Unknown, Export, Recorder };
    Verdict verdict = Verdict::Unknown;
    bool winReading = false;            // the current one-second window has read-backs
    double winStart = -1.0;
    unsigned winPresents = 0;
    double baseFps = 0.0;               // Presents a second without read-backs (0: not measured yet)
    static constexpr unsigned kMaxGap = 16;
};
VideoWatch g_video;

// The effects' clock (animated effects, history blends): the real one, or the video's.
double effectTime() {
    return g_video.active ? g_video.clock : nowSeconds() + g_video.offset;
}

bool videoExporting() {
    return g_video.active;
}

// At Map on the immediate context (any thread: the game may encode on another one).
void noteReadback(ID3D11Resource* res, D3D11_MAP type) {
    if (type != D3D11_MAP_READ && type != D3D11_MAP_READ_WRITE) return;
    D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
    res->GetType(&dim);
    if (dim != D3D11_RESOURCE_DIMENSION_TEXTURE2D) return;
    D3D11_TEXTURE2D_DESC d;
    static_cast<ID3D11Texture2D*>(res)->GetDesc(&d);
    // A small video (480p) packed four pixels a texel is still 160 x 360; the engine's own small
    // read-backs (picking in the editor) are a few texels.
    if (d.Usage != D3D11_USAGE_STAGING || d.Width < 128 || d.Height < 96 || d.Width * d.Height < 160u * 120u) return;
    g_video.lastW.store(d.Width, std::memory_order_relaxed);
    g_video.lastH.store(d.Height, std::memory_order_relaxed);
    g_video.lastFormat.store(d.Format, std::memory_order_relaxed);
    g_video.readbacks.fetch_add(1, std::memory_order_relaxed);
}

void videoStop(const char* why) {
    VideoWatch& v = g_video;
    if (!v.active) return;
    v.active = false;
    v.offset = v.clock - nowSeconds();
    TMVS_LOG("video: export %s after %u video frames (%u renders, at most %u per Present) in %.1f s; the clock goes on from %.2f s", why,
             v.videoFrames, v.frames, v.mostPerPresent, nowSeconds() - v.startedAt, v.clock);
}

// The Present rate in one-second windows, with and without read-backs (VideoWatch::Verdict).
// Called at every render and every Present: an export that doesn't present still gets a verdict.
void videoPacing() {
    VideoWatch& v = g_video;
    const double now = nowSeconds();
    const bool reading = v.streak > 0 && v.sinceReadback <= VideoWatch::kMaxGap;
    if (reading != v.winReading || v.winStart < 0.0) {
        if (!reading) v.verdict = VideoWatch::Verdict::Unknown;
        v.winReading = reading;
        v.winStart = now;
        v.winPresents = 0;
        return;
    }
    const double elapsed = now - v.winStart;
    if (elapsed < 1.0) return;
    const double fps = v.winPresents / elapsed;
    if (!reading) {
        if (elapsed < 2.0) v.baseFps = fps; // longer: a loading screen or a pause, not a rate
    } else if (v.verdict != VideoWatch::Verdict::Recorder) {
        // Without a rate from before (read-backs since the start), 30 Presents a second is real time.
        const bool realTime = v.baseFps > 0.0 ? fps >= 0.7 * v.baseFps : fps >= 30.0;
        if (realTime) {
            TMVS_LOG("video: frames read back every frame at %.0f Presents/s (%.0f before): a recorder, not the game's export; "
                     "the effects stay on the real clock", fps, v.baseFps);
            videoStop("taken for a recorder");
        }
        v.verdict = realTime ? VideoWatch::Verdict::Recorder : VideoWatch::Verdict::Export;
    }
    v.winStart = now;
    v.winPresents = 0;
}

// At each of the effects' tone maps (one per render), before the effects run.
void videoTick(UINT w, UINT h) {
    VideoWatch& v = g_video;
    v.perPresent++;
    const unsigned seen = v.readbacks.exchange(0, std::memory_order_relaxed);
    const bool wanted = tmshaders::Config::get().settings.videoExportBest;
    if (seen) {
        v.streak = v.sinceReadback <= VideoWatch::kMaxGap ? v.streak + 1 : 1;
        if (v.sinceReadback <= VideoWatch::kMaxGap) v.gap = std::max(1u, v.sinceReadback);
        v.sinceReadback = 0;
    }
    v.sinceReadback++;
    videoPacing();
    // Only once a second of read-backs ran clearly slower than real time (the first second of an
    // export stays on the real clock).
    if (!v.active && wanted && v.streak >= 3 && v.sinceReadback <= VideoWatch::kMaxGap && v.verdict == VideoWatch::Verdict::Export) {
        v.active = true;
        v.clock = nowSeconds() + v.offset;
        v.frames = v.videoFrames = 0;
        v.mostPerPresent = 0;
        v.startedAt = nowSeconds();
        TMVS_LOG("video: export seen (a %ux%u staging texture, format %u, read back after every %u render(s); renders %ux%u): "
                 "effects on a %.0f fps clock at full quality",
                 v.lastW.load(), v.lastH.load(), v.lastFormat.load(), v.gap, w, h, options::current().videoFps);
    } else if (v.active && (!wanted || v.sinceReadback > 2 * v.gap + 8)) {
        v.streak = 0;
        videoStop("over");
    }
    if (!v.active) return;
    if (seen) v.videoFrames++;
    v.frames++;
    const double fps = std::clamp(static_cast<double>(options::current().videoFps), 10.0, 240.0);
    v.clock += 1.0 / (fps * v.gap);
}

// At Present: how many renders it showed (the export may render several frames per Present).
void videoPresent() {
    VideoWatch& v = g_video;
    if (v.active) v.mostPerPresent = std::max(v.mostPerPresent, v.perPresent);
    v.perPresent = 0;
    v.winPresents++;
    videoPacing();
}

// The engine's textures of this frame (owned references, kept until replaced) and its camera.
ID3D11Resource* g_tex[kTexCount] = {};
Camera g_camera;
bool g_cameraThisFrame = false;
// The runtime rewrites the draw slots now and then in the middle of a frame (log: "patched again");
// until they are patched again the scene's draws go past the mod. A frame that missed the
// lighting pass would lose its camera and with it every scene effect: one bright, undarkened
// frame. The last camera and shadow pass are good for a few frames.
int g_cameraMissed = 100;
bool g_shadowSeen = false;
int g_shadowMissed = 100;

bool cameraUsable() {
    return g_cameraThisFrame || (g_camera.valid && g_cameraMissed < 4);
}

void setTexture(int index, ID3D11Resource* res) {
    if (res == g_tex[index]) return;
    if (g_tex[index]) g_tex[index]->Release();
    g_tex[index] = res;
    if (res) res->AddRef();
}

void setSceneDepth(ID3D11Resource* depth) {
    setTexture(kTexDepth, depth);
}

void releaseTextures() {
    for (int i = 0; i < kTexCount; i++) setTexture(i, nullptr);
}

// The engine's sun shadow pass of this frame (volumetric light).
EngineShadow g_shadow;
// The mod's soft shadow shader is bound for the engine's shadow draw (softshadow::end after it).
bool g_softShadowBound = false;
// The engine's water fog draw goes into the mod's buffer (water::endFog after it).
bool g_waterFogBound = false;
// The water surface's normal map reads softer mips for this draw (watercalm::end after it).
bool g_waterCalmSet = false;

void releaseShadow() {
    if (g_shadow.constants) g_shadow.constants->Release();
    if (g_shadow.sampler) g_shadow.sampler->Release();
    g_shadow = EngineShadow{};
}

// The raster scale (SceneP RasterPos_SxyTwz) from a SceneP upload we copied (below).
bool scenePRaster(ID3D11Buffer* buffer, float out[4]);

// At Tech3/DeferredShadowPssm_p: its constants are copied on the GPU (nothing waits for them), its
// linear depth and shadow maps and its comparison sampler are kept for the volumetric pass.
void takeShadowPass(ID3D11DeviceContext* ctx) {
    ID3D11Buffer* cb = nullptr;
    ctx->PSGetConstantBuffers(0, 1, &cb);
    if (!cb) return;
    D3D11_BUFFER_DESC d;
    cb->GetDesc(&d);
    if (!g_shadow.constants || g_shadow.constantsSize != d.ByteWidth) {
        if (g_shadow.constants) g_shadow.constants->Release();
        g_shadow.constants = nullptr;
        D3D11_BUFFER_DESC c = {};
        c.ByteWidth = d.ByteWidth;
        c.Usage = D3D11_USAGE_DEFAULT;
        c.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(g_device->CreateBuffer(&c, nullptr, &g_shadow.constants))) g_shadow.constants = nullptr;
        g_shadow.constantsSize = d.ByteWidth;
        TMVS_LOG("hooks: sun shadow pass found (constants %u bytes)", d.ByteWidth);
    }
    if (g_shadow.constants) ctx->CopyResource(g_shadow.constants, cb);
    cb->Release();
    ID3D11ShaderResourceView* srv[3] = {};
    ctx->PSGetShaderResources(0, 3, srv);
    for (int i = 0; i < 3; i++) {
        ID3D11Resource* res = nullptr;
        if (srv[i]) {
            srv[i]->GetResource(&res);
            srv[i]->Release();
        }
        setTexture(kTexShadowDepth + i, res);
        if (res) res->Release();
    }
    // Variants with splits: their atlas (t3) and the face normal they read, for captures.
    ID3D11PixelShader* ps = nullptr;
    ctx->PSGetShader(&ps, nullptr, nullptr);
    const softshadow::Variant variant = softshadow::variantOf(ps);
    if (ps) ps->Release();
    const int slots[2] = {3, variant.normalSlot()};
    for (int i = 0; i < 2; i++) {
        ID3D11ShaderResourceView* view = nullptr;
        if (variant.known) ctx->PSGetShaderResources(slots[i], 1, &view);
        ID3D11Resource* res = nullptr;
        if (view) {
            view->GetResource(&res);
            view->Release();
        }
        setTexture(kTexShadowSplits + i, res);
        if (res) res->Release();
    }
    ID3D11SamplerState* sampler = nullptr;
    ctx->PSGetSamplers(0, 1, &sampler);
    if (g_shadow.sampler) g_shadow.sampler->Release();
    g_shadow.sampler = sampler; // keeps the reference PSGetSamplers gave
    ID3D11Buffer* pcb = nullptr;
    ctx->PSGetConstantBuffers(13, 1, &pcb);
    if (pcb) {
        if (!scenePRaster(pcb, g_shadow.raster) && g_camera.hasSceneP)
            memcpy(g_shadow.raster, g_camera.rawP + kScenePRasterPos, sizeof(g_shadow.raster));
        pcb->Release();
    }
    g_shadow.valid = g_shadow.constants && g_shadow.sampler && g_tex[kTexShadowMap0] && g_tex[kTexShadowMap1] &&
                     (g_shadow.raster[0] != 0.0f || g_shadow.raster[1] != 0.0f);
    g_shadowSeen = g_shadow.valid;
}

// Copies of the engine's SceneV (vertex) and SceneP (pixel lighting) constant buffers, taken
// while it uploads them (Map/Unmap or UpdateSubresource), so the camera and the sun can be read
// without a GPU read-back.
struct SceneVCopy {
    ID3D11Resource* buffer = nullptr; // identity only
    void* mapped = nullptr;
    UINT size = 0;
    unsigned char data[kObjectVCarSize] = {};
    bool filled = false;
};
SceneVCopy g_sceneV[64];
std::unordered_map<ID3D11Resource*, UINT> g_isSceneV;

// The size of the engine's per-camera constant buffer this is (SceneV 704, SceneP 672), else 0.
UINT sceneBufferSize(ID3D11Resource* res) {
    D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
    D3D11_BUFFER_DESC d = {};
    auto it = g_isSceneV.find(res);
    if (it != g_isSceneV.end()) {
        if (!it->second) return 0;
        // The pointer is not held: a freed buffer's address can come back as a smaller buffer,
        // which must not be copied with the old size.
        res->GetType(&dim);
        if (dim == D3D11_RESOURCE_DIMENSION_BUFFER) static_cast<ID3D11Buffer*>(res)->GetDesc(&d);
        if (d.ByteWidth == it->second) return it->second;
    }
    res->GetType(&dim);
    UINT size = 0;
    if (dim == D3D11_RESOURCE_DIMENSION_BUFFER) {
        static_cast<ID3D11Buffer*>(res)->GetDesc(&d);
        if ((d.ByteWidth == kSceneVSize || d.ByteWidth == kScenePSize || d.ByteWidth == kObjectVCarSize) &&
            (d.BindFlags & D3D11_BIND_CONSTANT_BUFFER))
            size = d.ByteWidth;
    }
    if (g_isSceneV.size() > 4096) {
        // Forgotten, the car's buffers would be found again at its next draw.
        g_isSceneV.clear();
    }
    g_isSceneV[res] = size;
    return size;
}

// A buffer the car's draw binds: its uploads are copied too.
void markCarBuffer(ID3D11Resource* res, UINT size) {
    g_isSceneV[res] = size;
}

SceneVCopy* sceneVCopy(ID3D11Resource* res, bool create) {
    for (auto& c : g_sceneV)
        if (c.buffer == res) return &c;
    if (!create) return nullptr;
    for (auto& c : g_sceneV) {
        if (!c.buffer) {
            c.buffer = res;
            return &c;
        }
    }
    g_sceneV[0] = SceneVCopy{};
    g_sceneV[0].buffer = res;
    return &g_sceneV[0];
}

bool scenePRaster(ID3D11Buffer* buffer, float out[4]) {
    const SceneVCopy* p = sceneVCopy(buffer, false);
    if (!p || !p->filled || p->size != kScenePSize) return false;
    memcpy(out, p->data + kScenePRasterPos, sizeof(float) * 4);
    return true;
}

// The cars of this frame (their G-buffer draws, VisualToCamera): resolved into the world once this
// frame's camera is known (it is read later, at the lighting pass). The player's car among them:
// see CarTracker (engine_frame.h).
EngineCar g_car;
CarTracker g_carTracker;
float g_carCandidates[8][12] = {};
CarWheels g_carWheels[8] = {}; // each candidate's wheels from its bones (the spray)
int g_carBoneLogs = 0;          // bone origins logged (a few cars, to check findWheels in the game)
int g_carCount = 0;
// The car of the last frames, for captures (car.txt): does it move evenly from frame to frame,
// and where are the other cars (ghosts) in the camera's view?
struct CarLogEntry {
    double time;
    int candidates;
    bool valid;
    float position[3];
    float eye[3];
    int picked;
    unsigned track;
    float view[8][3];
};
CarLogEntry g_carLog[240] = {};
unsigned g_carLogNext = 0;

// A 3x4 matrix (rows) that places an object near the camera: its 3x3 a rotation (unit, orthogonal
// rows), its origin within 400 m (replay cameras can be far).
bool placesNearCamera(const float* m) {
    float rows[3][3];
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) rows[r][c] = m[r * 4 + c];
    for (int r = 0; r < 3; r++) {
        const float len = rows[r][0] * rows[r][0] + rows[r][1] * rows[r][1] + rows[r][2] * rows[r][2];
        if (!(std::fabs(len - 1.0f) < 0.05f)) return false;
        const int s = (r + 1) % 3;
        const float dot = rows[r][0] * rows[s][0] + rows[r][1] * rows[s][1] + rows[r][2] * rows[s][2];
        if (!(std::fabs(dot) < 0.05f)) return false;
    }
    const float d = m[3] * m[3] + m[7] * m[7] + m[11] * m[11];
    return d > 0.25f && d < 400.0f * 400.0f;
}

void takeCar(ID3D11DeviceContext* ctx) {
    if (g_carCount >= 8) return;
    ID3D11Buffer* cbs[8] = {};
    ctx->VSGetConstantBuffers(0, 8, cbs);
    const SceneVCopy* found = nullptr;
    for (ID3D11Buffer* cb : cbs) {
        if (!cb || found) continue;
        const SceneVCopy* copy = sceneVCopy(cb, false);
        if (copy && copy->filled && copy->size >= kObjectVVisualToCamera + 48 && copy->size != kSceneVSize && copy->size != kScenePSize)
            found = copy;
    }
    // Not copied yet: its buffer is the car's (any size up to the copy's), its uploads are copied
    // from now on.
    if (!found && cbs[0]) {
        D3D11_BUFFER_DESC d;
        cbs[0]->GetDesc(&d);
        if (d.ByteWidth >= kObjectVVisualToCamera + 48 && d.ByteWidth <= kObjectVCarSize && d.ByteWidth != kSceneVSize &&
            d.ByteWidth != kScenePSize && !sceneVCopy(cbs[0], false)) {
            markCarBuffer(cbs[0], d.ByteWidth);
            static int logged = 0;
            if (logged++ < 4) TMVS_LOG("hooks: the car's vertex constants are %u bytes: copied from now on", d.ByteWidth);
        }
    }
    // Only where it is (112, in every car seen): other matrices in there place the wheels and
    // parts (a search found those, the trail jumped between them). A copy that doesn't hold a
    // placement near the camera now (the buffer was refilled for something else) is left out.
    if (found && !placesNearCamera(reinterpret_cast<const float*>(found->data + kObjectVVisualToCamera))) {
        found = nullptr;
        static int logged = 0;
        if (logged++ < 3) TMVS_LOG("hooks: the car's constants hold no placement near the camera this time: left out");
        for (ID3D11Buffer* cb : cbs)
            if (cb) cb->Release();
        return;
    }
    if (found) {
        // Its wheels: bone origins that lie like a car's wheels (read from the same copy).
        const int bones = std::clamp(static_cast<int>(found->size > kObjectVBones ? (found->size - kObjectVBones) / 48 : 0), 0, kObjectVBoneCount);
        const float* bone = reinterpret_cast<const float*>(found->data + kObjectVBones);
        findWheels(bone, bones, g_carWheels[g_carCount]);
        if (g_carBoneLogs < 2 && bones > 0) {
            // The bone origins of the first cars (x y z in the car's axes), to check the wheels found.
            g_carBoneLogs++;
            char line[2048];
            int n = snprintf(line, sizeof(line), "hooks: the car's %d bone origins:", bones);
            for (int i = 0; i < bones && n < static_cast<int>(sizeof(line)) - 40; i++)
                n += snprintf(line + n, sizeof(line) - n, " %.2f,%.2f,%.2f", bone[i * 12 + 3], bone[i * 12 + 7], bone[i * 12 + 11]);
            TMVS_LOG("%s", line);
        }
        memcpy(g_carCandidates[g_carCount++], found->data + kObjectVVisualToCamera, sizeof(float) * 12);
    } else if (!cbs[0] || sceneVCopy(cbs[0], false)) {
        // Not an upload we saw: what is bound instead (a few times), to learn the engine's scheme.
        static int logged = 0;
        if (logged++ < 3) {
            char line[512];
            int n = snprintf(line, sizeof(line), "hooks: car draw without its constants; vertex constant buffers:");
            for (int i = 0; i < 8 && n < static_cast<int>(sizeof(line)) - 48; i++) {
                if (!cbs[i]) continue;
                D3D11_BUFFER_DESC d;
                cbs[i]->GetDesc(&d);
                const SceneVCopy* copy = sceneVCopy(cbs[i], false);
                n += snprintf(line + n, sizeof(line) - n, " b%d=%u%s", i, d.ByteWidth,
                              copy ? (copy->filled ? "(copied)" : "(mapped)") : (d.Usage == D3D11_USAGE_DYNAMIC ? "(dynamic)" : ""));
            }
            TMVS_LOG("%s", line);
        }
    }
    for (ID3D11Buffer* cb : cbs)
        if (cb) cb->Release();
}

void resolveCar() {
    g_car.valid = false;
    const int count = cameraUsable() ? g_carCount : 0; // frames without the car are logged too
    const float* w = g_camera.worldToCamera; // camera space -> world: its rows are the camera's axes
    auto toWorld = [&](float x, float y, float z, float out[3]) {
        for (int i = 0; i < 3; i++) out[i] = x * w[i] + y * w[4 + i] + z * w[8 + i];
    };
    CarCandidate cars[8];
    int index[8];
    int usable = 0;
    for (int c = 0; c < count; c++) {
        const float* m = g_carCandidates[c];
        CarCandidate& car = cars[usable];
        car.view[0] = m[3];
        car.view[1] = m[7];
        car.view[2] = m[11];
        toWorld(m[3], m[7], m[11], car.world);
        for (int i = 0; i < 3; i++) car.world[i] += g_camera.eye[i];
        if (!std::isfinite(car.world[0] + car.world[1] + car.world[2])) continue;
        index[usable++] = c;
    }
    const double now = effectTime(); // the neon trail's clock
    const int pick = g_carTracker.pick(cars, usable, now);
    if (pick >= 0) {
        const float* m = g_carCandidates[index[pick]];
        g_car.valid = true;
        memcpy(g_car.position, cars[pick].world, sizeof(g_car.position));
        toWorld(m[0], m[4], m[8], g_car.right);
        toWorld(m[1], m[5], m[9], g_car.up);
        toWorld(m[2], m[6], m[10], g_car.forward);
        g_car.track = g_carTracker.track();
        g_car.wheels = g_carWheels[index[pick]];
        // Once per change: whether its bones gave the wheels (the spray's tyres), and where.
        static int s_wheelsLogged = 0;
        static float s_last[4] = {-1.0f, 0.0f, 0.0f, 0.0f};
        const CarWheels& wh = g_car.wheels;
        const float now4[4] = {wh.known ? 1.0f : 0.0f, wh.zA, wh.zB, wh.halfTrack};
        bool changed = false;
        for (int i = 0; i < 4; i++) changed = changed || std::fabs(now4[i] - s_last[i]) > 0.05f;
        if (changed && s_wheelsLogged < 12) {
            s_wheelsLogged++;
            memcpy(s_last, now4, sizeof(s_last));
            if (wh.known)
                TMVS_LOG("hooks: the car's wheels from its bones: axles at z %+.2f and %+.2f m, half track %.2f m, centres %.2f / %.2f m over its origin",
                         wh.zA, wh.zB, wh.halfTrack, wh.heightA, wh.heightB);
            else
                TMVS_LOG("hooks: the car's bones hold no wheels like a car's: the spray takes the Stadium car's estimates");
        }
    }
    CarLogEntry& e = g_carLog[g_carLogNext++ % 240];
    e.time = now;
    e.candidates = usable;
    e.valid = g_car.valid;
    memcpy(e.position, g_car.position, sizeof(e.position));
    memcpy(e.eye, g_camera.eye, sizeof(e.eye));
    e.picked = pick;
    e.track = g_carTracker.track();
    for (int c = 0; c < usable; c++) memcpy(e.view[c], cars[c].view, sizeof(e.view[c]));
    static bool logged = false;
    if (g_car.valid && !logged) {
        logged = true;
        TMVS_LOG("hooks: car found at %.1f %.1f %.1f (camera %.1f %.1f %.1f), up %.2f %.2f %.2f", g_car.position[0], g_car.position[1],
                 g_car.position[2], g_camera.eye[0], g_camera.eye[1], g_camera.eye[2], g_car.up[0], g_car.up[1], g_car.up[2]);
    }
}

// The main camera: the SceneV bound to the vertex shader of the lighting-read pass.
void takeCamera(ID3D11DeviceContext* ctx) {
    ID3D11Buffer* cb = nullptr;
    ctx->VSGetConstantBuffers(13, 1, &cb);
    if (!cb) return;
    const SceneVCopy* copy = sceneVCopy(cb, false);
    if (!copy || !copy->filled || copy->size != kSceneVSize) {
        // Not an upload we saw: log what the engine binds instead (once), to learn its scheme.
        static int logged = 0;
        if (logged++ < 3) {
            D3D11_BUFFER_DESC d;
            cb->GetDesc(&d);
            TMVS_LOG("hooks: vertex constants 13 are %u bytes, usage %d, cpu 0x%x (no SceneV copy)", d.ByteWidth, d.Usage,
                     d.CPUAccessFlags);
        }
        cb->Release();
        return;
    }
    cb->Release();
    memcpy(g_camera.raw, copy->data, kSceneVSize);
    const bool was = g_camera.valid;
    decodeCamera(g_camera);
    g_cameraThisFrame = g_camera.valid;
    // What the game camera's FovRect did to this frame's projection (zoom, tiles, TAA jitter).
    if (g_camera.valid) gamecamera::observe(g_camera.projection);
    // The lighting pass's own constants (pixel slot 13): the sun exactly as the engine lights with it.
    ID3D11Buffer* pcb = nullptr;
    ctx->PSGetConstantBuffers(13, 1, &pcb);
    if (pcb) {
        const SceneVCopy* p = sceneVCopy(pcb, false);
        if (p && p->filled && p->size == kScenePSize) {
            memcpy(g_camera.rawP, p->data, kScenePSize);
            g_camera.hasSceneP = true;
            const bool had = g_camera.sunFromSceneP;
            if (decodeSceneP(g_camera) && !had)
                TMVS_LOG("hooks: sun from the lighting constants (towards the sun %.3f %.3f %.3f, colour %.2f %.2f %.2f)",
                         g_camera.sunDirection[0], g_camera.sunDirection[1], g_camera.sunDirection[2], g_camera.sunColour[0],
                         g_camera.sunColour[1], g_camera.sunColour[2]);
        }
        pcb->Release();
    }
    static int logged = 0;
    if (g_camera.valid != was && logged++ < 5) {
        TMVS_LOG("hooks: camera %s (eye %.1f %.1f %.1f, matrix %s)", g_camera.valid ? "found" : "lost", g_camera.eye[0],
                 g_camera.eye[1], g_camera.eye[2], g_camera.transposed ? "in columns" : "in rows");
    }
}

// The textures a scene shader reads by name (normals, light buffers, motion), each one not taken
// yet this frame (taken: bits 1 << kTex*).
void takeSceneTextures(ID3D11DeviceContext* ctx, const ShaderInfo& ps, unsigned& taken) {
    static const struct {
        Slot slot;
        int tex;
    } kWanted[] = {{kSlotNormal, kTexNormal},       {kSlotDiffuse, kTexDiffuse}, {kSlotSpecular, kTexSpecular},
                {kSlotLightMask, kTexLightMask}, {kSlotMotion, kTexMotion}};
    for (const auto& m : kWanted) {
        if (!ps.reads(m.slot) || (taken & (1u << m.tex))) continue;
        ID3D11ShaderResourceView* srv = nullptr;
        ctx->PSGetShaderResources(ps.slots[m.slot], 1, &srv);
        if (!srv) continue;
        ID3D11Resource* res = nullptr;
        srv->GetResource(&res);
        srv->Release();
        if (res) {
            setTexture(m.tex, res);
            res->Release();
            taken |= 1u << m.tex;
        }
    }
}

void sizeOf(ID3D11Resource* res, UINT& w, UINT& h) {
    w = h = 0;
    ID3D11Texture2D* tex = nullptr;
    if (res && SUCCEEDED(res->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&tex)))) {
        D3D11_TEXTURE2D_DESC d;
        tex->GetDesc(&d);
        w = d.Width;
        h = d.Height;
        tex->Release();
    }
}

ID3D11Resource* resourceOf(ID3D11View* view) {
    if (!view) return nullptr;
    ID3D11Resource* res = nullptr;
    view->GetResource(&res);
    if (res) res->Release(); // the view keeps it alive; we only compare the pointer
    return res;
}

// The thread that presents. While the game streams it turns on multithread protection and a loader
// thread may use the immediate context too; the camera copies and draw bookkeeping are not locked,
// so they only follow the presenting thread.
std::atomic<DWORD> g_renderThread{0};

bool isMain(ID3D11DeviceContext* ctx) {
    if (ctx != g_ctx || t_inside) return false;
    const DWORD render = g_renderThread.load(std::memory_order_relaxed);
    if (render && render != GetCurrentThreadId()) {
        static std::atomic<bool> logged{false};
        if (!logged.exchange(true)) TMVS_LOG("hooks: the immediate context is used from thread %lu too (presents on %lu): its calls are left alone", GetCurrentThreadId(), render);
        return false;
    }
    return true;
}

// A render target big enough and with the screen's shape to be the game's view (not a shadow map,
// a reflection or a thumbnail). Lower render scales are fine.
bool screenSized(UINT w, UINT h) {
    if (!g_stats.width || !w || !h) return false;
    if (w * 2 < g_stats.width || h * 2 < g_stats.height) return false;
    const float a = static_cast<float>(w) / h, b = static_cast<float>(g_stats.width) / g_stats.height;
    return a > b * 0.97f && a < b * 1.03f;
}

bool readsResource(ID3D11DeviceContext* ctx, ID3D11Resource* res) {
    if (!res) return false;
    ID3D11ShaderResourceView* srvs[8] = {};
    ctx->PSGetShaderResources(0, 8, srvs);
    bool found = false;
    for (auto* s : srvs) {
        if (!s) continue;
        if (resourceOf(s) == res) found = true;
        s->Release();
    }
    return found;
}

void releaseSideB() {
    if (g_rendererBReady) TMVS_LOG("hooks: compare split with a preset off, its renderer released");
    g_rendererB.release();
    g_rendererBReady = false;
    g_rendererBFailed = false;
    g_sideBPreset.clear();
}

// The compare split's second renderer, made when the preset side is first shown.
bool ensureSideB() {
    if (g_rendererBReady) return true;
    if (g_rendererBFailed || !g_device) return false;
    Inside guard; // the mod's own shaders aren't the game's
    g_rendererBReady = g_rendererB.init(g_device);
    if (!g_rendererBReady) {
        g_rendererB.release();
        g_rendererBFailed = true;
        TMVS_LOG("hooks: compare split with %s: its renderer failed, the game's image stays on that side", g_sideBPreset.c_str());
        return false;
    }
    g_rendererB.effects().setSound(false); // the weather sound stays your look's
    g_rendererB.effects().shareTrail(&g_renderer.effects()); // and the neon trail yours (its own starts empty)
    TMVS_LOG("hooks: compare split with the preset %s (a second renderer)", g_sideBPreset.c_str());
    return true;
}

// One side of the compare split with a preset: the look draws only there, the line at its edge.
// The other side (the preset's) is left of the line unless swapped, as the game's image is.
Look sideLook(const Look& base, bool presetSide) {
    return splitSide(base, photo::splitPosition(), presetSide != photo::splitSwapped());
}

void inject(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target, Placed where) {
    if ((!g_lookSettings.enabled && !photo::active()) || !g_rendererReady) return;
    EngineView view{g_tex, cameraUsable() ? &g_camera : nullptr};
    view.shadow = g_shadow.valid ? &g_shadow : nullptr;
    // The compare split's preset side: when it drew its half of the HDR stage, or without the HDR
    // stage (the whole look on the finished image, each look on its side). Else the game's image
    // stays there (g_look.split).
    const bool sideB = g_sideBWanted && (g_frame.toneMapped ? g_frame.sideB : ensureSideB());
    if (!g_renderer.apply(ctx, target, view, sideB ? sideLook(g_look, false) : g_look, options::current(), g_frame.toneMapped)) return;
    if (sideB) g_rendererB.apply(ctx, target, view, sideLook(g_lookB, true), options::current(), g_frame.toneMapped);
    g_frame.placed = where;
    // The mod's own read-backs (captures, preset pictures, photos) are not the game's (VideoWatch).
    Inside own;
    if (capture::active()) capture::onGraded(g_device, ctx, g_renderer.lastInput(), g_renderer.lastViewFormat(), view);
    // A picture for a preset you saved: the finished frame without the interface.
    tmshaders::Config& config = tmshaders::Config::get();
    std::string picture;
    if (where == Placed::BeforeHud && config.takePictureRequest(picture)) {
        thumbnails::savePicture(g_device, ctx, resourceOf(target), config.presetPicture(picture));
        config.pictureTaken();
    }
    // Photo mode's F12: the finished frame, before the interface.
    photo::afterRender(g_device, ctx, resourceOf(target));
}

// Runs the mod's HDR stage in place of the engine's tone-map draw (same inputs, same target).
// True: the engine's draw is to be skipped.
bool replaceToneMap(ID3D11DeviceContext* ctx) {
    if ((!g_lookSettings.enabled && !photo::active()) || !options::current().hdrStage || !g_rendererReady || !g_frame.rtv) return false;
    ID3D11ShaderResourceView* in[2] = {};
    ctx->PSGetShaderResources(0, 2, in);
    ID3D11Buffer* constants = nullptr;
    ctx->PSGetConstantBuffers(0, 1, &constants);
    EngineView view{g_tex, cameraUsable() ? &g_camera : nullptr};
    view.shadow = g_shadow.valid ? &g_shadow : nullptr;
    resolveCar();
    view.car = g_car.valid ? &g_car : nullptr;
    view.time = effectTime();
    view.photo = photo::active();
    view.video = videoExporting();
    view.replay = game::replayEditor();
    if (view.camera) gamecamera::jitterUv(g_camera.projection, view.jitter);
    photo::focusPoint(view.focus);
    // Compare split with a preset: its side first (only its half of the target), then yours on
    // the other half. If the preset's renderer can't run, yours draws all of it with the game's
    // image on that side, as without a preset.
    bool sideB = false;
    if (g_sideBWanted && ensureSideB())
        sideB = g_rendererB.toneMap(ctx, g_frame.rtv, in[0], in[1], constants, sideLook(g_lookB, true), view);
    const bool done = g_renderer.toneMap(ctx, g_frame.rtv, in[0], in[1], constants, sideB ? sideLook(g_look, false) : g_look, view);
    g_frame.sideB = sideB && done;
    for (auto* v : in)
        if (v) v->Release();
    if (constants) constants->Release();
    return done;
}

// The engine's bloom is added onto its HDR image by FxBloom_Final (blended: one + one), with the
// streaks that give the lamps their flares. Skipping it (the mod's bloom instead) left the lamps
// looking half on: it stays. Kept for a later switch.
[[maybe_unused]] bool skipEngineBloom(ID3D11DeviceContext* ctx, const char* name) {
    if (!name || strcmp(name, "Effects/FxBloom_Final") != 0) return false;
    const tmshaders::Settings& s = g_lookSettings;
    if (!s.enabled || !s.disableGameFx || s.bloom <= 0.001f || !options::current().hdrStage) return false;
    ID3D11BlendState* blend = nullptr;
    FLOAT factor[4];
    UINT mask = 0;
    ctx->OMGetBlendState(&blend, factor, &mask);
    bool additive = false;
    if (blend) {
        D3D11_BLEND_DESC d;
        blend->GetDesc(&d);
        const auto& rt = d.RenderTarget[0];
        additive = rt.BlendEnable && rt.BlendOp == D3D11_BLEND_OP_ADD && rt.DestBlend == D3D11_BLEND_ONE;
        blend->Release();
    }
    static int logged = 0;
    if (logged++ < 1)
        TMVS_LOG("hooks: the engine's bloom (FxBloom_Final) %s", additive ? "adds onto the HDR image: skipped while the mod's bloom is on"
                                                                         : "is not additive: left alone");
    return additive;
}

// Photo mode hides the interface: the game's draws onto the finished image (or the back buffer)
// after the interface started are skipped. Not a draw that reads the finished image (a copy of it
// onto the back buffer would leave the screen stale), and nothing drawn into other targets (text
// and icon atlases are drawn once and kept: skipping them would spoil the interface afterwards).
bool hideInterfaceDraw(ID3D11DeviceContext* ctx) {
    const Frame& f = g_frame;
    if (!photo::hideInterface() || !f.rt) return false;
    if (f.rt != f.postImage && f.rt != g_backBuffer) return false;
    return !readsResource(ctx, f.postImage);
}

// Hide car (photo mode, TMNF's switch): the cars' own draws, by their shaders (Tech3/CarSkin_*,
// CarDetails_*, CarGlass_*, PeelDepthDiffuse_Car and the Techno3 car materials: the G-buffer, the
// second lighting pass, the glass, the reflection renders), and the shadow-map draws (Engines/ZOnly)
// that bind a car's vertex constants (its ObjectV at b0, learnt from its own draws). Every car:
// ghosts and other players' too, as in TMNF. Skipping draws changes nothing in the game's memory.
std::unordered_map<ID3D11Buffer*, int> g_carVsBuffers; // b0 of the cars' draws (value unused)

bool hiddenCarDraw(ID3D11DeviceContext* ctx, const char* name) {
    if (!name) return false;
    const bool car = !strncmp(name, "Tech3/Car", 9) || !strncmp(name, "Techno3/Tech3 Car", 17) ||
                     !strcmp(name, "Tech3/PeelDepthDiffuse_Car_p");
    const bool zOnly = !strncmp(name, "Engines/ZOnly", 13);
    if (!car && !zOnly) return false;
    ID3D11Buffer* cb = nullptr;
    ctx->VSGetConstantBuffers(0, 1, &cb);
    // Only a buffer of a skinned car's size (its bones: the game's is 2368 bytes): a buffer the
    // engine shared with every object would take every shadow away.
    if (cb) {
        D3D11_BUFFER_DESC d;
        cb->GetDesc(&d);
        if (d.ByteWidth <= kScenePSize || d.ByteWidth > kObjectVCarSize) {
            cb->Release();
            cb = nullptr;
        }
    }
    bool skip = car;
    if (car && cb) {
        if (g_carVsBuffers.size() > 256) g_carVsBuffers.clear();
        g_carVsBuffers[cb] = 1;
    } else if (zOnly && cb) {
        skip = g_carVsBuffers.count(cb) != 0;
    }
    if (cb) cb->Release();
    static int logged[2] = {};
    if (skip && logged[zOnly ? 1 : 0]++ == 0)
        TMVS_LOG("hooks: Hide car: %s skipped (%s)", zOnly ? "a shadow draw with a car's vertex constants" : "the cars' draws", name);
    return skip;
}

// Photo mode's hi-res photo: the engine's exposure (the tone map's 2x2 t1) frozen at the first tile,
// so every tile is exposed the same (the engine adapts it to what each tile shows). Bound in its
// place for the engine's tone map and the mod's HDR stage alike.
struct FrozenExposure {
    ID3D11Texture2D* tex = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    void release() {
        if (srv) srv->Release();
        if (tex) tex->Release();
        srv = nullptr;
        tex = nullptr;
    }
};
FrozenExposure g_frozenExposure;

void freezeExposure(ID3D11DeviceContext* ctx) {
    if (!photo::tiling()) {
        g_frozenExposure.release();
        return;
    }
    if (!g_frozenExposure.srv) {
        ID3D11ShaderResourceView* in = nullptr;
        ctx->PSGetShaderResources(1, 1, &in);
        if (!in) return;
        ID3D11Resource* res = nullptr;
        in->GetResource(&res);
        ID3D11Texture2D* src = nullptr;
        if (res) res->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&src));
        if (src) {
            D3D11_TEXTURE2D_DESC d;
            src->GetDesc(&d);
            D3D11_SHADER_RESOURCE_VIEW_DESC sv;
            in->GetDesc(&sv);
            d.Usage = D3D11_USAGE_DEFAULT;
            d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            d.CPUAccessFlags = 0;
            d.MiscFlags = 0;
            Inside own;
            if (d.Width <= 16 && d.Height <= 16 && SUCCEEDED(g_device->CreateTexture2D(&d, nullptr, &g_frozenExposure.tex)) &&
                SUCCEEDED(g_device->CreateShaderResourceView(g_frozenExposure.tex, &sv, &g_frozenExposure.srv))) {
                ctx->CopyResource(g_frozenExposure.tex, src);
                TMVS_LOG("hooks: hi-res photo: the engine's exposure frozen (%ux%u, format %d)", d.Width, d.Height, d.Format);
            } else {
                g_frozenExposure.release();
                TMVS_LOG("hooks: hi-res photo: the engine's exposure can't be frozen (%ux%u, format %d)", d.Width, d.Height, d.Format);
            }
            src->Release();
        }
        if (res) res->Release();
        in->Release();
    }
    if (g_frozenExposure.srv) ctx->PSSetShaderResources(1, 1, &g_frozenExposure.srv);
}

// DisableGameFX: the engine's bloom is left out while the mod's HDR stage does the look (effects on,
// the normal view). Its change goes to the log.
bool skipGameBloom() {
    const Options& o = options::current();
    // Off in TrackMania 2 for now: without the engine's bloom its lamps lost their glow (my test 2026-12-04,
    // capture_036). The setting is not in its menu (effects.cpp).
    const bool skip = false && tmshaders::Config::get().settings.disableGameFx && g_lookSettings.enabled && g_rendererReady && o.hdrStage &&
                      o.view == View::Normal;
    static int s_last = -1, s_lines = 0;
    if ((skip ? 1 : 0) != s_last && s_lines < 20) {
        s_lines++;
        TMVS_LOG("hooks: Turn off game FX: the engine's bloom (Effects/FxBloom_Final) %s", skip ? "skipped" : "drawn");
    }
    s_last = skip ? 1 : 0;
    return skip;
}

// Before a draw of the game on the main context. True: skip the game's draw.
bool onDraw(ID3D11DeviceContext* ctx) {
    Frame& f = g_frame;
    f.draws++;
    f.light = lights::Draw{};
    // Clear water: the fog draws went into the mod's buffer; it goes into the image before the next
    // other draw (the engine's copy of the image for its refraction).
    if (water::pending() && !(f.phase == Phase::Scene && water::isFogShader(f.ps.name))) {
        water::compose(ctx, g_tex[kTexDiffuse], g_tex[kTexNormal], g_tex[kTexLightMask]);
        if (capture::active()) capture::traceNote("water: the mod's fog buffer put into the image (before the next draw)");
    }
    if (capture::active()) capture::traceDraw(ctx, f.ps.name, f.ps.role, f.draws);
    // Only the effects' tone maps are the tone map: the editor draws Engines/CopyColor0_ToneMapT3
    // into the HDR image in the middle of the scene (with depth), and the effects ran there, on
    // half a scene (the editor was dark and foggy until Alt).
    Role role = f.ps.role;
    if (role == Role::ToneMap && (!f.ps.name || strncmp(f.ps.name, "Effects/", 8) != 0)) role = Role::Scene;
    if (f.phase == Phase::Scene && f.ps.name && !strcmp(f.ps.name, "Tech3/DeferredShadowPssm_p")) {
        takeShadowPass(ctx);
        // Soft shadows: the mod's shader draws this pass (the engine's is bound again after it).
        softshadow::Params soft;
        soft.lightSize = g_lookSettings.enabled ? options::current().softShadows : 0.0f;
        g_softShadowBound = softshadow::begin(ctx, soft);
    }
    if (f.phase == Phase::Scene && f.ps.name && !strcmp(f.ps.name, "Tech3/CarSkin_DefWrite_p") && f.rt && screenSized(f.rtW, f.rtH))
        takeCar(ctx);
    // Photo mode's Hide car: the cars' draws are skipped (after the car's place was taken above).
    if (photo::hideCars() && f.phase == Phase::Scene && hiddenCarDraw(ctx, f.ps.name)) return true;
    // Turn off game FX (DisableGameFX): the engine's bloom and its streaks go into the HDR image in
    // one additive draw (Effects/FxBloom_Final) before its tone map; skipped while the mod's HDR
    // stage replaces the tone map (its own bloom), so nothing glows twice. Its auto exposure is
    // measured right after, without it.
    if (f.phase == Phase::Scene && f.ps.name && !strcmp(f.ps.name, "Effects/FxBloom_Final") && skipGameBloom()) {
        if (capture::active()) capture::traceNote("skipped: Turn off game FX (the engine's bloom)");
        return true;
    }

    if (role == Role::ToneMap && f.rt && screenSized(f.rtW, f.rtH)) {
        if (capture::active() && !f.toneMapSeen) {
            Inside own; // its read-backs are the mod's, not the game's (VideoWatch)
            capture::onToneMap(g_device, ctx);
        }
        // A hi-res photo: the exposure of its first tile for every tile (bound at t1).
        freezeExposure(ctx);
        // The tone map reads the HDR image (t0) and the exposure (t1).
        ID3D11ShaderResourceView* in[2] = {};
        ctx->PSGetShaderResources(0, 2, in);
        for (int i = 0; i < 2; i++) {
            if (!in[i]) continue;
            ID3D11Resource* res = nullptr;
            in[i]->GetResource(&res);
            in[i]->Release();
            setTexture(i == 0 ? kTexHdr : kTexExposure, res);
            if (res) res->Release();
        }
        // EngineLightDraws: the light the engine drew as light, when it was drawn into this HDR image.
        setTexture(kTexLights, options::current().engineLightDraws ? lights::frameTexture(g_tex[kTexHdr]) : nullptr);
        f.phase = Phase::Post;
        f.postImage = f.rt;
        f.postRtv = f.rtv;
        f.toneMapSeen = true;
        videoTick(f.rtW, f.rtH);
        f.toneMapped = replaceToneMap(ctx);
        water::endRender(); // the effects have used this render's water
        return f.toneMapped;
    }
    if (role == Role::ToneMap && f.rt) {
        // A tone map into a target not of the screen's shape: the effects leave it alone (a video
        // export of another aspect than the window would be one). Logged per size, for the test.
        static UINT logged[8][2] = {};
        for (auto& l : logged) {
            if (l[0] == f.rtW && l[1] == f.rtH) break;
            if (l[0]) continue;
            l[0] = f.rtW;
            l[1] = f.rtH;
            TMVS_LOG("hooks: a tone map into %ux%u (screen %ux%u): not the screen's shape, no effects there", f.rtW, f.rtH,
                     g_stats.width, g_stats.height);
            break;
        }
    }
    if (f.phase == Phase::Scene) {
        // The scene's depth: the last screen-shaped depth buffer a scene draw used.
        if (role == Role::Scene && f.ds && screenSized(f.dsW, f.dsH)) setSceneDepth(f.ds);
        // EngineLightDraws: what this draw adds to the light buffer (drawn again after it, below).
        if (role == Role::Scene && options::current().engineLightDraws && g_lookSettings.enabled && g_rendererReady) {
            Inside guard;
            f.light = lights::classify(g_device, ctx, f.ps, f.rtv, f.rt, f.rt && screenSized(f.rtW, f.rtH));
            if (f.light.kind != lights::Kind::None && capture::active()) capture::traceNote(lights::kindName(f.light.kind));
        }
        // The lighting-read pass (it reads the normal and light buffers) runs with the main camera.
        const bool lightingRead = f.ps.reads(kSlotNormal) || f.ps.reads(kSlotDiffuse);
        if (lightingRead && !g_cameraThisFrame) takeCamera(ctx);
        // Each texture from the first screen-sized draw of the frame that reads it. (Once for all
        // at the first draw that read the normals left the light mask behind: the engine's
        // DeferredDeCompFaceNormal_p comes first and doesn't read it. The light mask kept from
        // the first map stayed, frozen, after the engine made new targets for the next one: dark
        // ghost shapes on the road, captures 023/024. The motion buffer was kept the same way.)
        if ((lightingRead || f.ps.reads(kSlotSpecular) || f.ps.reads(kSlotLightMask) || f.ps.reads(kSlotMotion)) && f.rt &&
            screenSized(f.rtW, f.rtH)) {
            takeSceneTextures(ctx, f.ps, f.texturesTaken);
            // The lighting pass's second target is the motion buffer (R16G16 float) that the
            // motion blur reads.
            if (!(f.texturesTaken & (1u << kTexMotion))) {
                ID3D11RenderTargetView* rtv[2] = {};
                ctx->OMGetRenderTargets(2, rtv, nullptr);
                if (rtv[1]) {
                    D3D11_RENDER_TARGET_VIEW_DESC d;
                    rtv[1]->GetDesc(&d);
                    if (d.Format == DXGI_FORMAT_R16G16_FLOAT) {
                        setTexture(kTexMotion, resourceOf(rtv[1]));
                        f.texturesTaken |= 1u << kTexMotion;
                    }
                }
                for (auto* v : rtv)
                    if (v) v->Release();
            }
        }
        // The engine's water fog (WaterClarity, WaterSplash): drawn into the mod's buffer.
        if (role == Role::Scene && water::isFogShader(f.ps.name) && f.rt && screenSized(f.rtW, f.rtH)) {
            const bool on = g_lookSettings.enabled && g_rendererReady;
            water::Params wp;
            wp.clarity = on ? std::clamp(g_lookSettings.waterClarity, 0.0f, 1.0f) : 0.0f;
            wp.splash = on && g_lookSettings.waterSplash > 0.0f && options::current().hdrStage;
            wp.time = effectTime();
            g_waterFogBound = water::beginFog(g_device, ctx, f.ps, wp);
            if (g_waterFogBound && capture::active()) capture::traceNote("water: drawn into the mod's fog buffer");
        }
        // Water look Calm: the water surface's normal map read from softer mip levels (watercalm11.cpp).
        if (role == Role::Scene && f.ps.waterNormalSlot != kNoSlot && g_lookSettings.enabled && g_lookSettings.waterLook == 3 &&
            g_lookSettings.waterCalm > 0.0f) {
            g_waterCalmSet = watercalm::begin(ctx, f.ps.waterNormalSlot, g_lookSettings.waterCalm);
            if (g_waterCalmSet && capture::active()) capture::traceNote("water: calm (its normal map from a softer mip)");
        }
        return false;
    }
    if (f.phase == Phase::Done) return hideInterfaceDraw(ctx);
    if (f.phase != Phase::Post) return false;
    if (role == Role::Post || role == Role::ToneMap) {
        if (f.rt && screenSized(f.rtW, f.rtH)) {
            f.postImage = f.rt;
            f.postRtv = f.rtv;
        }
        return false;
    }
    const bool full = f.rt && screenSized(f.rtW, f.rtH);
    if (full && f.rt != f.postImage) {
        // A draw that reads the post image into another full-size target (an upscale or copy to the
        // back buffer) carries it on.
        if (readsResource(ctx, f.postImage)) {
            f.postImage = f.rt;
            f.postRtv = f.rtv;
        }
        return false;
    }
    // The interface starts here: the first other draw on the finished image, or one that reads it
    // into a small target (the blurred backgrounds behind the interface's panels).
    if (!full && !readsResource(ctx, f.postImage)) return false; // other interface work (atlases, minimap)
    f.phase = Phase::Done;
    f.hudShader = f.ps.name ? f.ps.name : "(unknown shader)";
    if (options::current().placement == Placement::BeforeHud && !f.injected && f.postRtv) {
        f.injected = true;
        inject(ctx, f.postRtv, Placed::BeforeHud);
    }
    return hideInterfaceDraw(ctx);
}

// EngineLightDraws: the engine's draw that was just made, again into the light buffer (once or
// twice, engine_lights.cpp), with the same call. The engine's state is put back afterwards.
template <typename F> void drawLights(ID3D11DeviceContext* ctx, F&& draw) {
    const lights::Draw d = g_frame.light;
    g_frame.light = lights::Draw{};
    if (d.kind == lights::Kind::None) return;
    Inside guard;
    lights::Saved saved;
    lights::save(ctx, saved);
    for (int pass = 0; lights::setup(ctx, d, pass, saved); pass++) draw();
    lights::restore(ctx, saved);
}

// ---- device ----

HRESULT STDMETHODCALLTYPE createPixelShaderDetour(ID3D11Device* device, const void* code, SIZE_T size,
                                                  ID3D11ClassLinkage* linkage, ID3D11PixelShader** out) {
    const HRESULT hr = g_createPixelShader.get<CreatePixelShaderFn>(device)(device, code, size, linkage, out);
    if (SUCCEEDED(hr) && out && *out && !t_inside) {
        ShaderInfo info = shaderdb::identify(code, size);
        if (info.role == Role::Scene) info.lightSlot = shaderdb::lightTextureSlot(code, size);
        if (info.name && !strcmp(info.name, "Tech3/DeferredShadowPssm_p")) softshadow::noteEngineShader(*out, code, size);
        if (water::isFogShader(info.name)) info.depthSlot = shaderdb::textureSlot(code, size, "TMapDepth");
        if (watercalm::isSurfaceShader(info.name)) info.waterNormalSlot = shaderdb::textureSlot(code, size, "TMapNormal");
        {
            std::unique_lock<std::shared_mutex> lock(g_shaderLock);
            g_shaders[*out] = info;
            g_stats.shadersCreated++;
            if (info.name) g_stats.shadersKnown++;
            if (!info.name && g_unknownLogged < 40 && size >= 20) {
                g_unknownLogged++;
                const auto* b = static_cast<const unsigned char*>(code);
                TMVS_LOG("shader: unknown pixel shader %02x%02x%02x%02x%02x%02x%02x%02x... (%zu bytes)", b[4], b[5], b[6],
                         b[7], b[8], b[9], b[10], b[11], static_cast<size_t>(size));
            }
        }
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE createDeferredContextDetour(ID3D11Device* device, UINT flags, ID3D11DeviceContext** out) {
    const HRESULT hr = g_createDeferredContext.get<CreateDeferredContextFn>(device)(device, flags, out);
    if (SUCCEEDED(hr)) {
        g_stats.deferredContexts++;
        TMVS_LOG("hooks: the game created a deferred context (%u so far)", g_stats.deferredContexts);
    }
    return hr;
}

// ---- context ----

void STDMETHODCALLTYPE psSetShaderDetour(ID3D11DeviceContext* ctx, ID3D11PixelShader* ps, ID3D11ClassInstance* const* inst,
                                         UINT count) {
    if (isMain(ctx)) {
        repairDraws(ctx);
        ShaderInfo info;
        if (ps) {
            std::shared_lock<std::shared_mutex> lock(g_shaderLock);
            auto it = g_shaders.find(ps);
            if (it != g_shaders.end()) info = it->second;
        }
        g_frame.ps = info;
    }
    g_psSetShader.get<PSSetShaderFn>(ctx)(ctx, ps, inst, count);
}

void trackTargets(UINT count, ID3D11RenderTargetView* const* rtvs, ID3D11DepthStencilView* dsv) {
    Frame& f = g_frame;
    f.rtv = count > 0 && rtvs ? rtvs[0] : nullptr;
    f.rt = resourceOf(f.rtv);
    sizeOf(f.rt, f.rtW, f.rtH);
    f.ds = resourceOf(dsv);
    sizeOf(f.ds, f.dsW, f.dsH);
}

void STDMETHODCALLTYPE omSetRenderTargetsDetour(ID3D11DeviceContext* ctx, UINT count, ID3D11RenderTargetView* const* rtvs,
                                                ID3D11DepthStencilView* dsv) {
    if (isMain(ctx)) {
        repairDraws(ctx);
        trackTargets(count, rtvs, dsv);
    }
    g_omSetRenderTargets.get<OMSetRenderTargetsFn>(ctx)(ctx, count, rtvs, dsv);
}

void STDMETHODCALLTYPE omSetRenderTargetsAndUAVsDetour(ID3D11DeviceContext* ctx, UINT count,
                                                       ID3D11RenderTargetView* const* rtvs, ID3D11DepthStencilView* dsv,
                                                       UINT uavStart, UINT uavCount, ID3D11UnorderedAccessView* const* uavs,
                                                       const UINT* initialCounts) {
    if (isMain(ctx) && count != D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL) trackTargets(count, rtvs, dsv);
    g_omSetRenderTargetsAndUAVs.get<OMSetRenderTargetsAndUAVsFn>(ctx)(ctx, count, rtvs, dsv, uavStart, uavCount, uavs, initialCounts);
}

// After a draw of the game: the engine's shader back where the mod's soft shadows drew.
void afterDraw(ID3D11DeviceContext* ctx) {
    if (g_waterFogBound) {
        g_waterFogBound = false;
        water::endFog(ctx);
    }
    if (g_waterCalmSet) {
        g_waterCalmSet = false;
        watercalm::end(ctx);
    }
    if (!g_softShadowBound) return;
    g_softShadowBound = false;
    softshadow::end(ctx);
}

void STDMETHODCALLTYPE drawIndexedDetour(ID3D11DeviceContext* ctx, UINT a, UINT b, INT c) {
    if (isMain(ctx) && onDraw(ctx)) return afterDraw(ctx);
    const DrawIndexedFn original = g_drawIndexed.get<DrawIndexedFn>(ctx);
    original(ctx, a, b, c);
    if (isMain(ctx)) {
        afterDraw(ctx);
        drawLights(ctx, [&] { original(ctx, a, b, c); });
    }
}

void STDMETHODCALLTYPE drawDetour(ID3D11DeviceContext* ctx, UINT a, UINT b) {
    if (isMain(ctx) && onDraw(ctx)) return afterDraw(ctx);
    const DrawFn original = g_draw.get<DrawFn>(ctx);
    original(ctx, a, b);
    if (isMain(ctx)) {
        afterDraw(ctx);
        drawLights(ctx, [&] { original(ctx, a, b); });
    }
}

void STDMETHODCALLTYPE drawIndexedInstancedDetour(ID3D11DeviceContext* ctx, UINT a, UINT b, UINT c, INT d, UINT e) {
    if (isMain(ctx) && onDraw(ctx)) return afterDraw(ctx);
    const DrawIndexedInstancedFn original = g_drawIndexedInstanced.get<DrawIndexedInstancedFn>(ctx);
    original(ctx, a, b, c, d, e);
    if (isMain(ctx)) {
        afterDraw(ctx);
        drawLights(ctx, [&] { original(ctx, a, b, c, d, e); });
    }
}

void STDMETHODCALLTYPE drawInstancedDetour(ID3D11DeviceContext* ctx, UINT a, UINT b, UINT c, UINT d) {
    if (isMain(ctx) && onDraw(ctx)) return afterDraw(ctx);
    const DrawInstancedFn original = g_drawInstanced.get<DrawInstancedFn>(ctx);
    original(ctx, a, b, c, d);
    if (isMain(ctx)) {
        afterDraw(ctx);
        drawLights(ctx, [&] { original(ctx, a, b, c, d); });
    }
}

void STDMETHODCALLTYPE executeCommandListDetour(ID3D11DeviceContext* ctx, ID3D11CommandList* list, BOOL restore) {
    if (isMain(ctx)) g_frame.commandLists++;
    g_executeCommandList.get<ExecuteCommandListFn>(ctx)(ctx, list, restore);
}

HRESULT STDMETHODCALLTYPE mapDetour(ID3D11DeviceContext* ctx, ID3D11Resource* res, UINT sub, D3D11_MAP type, UINT flags,
                                    D3D11_MAPPED_SUBRESOURCE* out) {
    const HRESULT hr = g_map.get<MapFn>(ctx)(ctx, res, sub, type, flags, out);
    if (SUCCEEDED(hr) && res && ctx == g_ctx && !t_inside) noteReadback(res, type);
    if (isMain(ctx)) repairDraws(ctx);
    if (SUCCEEDED(hr) && out && isMain(ctx) && sub == 0 && (type == D3D11_MAP_WRITE_DISCARD || type == D3D11_MAP_WRITE)) {
        if (const UINT size = sceneBufferSize(res)) {
            SceneVCopy* copy = sceneVCopy(res, true);
            copy->mapped = out->pData;
            copy->size = size;
        }
    }
    return hr;
}

void STDMETHODCALLTYPE unmapDetour(ID3D11DeviceContext* ctx, ID3D11Resource* res, UINT sub) {
    if (isMain(ctx) && sub == 0) {
        SceneVCopy* copy = sceneVCopy(res, false);
        if (copy && copy->mapped) {
            memcpy(copy->data, copy->mapped, copy->size);
            copy->mapped = nullptr;
            copy->filled = true;
        }
    }
    g_unmap.get<UnmapFn>(ctx)(ctx, res, sub);
}

void STDMETHODCALLTYPE updateSubresourceDetour(ID3D11DeviceContext* ctx, ID3D11Resource* res, UINT sub, const D3D11_BOX* box,
                                               const void* data, UINT rowPitch, UINT depthPitch) {
    if (isMain(ctx)) repairDraws(ctx);
    if (isMain(ctx) && sub == 0 && !box && data) {
        if (const UINT size = sceneBufferSize(res)) {
            SceneVCopy* copy = sceneVCopy(res, true);
            memcpy(copy->data, data, size);
            copy->size = size;
            copy->filled = true;
        }
    }
    g_updateSubresource.get<UpdateSubresourceFn>(ctx)(ctx, res, sub, box, data, rowPitch, depthPitch);
}

// ---- swap chain ----

// The slots patched by the last install (names, for the log).
char g_patchedNames[256] = {};

int installContextHooks(ID3D11DeviceContext* ctx) {
    int patched = 0;
    g_patchedNames[0] = 0;
    auto one = [&](Hook& hook, int slot, void* detour, const char* name) {
        if (!hook.install(ctx, slot, detour)) return;
        patched++;
        strncat_s(g_patchedNames, name, _TRUNCATE);
        strncat_s(g_patchedNames, " ", _TRUNCATE);
    };
    one(g_psSetShader, kPSSetShader, reinterpret_cast<void*>(&psSetShaderDetour), "PSSetShader");
    one(g_drawIndexed, kDrawIndexed, reinterpret_cast<void*>(&drawIndexedDetour), "DrawIndexed");
    one(g_draw, kDraw, reinterpret_cast<void*>(&drawDetour), "Draw");
    one(g_drawIndexedInstanced, kDrawIndexedInstanced, reinterpret_cast<void*>(&drawIndexedInstancedDetour), "DrawIndexedInstanced");
    one(g_drawInstanced, kDrawInstanced, reinterpret_cast<void*>(&drawInstancedDetour), "DrawInstanced");
    one(g_omSetRenderTargets, kOMSetRenderTargets, reinterpret_cast<void*>(&omSetRenderTargetsDetour), "OMSetRenderTargets");
    one(g_omSetRenderTargetsAndUAVs, kOMSetRenderTargetsAndUAVs, reinterpret_cast<void*>(&omSetRenderTargetsAndUAVsDetour),
        "OMSetRenderTargetsAndUAVs");
    one(g_executeCommandList, kExecuteCommandList, reinterpret_cast<void*>(&executeCommandListDetour), "ExecuteCommandList");
    one(g_map, kMap, reinterpret_cast<void*>(&mapDetour), "Map");
    one(g_unmap, kUnmap, reinterpret_cast<void*>(&unmapDetour), "Unmap");
    one(g_updateSubresource, kUpdateSubresource, reinterpret_cast<void*>(&updateSubresourceDetour), "UpdateSubresource");
    return patched;
}

// The runtime may rewrite the draw slots between two Presents too: checked before the game sets
// a pixel shader or render targets, which comes before its draws.
void repairDraws(ID3D11DeviceContext* ctx) {
    void** vt = *reinterpret_cast<void***>(ctx);
    if (vt[kDraw] == reinterpret_cast<void*>(&drawDetour) && vt[kDrawIndexed] == reinterpret_cast<void*>(&drawIndexedDetour) &&
        vt[kDrawInstanced] == reinterpret_cast<void*>(&drawInstancedDetour) &&
        vt[kDrawIndexedInstanced] == reinterpret_cast<void*>(&drawIndexedInstancedDetour)) {
        return;
    }
    const int patched = installContextHooks(ctx);
    static int logged = 0;
    if (patched && logged++ < 12) TMVS_LOG("hooks: %d context slots patched again during a frame (%s)", patched, g_patchedNames);
}

// Device and immediate-context hooks; also the repair after the runtime rewrote the vtables.
// Returns the number of slots that had to be patched.
int installDeviceHooks(ID3D11Device* device) {
    int patched = 0;
    patched += g_createPixelShader.install(device, kCreatePixelShader, reinterpret_cast<void*>(&createPixelShaderDetour));
    patched += g_createDeferredContext.install(device, kCreateDeferredContext, reinterpret_cast<void*>(&createDeferredContextDetour));
    ID3D11DeviceContext* ctx = nullptr;
    device->GetImmediateContext(&ctx);
    if (ctx) {
        patched += installContextHooks(ctx);
        ctx->Release();
    }
    return patched;
}

// The runtime rewrites the device's and the context's vtables whenever the game switches
// multithread protection, which it does every few seconds while it streams. Until the next
// Present the draws then went past the mod: one frame with the engine's own look (a bright
// flash every 15-30 s). Patched again right after the switch, nothing is lost.
using SetMultithreadProtectedFn = BOOL(STDMETHODCALLTYPE*)(IUnknown*, BOOL);
BOOL STDMETHODCALLTYPE setMultithreadProtectedDetour(IUnknown* self, BOOL on) {
    const BOOL was = g_setMultithreadProtected.get<SetMultithreadProtectedFn>(self)(self, on);
    if (g_device) {
        const int patched = installDeviceHooks(g_device);
        static int logged = 0;
        if (logged++ < 8) TMVS_LOG("hooks: the game switched multithread protection %s, %d slots patched again at once", on ? "on" : "off", patched);
    }
    return was;
}

void hookMultithread(ID3D11Device* device) {
    ID3D10Multithread* mt10 = nullptr;
    if (SUCCEEDED(device->QueryInterface(__uuidof(ID3D10Multithread), reinterpret_cast<void**>(&mt10)))) {
        g_setMultithreadProtected.install(mt10, kSetMultithreadProtected, reinterpret_cast<void*>(&setMultithreadProtectedDetour));
        mt10->Release();
    }
    ID3D11DeviceContext* ctx = nullptr;
    device->GetImmediateContext(&ctx);
    if (ctx) {
        ID3D11Multithread* mt11 = nullptr;
        if (SUCCEEDED(ctx->QueryInterface(__uuidof(ID3D11Multithread), reinterpret_cast<void**>(&mt11)))) {
            g_setMultithreadProtected.install(mt11, kSetMultithreadProtected, reinterpret_cast<void*>(&setMultithreadProtectedDetour));
            mt11->Release();
        }
        ctx->Release();
    }
}

void releaseBackBuffer() {
    if (g_backBufferRtv) g_backBufferRtv->Release();
    g_backBufferRtv = nullptr;
    g_backBuffer = nullptr;
}

bool ensureBackBuffer(IDXGISwapChain* sc) {
    if (g_backBufferRtv) return true;
    ID3D11Texture2D* bb = nullptr;
    if (FAILED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&bb)))) return false;
    D3D11_TEXTURE2D_DESC d;
    bb->GetDesc(&d);
    g_stats.width = d.Width;
    g_stats.height = d.Height;
    g_backBuffer = bb;
    const HRESULT hr = g_device->CreateRenderTargetView(bb, nullptr, &g_backBufferRtv);
    bb->Release();
    TMVS_LOG("hooks: back buffer %ux%u format %d%s", d.Width, d.Height, d.Format, SUCCEEDED(hr) ? "" : " (no view)");
    return SUCCEEDED(hr);
}

void beginWith(IDXGISwapChain* sc) {
    ID3D11Device* device = nullptr;
    if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&device)))) return;
    g_swapChain = sc;
    g_device = device; // keep the reference: the device outlives us in practice
    device->GetImmediateContext(&g_ctx);
    g_ctx->Release(); // the device holds it
    DXGI_SWAP_CHAIN_DESC desc;
    sc->GetDesc(&desc);
    {
        Inside guard; // the mod's own shaders aren't the game's
        g_rendererReady = g_renderer.init(device);
        softshadow::init(device);
        prepareLook();
        overlay::init(desc.OutputWindow, device, g_ctx);
    }
    TMVS_LOG("hooks: following swap chain %p (window %p, %ux%u), renderer %s", static_cast<void*>(sc),
             static_cast<void*>(desc.OutputWindow), desc.BufferDesc.Width, desc.BufferDesc.Height,
             g_rendererReady ? "ready" : "FAILED");
}

// The look of the next frame: your settings, or the preset the menu points at.
void prepareLook() {
    tmshaders::Config& config = tmshaders::Config::get();
    g_lookSettings = config.settings;
    if (config.showOverlay && config.hoverPreview) config.previewSettings(g_lookSettings);
    // The one Anti-aliasing choice (TMNF's): On is SMAA (renderer.cpp), TAA stays off whatever an old
    // settings.ini or share code says.
    tmshaders::applyAntiAliasing(g_lookSettings);
    // Photo mode and the video export are full quality: auto quality pauses (as in TMNF).
    if (!photo::active() && !videoExporting()) g_autoQuality.apply(g_lookSettings);
    photo::adjust(g_lookSettings);
    float lutAmount = config.lutAmount;
    if (!config.settings.enabled && photo::active()) {
        photo::vanillaLook(g_lookSettings);
        lutAmount = 0.0f;
    }
    g_look.settings = &g_lookSettings;
    g_look.lut = config.lutFile;
    g_look.lutAmount = lutAmount;
    if (g_cameraThisFrame) {
        // The engine's light colour, brightness taken out (split toning only wants its hue).
        const float* c = g_camera.sunColour;
        const float peak = std::max(c[0], std::max(c[1], c[2]));
        if (peak > 1e-3f)
            for (int i = 0; i < 3; i++) g_look.sun[i] = c[i] / peak;
    }
    g_look.frame = ++g_frameCounter;
    const Options& o = options::current();
    g_look.split = o.view == View::Split ? o.split : photo::splitForLook();

    // The compare split's other side as a preset's look: your machine settings with the
    // preset's look and photo mode's lens (as TMNF's renderSideB). Released when the split,
    // photo mode or the preset goes; another preset starts with a fresh history.
    g_sideBWanted = false;
    const std::string& name = photo::splitPreset();
    if (!photo::splitShown() || name.empty() || o.view == View::Split || !g_rendererReady) {
        if (g_rendererBReady || g_rendererBFailed) releaseSideB();
        return;
    }
    if (name != g_sideBPreset) {
        if (g_rendererBReady || g_rendererBFailed) releaseSideB();
        g_sideBPreset = name;
    }
    // Your own preset is a file read field by field (about 100 GetPrivateProfileString calls, several
    // ms): read once, again when another preset is picked, its file is written or your settings
    // change (the machine settings are yours), not every frame (TMNF's renderSideB).
    static std::string s_name;
    static unsigned long long s_written = 0;
    static tmshaders::Settings s_mine, s_look;
    static bool s_known = false;
    const unsigned long long written = config.presetWritten(name);
    if (s_name != name || s_written != written || memcmp(&s_mine, &config.settings, sizeof(tmshaders::Settings)) != 0) {
        s_name = name;
        s_written = written;
        memcpy(&s_mine, &config.settings, sizeof(tmshaders::Settings));
        s_look = config.settings;
        s_known = config.presetSettings(name, s_look);
    }
    if (!s_known) return; // a preset deleted meanwhile: the game's image
    tmshaders::Settings b = s_look;
    b.enabled = true; // with the shaders off (F5): the preset next to the game's image
    b.debugView = g_lookSettings.debugView;
    tmshaders::applyAntiAliasing(b);
    photo::adjust(b);
    g_lookSettingsB = b;
    g_lookB = g_look;
    g_lookB.settings = &g_lookSettingsB;
    g_lookB.lutAmount = config.lutAmount;
    g_sideBWanted = true;
}

// A perf line every 2000 shaded frames in a row (TMNF's perflog, shorter): the frame rate and the
// effects' GPU time with their three most expensive passes, so a report about the frame rate
// comes with numbers without a capture. A gap (a menu, loading) starts the count over.
void logPerf(const Profiler& profiler) {
    static unsigned frames = 0;
    static double since = -1.0, last = -1.0;
    static int lines = 0;
    const double now = nowSeconds();
    if (last < 0.0 || now - last > 0.25) {
        frames = 0;
        since = now;
    }
    last = now;
    if (++frames < 2000 || lines >= 200) return;
    const double ms = (now - since) * 1000.0 / (frames - 1);
    int top[3] = {-1, -1, -1};
    for (int p = 0; p < kPassCount; p++) {
        for (int k = 0; k < 3; k++) {
            if (top[k] < 0 || profiler.time(p) > profiler.time(top[k])) {
                for (int j = 2; j > k; j--) top[j] = top[j - 1];
                top[k] = p;
                break;
            }
        }
    }
    char passes[160] = {};
    int used = 0;
    for (int k = 0; k < 3 && top[k] >= 0 && used >= 0 && used < static_cast<int>(sizeof(passes)); k++)
        used += snprintf(passes + used, sizeof(passes) - used, "%s%s %.2f", k ? ", " : "", passName(top[k]), profiler.time(top[k]));
    lines++;
    TMVS_LOG("perf: %.0f FPS (%.2f ms a frame) over %u shaded frames; mod GPU %.2f ms a frame (most: %s)", ms > 0.0 ? 1000.0 / ms : 0.0,
             ms, frames, profiler.total(), passes);
    frames = 0;
    since = now;
}

float halton(int index, int base) {
    float f = 1.0f, r = 0.0f;
    for (int i = index; i > 0; i /= base) {
        f /= static_cast<float>(base);
        r += f * static_cast<float>(i % base);
    }
    return r;
}

// The game camera for the next frame (gamecamera.cpp, the Game camera option): photo mode's zoom and
// hi-res tile, and TAA jitter (TMNF's: a different sub-pixel spot every frame, +-half a pixel, from
// Halton 2, 3). Jitter only while the mod's TAA runs on the whole image: not in a hi-res photo (the
// tiles must line up), not with the compare split or a check view (the game's side has no TAA to
// take it out again), not with the effects off. TAA takes the jitter the projection really got.
void applyGameCamera() {
    const Options& o = options::current();
    gamecamera::Want want = photo::cameraWant(o.gameCamera);
    const tmshaders::Settings& s = g_lookSettings;
    const bool jitter = o.gameCamera && o.hdrStage && s.enabled && s.taa && s.taaJitter && s.debugView == 0 && g_stats.effectsRan &&
                        !photo::tiling() && !photo::splitShown() && o.view == View::Normal && g_stats.width > 0 && g_stats.height > 0;
    if (jitter) {
        static int s_index = 0;
        s_index = s_index % 8 + 1;
        want.offset[0] += (halton(s_index, 2) - 0.5f) * 2.0f / static_cast<float>(g_stats.width);
        want.offset[1] += (halton(s_index, 3) - 0.5f) * 2.0f / static_cast<float>(g_stats.height);
        want.jitter = true;
    }
    gamecamera::apply(want, o.gameCamera);
}

// True: the frame isn't shown (its draws went past the mod: the engine's own look, a flash).
bool onPresent(IDXGISwapChain* sc) {
    if (!g_swapChain) beginWith(sc);
    if (sc != g_swapChain || !g_ctx) return false;
    g_renderThread.store(GetCurrentThreadId(), std::memory_order_relaxed);
    bool drop = false;
    static bool lastToneMapped = false;
    static int dropsInARow = 0;
    if (const int patched = installDeviceHooks(g_device)) {
        static int logged = 0;
        static int lost = 0;
        lost++;
        // The tone map went past the mod, the frame before didn't: this one is left out (the last
        // one stays on screen a frame longer). Never twice in a row.
        drop = !g_frame.toneMapped && lastToneMapped && dropsInARow == 0 && g_lookSettings.enabled;
        if (logged++ < 40)
            TMVS_LOG("hooks: %d device/context slots patched again at Present (%s; frames with draws past the mod: %d%s; camera %s, shadow %s)",
                     patched, g_patchedNames, lost, drop ? ", not shown" : "",
                     g_cameraThisFrame ? "seen" : (cameraUsable() ? "from before" : "none"), g_shadowSeen ? "seen" : "from before");
    }
    dropsInARow = drop ? dropsInARow + 1 : 0;
    lastToneMapped = g_frame.toneMapped;
    ensureBackBuffer(sc);

    Frame& f = g_frame;
    const Options& o = options::current();
    if (!f.injected && (g_lookSettings.enabled || photo::active()) && g_backBufferRtv) {
        Placed where = Placed::None;
        if (o.placement == Placement::EndOfFrame) where = Placed::EndOfFrame;
        else if (o.fallbackAtEnd && f.toneMapSeen) where = Placed::Fallback;
        if (where != Placed::None) {
            f.injected = true;
            inject(g_ctx, g_backBufferRtv, where);
        }
    }

    g_stats.toneMapSeen = f.toneMapSeen;
    g_stats.placed = f.placed;
    g_stats.hudShader = f.hudShader;
    g_stats.toneMapped = f.toneMapped;
    g_stats.effectsRan = f.toneMapped && g_renderer.effectsRan();
    g_stats.sunFromLighting = g_camera.sunFromSceneP;
    memcpy(g_stats.sun, g_camera.sunDirection, sizeof(g_stats.sun));
    g_stats.drawsLastFrame = f.draws;
    g_stats.commandLists = f.commandLists;
    g_stats.depthFound = g_renderer.hasDepthView();
    g_stats.depthFormat = g_renderer.depthFormat();
    g_stats.cameraFound = g_cameraThisFrame;
    g_stats.textures = 0;
    for (int i = 0; i < kTexCount; i++)
        if (g_tex[i]) g_stats.textures |= 1u << i;
    if (g_cameraThisFrame) memcpy(g_stats.eye, g_camera.eye, sizeof(g_stats.eye));
    // Gameplay = the scene effects ran (the engine's tone map replaced with a camera found): the
    // menus have no such frame. ManiaPlanet has no better "in a race" signal that needs no game
    // memory; the editors and replays count too, their frame rate is the GPU's as well.
    // Not in photo mode (as in TMNF): its frames are drawn at full quality, auto quality's cuts
    // aren't applied to them, and decisions on them cut effects for the race after it.
    // Nor in the video export: its frames take as long as the encoder needs.
    videoPresent();
    if (g_rendererReady && !photo::active() && !videoExporting())
        g_autoQuality.onFrame(nowSeconds(), g_stats.effectsRan, g_renderer.effects().profiler(), tmshaders::Config::get().settings);
    if (g_rendererReady && g_stats.effectsRan) logPerf(g_renderer.effects().profiler());

    {
        Inside guard;
        overlay::frame(g_backBufferRtv);
    }
    // The frame as it is shown (with the menu when it's open).
    if (capture::active()) {
        {
            Inside own; // its read-backs are the mod's, not the game's (VideoWatch)
            capture::onPresent(g_device, g_ctx, g_backBuffer);
        }
        // The car in the last frames (neon trail: an even step from frame to frame?).
        std::string text = "# time (s), dt (ms), car found, candidates, position, step (m), camera eye, track, picked, "
                           "the candidates in camera space (x,y,z ...)\n";
        const unsigned n = std::min(g_carLogNext, 240u);
        const CarLogEntry* prev = nullptr;
        for (unsigned i = g_carLogNext - n; i < g_carLogNext; i++) {
            const CarLogEntry& e = g_carLog[i % 240];
            float step = 0.0f;
            if (prev && prev->valid && e.valid) {
                const float dx = e.position[0] - prev->position[0], dy = e.position[1] - prev->position[1], dz = e.position[2] - prev->position[2];
                step = sqrtf(dx * dx + dy * dy + dz * dz);
            }
            char line[512];
            int used = snprintf(line, sizeof(line), "%.4f %.2f %d %d %.3f %.3f %.3f %.4f %.3f %.3f %.3f %u %d", e.time,
                                prev ? (e.time - prev->time) * 1000.0 : 0.0, e.valid ? 1 : 0, e.candidates, e.position[0], e.position[1],
                                e.position[2], step, e.eye[0], e.eye[1], e.eye[2], e.track, e.picked);
            for (int c = 0; c < e.candidates && c < 8 && used < static_cast<int>(sizeof(line)) - 40; c++)
                used += snprintf(line + used, sizeof(line) - used, " %.3f,%.3f,%.3f", e.view[c][0], e.view[c][1], e.view[c][2]);
            text += line;
            text += "\n";
            prev = &e;
        }
        capture::writeText(L"car.txt", text);
    }
    capture::endFrame();
    lights::endFrame();
    water::endFrame();

    // The map's time of day from the engine's light (day, sunset, night presets, as in TMNF):
    // only in frames with a scene, and only once it holds for a second.
    if (g_cameraThisFrame && f.toneMapSeen) {
        static const tmshaders::Mood kByDayTime[] = {tmshaders::Mood::Night, tmshaders::Mood::Dusk, tmshaders::Mood::Day};
        const int dayMood = dayTimeMood(g_camera);
        const tmshaders::Mood mood = dayMood >= 0 ? kByDayTime[dayMood] : tmshaders::classifyMood(g_camera.sunColour);
        g_moodFrames = mood == g_seenMood ? g_moodFrames + 1 : 0;
        g_seenMood = mood;
        if (g_moodFrames == 60) tmshaders::Config::get().onMoodDetected(mood);
    }
    // The map's own look (the Author's Shader in its comments), before the next frame's look.
    maplook::tick();
    // Replays (the replay editor open) for "only in replays"; the game camera for the next frame.
    game::tick();
    splits::tick();
    applyGameCamera();
    // View distance and block detail (engine_tweaks.cpp): off in photo mode and the video export.
    tweaks::tick(tmshaders::Config::get().settings, photo::active() || videoExporting());
    prepareLook();

    // Next frame. The bound targets stay as the game left them.
    g_cameraMissed = g_cameraThisFrame ? 0 : g_cameraMissed + 1;
    g_cameraThisFrame = false;
    g_shadowMissed = g_shadowSeen ? 0 : g_shadowMissed + 1;
    if (g_shadowMissed >= 4) g_shadow.valid = false;
    g_shadowSeen = false;
    g_car.valid = false;
    g_carCount = 0;
    const ShaderInfo ps = f.ps;
    ID3D11RenderTargetView* rtv = f.rtv;
    ID3D11Resource *rt = f.rt, *ds = f.ds;
    const UINT rtW = f.rtW, rtH = f.rtH, dsW = f.dsW, dsH = f.dsH;
    f = Frame{};
    f.ps = ps;
    f.rtv = rtv;
    f.rt = rt;
    f.ds = ds;
    f.rtW = rtW;
    f.rtH = rtH;
    f.dsW = dsW;
    f.dsH = dsH;
    return drop;
}

// The runtime also writes the draw slots back while presenting, so they are patched again after it.
void afterPresent(IDXGISwapChain* sc) {
    if (sc == g_swapChain && g_device) installDeviceHooks(g_device);
}

HRESULT STDMETHODCALLTYPE presentDetour(IDXGISwapChain* sc, UINT sync, UINT flags) {
    if (!(flags & DXGI_PRESENT_TEST) && onPresent(sc)) {
        afterPresent(sc);
        return S_OK;
    }
    const HRESULT hr = g_present.get<PresentFn>(sc)(sc, sync, flags);
    afterPresent(sc);
    return hr;
}

HRESULT STDMETHODCALLTYPE present1Detour(IDXGISwapChain1* sc, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS* p) {
    if (!(flags & DXGI_PRESENT_TEST) && onPresent(sc)) {
        afterPresent(sc);
        return S_OK;
    }
    const HRESULT hr = g_present1.get<Present1Fn>(sc)(sc, sync, flags, p);
    afterPresent(sc);
    return hr;
}

HRESULT STDMETHODCALLTYPE resizeBuffersDetour(IDXGISwapChain* sc, UINT count, UINT w, UINT h, DXGI_FORMAT format, UINT flags) {
    if (sc == g_swapChain) {
        releaseBackBuffer();
        g_renderer.releaseTargets();
        g_rendererB.releaseTargets(); // the compare split's preset side
        overlay::releaseTargets();
        releaseTextures();
        releaseShadow();
        lights::release();
        water::release();
        g_frozenExposure.release();
        g_isSceneV.clear();
        g_frame = Frame{};
        TMVS_LOG("hooks: ResizeBuffers %ux%u", w, h);
    }
    const HRESULT hr = g_resizeBuffers.get<ResizeBuffersFn>(sc)(sc, count, w, h, format, flags);
    if (sc == g_swapChain && FAILED(hr)) TMVS_LOG("hooks: ResizeBuffers failed 0x%08lx", static_cast<unsigned long>(hr));
    return hr;
}

HRESULT STDMETHODCALLTYPE createSwapChainDetour(IDXGIFactory* factory, IUnknown* device, DXGI_SWAP_CHAIN_DESC* desc,
                                                IDXGISwapChain** out) {
    const HRESULT hr = g_createSwapChain.get<CreateSwapChainFn>(factory)(factory, device, desc, out);
    if (SUCCEEDED(hr) && out && *out) onSwapChain(*out);
    return hr;
}

HRESULT STDMETHODCALLTYPE createSwapChainForHwndDetour(IDXGIFactory2* factory, IUnknown* device, HWND hwnd,
                                                       const DXGI_SWAP_CHAIN_DESC1* desc,
                                                       const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fs, IDXGIOutput* output,
                                                       IDXGISwapChain1** out) {
    const HRESULT hr = g_createSwapChainForHwnd.get<CreateSwapChainForHwndFn>(factory)(factory, device, hwnd, desc, fs, output, out);
    if (SUCCEEDED(hr) && out && *out) onSwapChain(*out);
    return hr;
}

void hookFactory(ID3D11Device* device) {
    // The factory the device was made with: the game's own factory is of the same class, so
    // patching this vtable catches its CreateSwapChain too.
    IDXGIDevice* dxgiDevice = nullptr;
    IDXGIAdapter* adapter = nullptr;
    IDXGIFactory* factory = nullptr;
    if (SUCCEEDED(device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgiDevice))) &&
        SUCCEEDED(dxgiDevice->GetAdapter(&adapter)) &&
        SUCCEEDED(adapter->GetParent(__uuidof(IDXGIFactory), reinterpret_cast<void**>(&factory)))) {
        g_createSwapChain.install(factory, kCreateSwapChain, reinterpret_cast<void*>(&createSwapChainDetour));
        IDXGIFactory2* factory2 = nullptr;
        if (SUCCEEDED(factory->QueryInterface(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&factory2)))) {
            g_createSwapChainForHwnd.install(factory2, kCreateSwapChainForHwnd, reinterpret_cast<void*>(&createSwapChainForHwndDetour));
            factory2->Release();
        }
    }
    if (factory) factory->Release();
    if (adapter) adapter->Release();
    if (dxgiDevice) dxgiDevice->Release();
}

} // namespace

Inside::Inside() {
    t_inside++;
}

Inside::~Inside() {
    t_inside--;
}

bool inside() {
    return t_inside != 0;
}

const Stats& stats() {
    return g_stats;
}

Effects* effects() {
    return g_rendererReady ? &g_renderer.effects() : nullptr;
}

const char* autoQualityReduced() {
    return g_autoQuality.reducedCount() ? g_autoQuality.summary() : nullptr;
}

bool videoExport() {
    return videoExporting();
}

void onDevice(ID3D11Device* device) {
    if (!device) return;
    installDeviceHooks(device);
    hookMultithread(device);
    hookFactory(device);
    TMVS_LOG("hooks: device %p hooked (feature level 0x%x)", static_cast<void*>(device), device->GetFeatureLevel());
}

void onSwapChain(IDXGISwapChain* swapChain) {
    if (!swapChain) return;
    g_present.install(swapChain, kPresent, reinterpret_cast<void*>(&presentDetour));
    g_resizeBuffers.install(swapChain, kResizeBuffers, reinterpret_cast<void*>(&resizeBuffersDetour));
    IDXGISwapChain1* sc1 = nullptr;
    if (SUCCEEDED(swapChain->QueryInterface(__uuidof(IDXGISwapChain1), reinterpret_cast<void**>(&sc1)))) {
        g_present1.install(sc1, kPresent1, reinterpret_cast<void*>(&present1Detour));
        sc1->Release();
    }
    TMVS_LOG("hooks: swap chain %p hooked", static_cast<void*>(swapChain));
}

} // namespace hooks
} // namespace tmvs_mp
