#include "plugin.h"
#include "audio.h"
#include "blocklight.h"
#include "capture.h"
#include "capwriter.h"
#include "casters.h"
#include "clips/clips.h"
#include "perflog.h"
#include "config.h"
#include "depth.h"
#include "engine.h"
#include "framecap.h"
#include "gameshaders.h"
#include "gfx.h"
#include "hook.h"
#include "horizon.h"
#include "keys.h"
#include "log.h"
#include "lut.h"
#include "misc/misc.h"
#include "modpack.h"
#include "modules/modules.h"
#include "msaa.h"
#include "shaderpatch.h"
#include "overlay.h"
#include "pipeline.h"
#include "autoquality.h"
#include "blockorder.h"
#include "maincamera.h"
#include "mirrorms.h"
#include "photo.h"
#include "planeread.h"
#include "perfcpu.h"
#include "readback.h"
#include "proxy.h"
#include "selflit.h"
#include "thumbnails.h"
#include "tracer.h"
#include "videofile.h"
#include "soundcapture.h"
#include "videoencoder.h"
#include "tm_shaders_version.h"
#include <d3dcompiler.h>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <d3d9.h>
#include <psapi.h> // K32EnumProcessModules (the log when no game device turns up)
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <numeric>
#include <thread>
#include <utility>
#include <vector>

namespace tmshaders {
namespace plugin {
namespace {

HMODULE g_module = nullptr;
std::wstring g_moduleDir;
bool g_moduleIsD3d9 = false; // loaded as the game folder's d3d9.dll

// Which product this copy is, for the log and the other copy's (claimInstance).
const char* ownKind() {
    if (modules::hosted()) return "Horizon modules (tmvs-core.dll)";
    return g_moduleIsD3d9 ? "standalone (d3d9.dll)" : "standalone (ModLoader)";
}
IDirect3DDevice9* g_device = nullptr;
unsigned g_frame = 0;
int g_cameraIndex = 0;
LARGE_INTEGER g_startTime{};
LARGE_INTEGER g_frequency{};

// Development automation, read from <Documents>\TrackMania\TMVS\dev.ini [dev].
// Times are seconds since the plugin started.
struct DevOptions {
    float traceAt = 0.0f;        // write a frame trace (0 = off)
    int traceVideoFrame = 0;     // trace the video export's n-th frame on its clock (0 = off)
    float captureAt = 0.0f;      // start writing .tmcap captures (0 = off)
    float captureInterval = 2.0f;
    int captureCount = 1;
    bool fakeBlockRank = false;  // "FakeBlockRank=1": OverlapFix takes a rank from the vertex buffer's address (0..7) instead of blockorder, to test the bias without the engine side
    float exitAt = 0.0f;         // terminate the game (0 = off)
    float hardExitAt = 0.0f;     // terminate even if no gameplay camera appeared (absolute time)
    float vrLensSign = 1.0f;       // "VrLensSign=-1" flips the side the drops shift if they look farther than the car
    int vrProfiling = 0;         // "VrProfiling=1": keep the GPU timestamp queries on while a VR mod draws the eyes (they cost frame time there)
    int waterSplashTest = 0;     // "WaterSplashTest=1": every 8 s a car that isn't there enters the water 12 m ahead of the camera (24 m/s, 40 degrees); 2: it drives through, 3: it drips after coming out (WaterSplash on, a map with water)
    // "Keys=4:13,7:a13,9:min,12:restore": post VK 13 at 4 s, Alt+Enter at 7 s, minimize / restore.
    // Photo mode: "photomode" (like F6), "photo" / "photohires" (like F12 / Shift+F12 in it).
    std::vector<std::pair<float, std::wstring>> keys;
    std::vector<std::pair<float, std::wstring>> sceneKeys; // "SceneKeys=": the same, timed from the first gameplay frame
    std::wstring shaderDir;      // load shaders from here (hot reload with F9)
} g_dev;
float g_nextCaptureAt = 0.0f;
float g_sceneStart = -1.0f; // first frame with a gameplay camera (near plane < 1 m)
size_t g_nextKey = 0;
size_t g_nextSceneKey = 0;

// Main-camera state for the frame being rendered.
struct SceneState {
    bool inMainCamera = false;
    bool haveView = false;
    bool haveProjection = false;
    float view[16] = {};
    float projection[16] = {};
    float lightDirection[3] = {};
    float lightColor[3] = {1.0f, 1.0f, 1.0f};
    bool haveLight = false;
    // Replay camera blends render two main cameras per frame (one into a texture that is
    // blended over the other). Both get the shaders, or the blend shows a "ghost" of the
    // unprocessed image.
    int processedCount = 0;                  // main cameras processed this frame
    IDirect3DSurface9* processedTarget = nullptr; // identity only, not referenced
    int lastFrameCount = 0;
    bool loggedMultiCamera = false;
    // The matrices the engine computed for this main camera before it began
    // (engine::cameraMatrices), for the video export's samples.
    float engineView[16] = {};
    float engineProjection[16] = {};
    bool haveEngine = false;
    int mainRenders = 0;  // main camera renders this frame (shaded or not)
    int otherRenders = 0; // other cameras into a target of the video's size this frame (export only)
} g_scene;
float g_depthUlp = 1.0f / 16777216.0f; // step of the main camera's depth buffer (OverlapFix), set at its begin

bool g_captureRequested = false;
bool g_capturePending = false; // F12 pressed, taken when the writer is free (g_captureRequested)
// F12 with the material masks on: the next main camera tags every depth-writing draw with
// its material's own id (1..255) instead of its class, and that frame is captured with the
// ids (capture_NNN.mat): which material drew each pixel, by name.
bool g_idFrame = false;
struct IdMaterial {
    const void* shader;
    int draws;
    bool depthWrite; // tagged in the stencil (else: drawn without depth writes, no pixels)
    bool additive;   // one-one blending (glows, headlight pools)
};
std::vector<IdMaterial> g_idMaterials; // id = index + 1
int g_capturesWritten = 0;
Pipeline g_pipeline;
AutoQuality g_autoQuality;
bool g_shadedThisFrame = false;
bool g_ownSky = false;            // the last shaded frame had the mod's own sky or clouds (Pipeline::replacesGameClouds)
int g_ownSkyAge = 0;              // frames begun since it
bool g_gameplayThisFrame = false; // a gameplay camera (not a menu background) was shaded
bool g_gameplayLastFrame = false; // and in the frame before (at the next frame's start)
float g_jitterUV[2] = {};         // TAA jitter of this frame (uv shift of the image)
bool g_lastFrameShaded = false;   // the frame before was shaded (TAA ran): only then the next one is jittered
bool g_cameraThisFrame = false;   // a game camera began this frame
char g_unshadedWhy[192] = "";     // why this frame's main camera wasn't shaded (empty: none drew into the screen)
UINT g_frameWidth = 0, g_frameHeight = 0;
bool g_pipelineFailed = false; // don't retry a failed compile every frame; F9 retries
gfx::Target g_sceneCopy;
// Photo mode's compare split with a preset on the other side: that look from a pipeline of its
// own. Its TAA, exposure, bounce light, focus and sky history stay its own: one pipeline's
// history shared by two looks would blend each into the other. Only while it is shown (it
// doubles the effects' cost and memory).
Pipeline g_pipelineB;
bool g_pipelineBFailed = false;
gfx::Target g_splitOut;  // the preset's side, the whole frame
float g_casterSun[3] = {}; // the light the caster maps were drawn for this frame (side A)
bool g_casterSunSet = false;
// A camera that draws into part of the screen (the MediaTracker editor's 3D view between its
// panels): its depth and the shaded image, the size of that part.
gfx::Target g_partDepth;
// WaterClarity: the floor under the game's water, copied just before its first water draw (waterBeforeDraw):
gfx::Target g_waterFloorDepth;  // R32F, the raw depth as the game's
gfx::Target g_waterFloorColour; // the game's target's format
bool g_waterFloorValid = false; // copied in this main camera (cleared at its begin)
bool g_waterFloorTried = false; // tried in this main camera (one try)
gfx::Target g_partOut;
// GameHdr's float scene and its added light cut to that part, so the part is shaded from the
// game's float image like a full-screen camera (EngineLights). Without them the replay after a
// race (its 3D view is such a part, between the menu's bars) fell back to the 8-bit guesses:
// under Real night A01's replay came out lit golden while the race was at night (capture_125).
gfx::Target g_partHdr;
gfx::Target g_partAdded;
// The game's colour clears of this frame that reached the top and the bottom row of their
// target (only compared, never used): rows it cleared itself are no leftovers (see fillBars).
struct ClearedRows {
    IDirect3DSurface9* target = nullptr;
    unsigned frame = ~0u;
    // What the log needs to tell a real clear from a wrong guess: the rows it covered (viewport,
    // rects and scissor rect), its colour, the scissor test.
    LONG top = 0, bottom = 0;
    D3DCOLOR color = 0;
    DWORD rects = 0;
    bool scissor = false;
};
ClearedRows g_clearedTop, g_clearedBottom;
// GameHdr: the main camera draws into a float target instead of the game's 8-bit one, so the
// light the game computes above 1.0 isn't cut (captures for working out the tone curve). At
// the camera's end it is resolved into the game's target, cut to 0..1 (the 8-bit copy the
// guesses, the HUD and the photo split use); the lighting pass takes the float image itself.
gfx::Target g_hdrScene;
IDirect3DSurface9* g_hdrGame = nullptr;     // the game's target while the float one stands in (AddRef'd)
IDirect3DSurface9* g_hdrLastGame = nullptr; // the same after the camera (not held): handed back if the game binds the float one
bool g_hdrValid = false;                    // g_hdrScene holds this main camera's image
int g_hdrSupported = -1;                    // float render target with blending: -1 not checked yet
// The light the game adds on top: its one-one blended draws (TAdd glows over whole blocks, the
// lamps' halos, headlight pools) go into a float target of their own during the camera, and it
// is added back into g_hdrScene at the end (addition doesn't care about order: the image stays
// the same). What remains is pixel-exact: where a glow's quad adds nothing, it is 0 (the stencil
// bit marked the whole quad). The lighting pass can take light sources from it instead of
// guessing them in the image.
gfx::Target g_hdrAdded;
bool g_hdrAddedActive = false; // cleared at this camera's start, takes the additive draws
bool g_hdrAddedBound = false;  // the render target during the current (additive) draw
bool g_hdrAddedValid = false;  // holds the last main camera's added light
bool g_castersOn = false;      // CasterShadows this frame: the main camera's meshes are recorded (casters.cpp)
bool g_casterAlphaTest = false; // CasterAlphaTest this frame: the alpha-tested ones too
// GameGBuffer: the game's patched pixel shaders (gameshaders.h) also write the world normal and the
// distance from the eye of what they draw into COLOR1. During the main camera this target is the
// second render target for exactly those draws: opaque ones (depth writes, no blending: the blend
// would act on the normals too) into the float scene. Every other draw (other shaders, glows, the
// game's effect passes) finds no second target bound. The game's clears and target switches unbind
// it first (a Clear would wipe it). Cleared to 0 (no normal) at the camera's start; the pipeline takes
// a normal only where its distance matches the depth buffer, so a surface drawn later by a shader
// without normals (a road over a block) keeps the normal from the depth.
gfx::Target g_gbuf;            // A16B16G16R16F: world normal, distance from the eye (0: none)
bool g_gbufActive = false;     // this main camera: cleared, takes the patched opaque draws
bool g_gbufBound = false;      // bound as render target 1 right now
bool g_gbufValid = false;      // holds the last main camera's normals
bool g_gameMrt = false;        // the game binds a second target itself: hands off
int g_mrtSupported = -1;       // two render targets at once: -1 not checked yet
int g_mrtCount = 0;            // how many at once (GameLight needs three)
// GameLight: the light the patched shaders lit each surface with (COLOR2), the third target for
// the same draws as the normals (every shader patched for it writes both; it is bound after the
// normal target and unbound before it, so the targets never leave a gap). Its own distance in w:
// the pipeline takes the light only where it belongs to the surface the depth shows.
gfx::Target g_gbufLight;       // A16B16G16R16F: light rgb, distance from the eye (0: none)
bool g_gbufLightActive = false; // this main camera: cleared, takes the light of the patched draws
bool g_gbufLightBound = false; // bound as render target 2 right now
bool g_gbufLightValid = false; // holds the last main camera's light
// The last main camera's opaque draws (depth writes, no blending), for the log.
struct GBufferDraws {
    unsigned opaque = 0, written = 0, otherShader = 0, noShader = 0, otherTarget = 0, binds = 0, light = 0;
} g_gbufDraws, g_gbufCounting;
// MSAA (AntiAliasing On, src/msaa.h): the main camera draws into multisampled stand-ins of g_hdrScene,
// g_hdrAdded and the depth buffer, resolved into g_hdrScene and g_hdrAdded at its end. Every draw that
// writes depth or stencil is drawn again into the readable depth (the INTZ texture the camera began
// with), so the effects read the same depth and stencil as without MSAA.
struct MsaaCamera {
    bool active = false;                // during this main camera
    bool resolved = false;              // this camera's image came from the multisampled targets (no SMAA after it)
    IDirect3DSurface9* depth = nullptr; // the readable depth the camera began with (not held)
    msaa::DepthCopy copy;               // the draw being copied into it
    bool alphaToCoverage = false;       // MSAAAlphaToCoverage for this camera
    bool atocSet = false;               // set for the draw being made
    unsigned draws = 0, copies = 0, atocDraws = 0, resolvedCopies = 0; // this camera
    // Opaque draws with their depth writes off (this camera): the player's car's, copied with depth
    // writes on (carForced), and every other one, counted only (opaqueNoWrite).
    unsigned carForced = 0, opaqueNoWrite = 0;
    unsigned padForced = 0;             // booster pads without depth writes, copied with them on
    double copyCpuMs = 0.0;
    LARGE_INTEGER copyStart{};
    float clearZ = 1.0f;                // the game's last depth clear
    bool gameMrt = false;               // the game drew into a second target during it: MSAA off from then on
    UINT failedWidth = 0, failedHeight = 0; // the targets could not be made at this size (tried again at another)
} g_msaa;

// The targets the main camera draws into in place of the game's: multisampled during an MSAA camera.
IDirect3DSurface9* sceneTarget() {
    return g_msaa.active ? msaa::targets().scene : g_hdrScene.surface;
}
IDirect3DSurface9* addedTarget() {
    return g_msaa.active ? msaa::targets().added : g_hdrAdded.surface;
}
bool multisampledTarget(IDirect3DSurface9* surface) {
    const msaa::Targets& t = msaa::targets();
    return surface && (surface == t.scene || surface == t.added);
}

// During an MSAA camera the depth-stencil follows render target 0: the multisampled one with a
// multisampled target, the readable one with any other (the game's own passes in the camera: Stadium's
// depth and shadow mask by day draw into single-sample targets with it).
void msaaMatchDepth(IDirect3DSurface9* target) {
    if (!g_msaa.active || !g_device) return;
    IDirect3DSurface9* ds = nullptr;
    g_device->GetDepthStencilSurface(&ds);
    if (ds) ds->Release();
    const msaa::Targets& t = msaa::targets();
    const bool multisampled = multisampledTarget(target);
    hook::InternalScope internal;
    if (multisampled && ds == g_msaa.depth) g_device->SetDepthStencilSurface(t.depth);
    else if (!multisampled && ds == t.depth) g_device->SetDepthStencilSurface(g_msaa.depth);
}

void msaaAlphaToCoverageOff(IDirect3DDevice9* device) {
    if (!g_msaa.atocSet) return;
    device->SetRenderState(D3DRS_ADAPTIVETESS_Y, D3DFMT_UNKNOWN);
    g_msaa.atocSet = false;
}

void coverageAfterDraw(IDirect3DDevice9* device); // coverage mips (below): the game's texture back

// A camera left open at the Present (its end never came): the readable depth bound again.
void msaaAbandon(IDirect3DDevice9* device) {
    if (!g_msaa.active || !device) return;
    hook::InternalScope internal;
    msaaAlphaToCoverageOff(device);
    coverageAfterDraw(device);
    IDirect3DSurface9* ds = nullptr;
    device->GetDepthStencilSurface(&ds);
    if (ds) ds->Release();
    if (ds && ds == msaa::targets().depth) device->SetDepthStencilSurface(g_msaa.depth);
    g_msaa.active = false;
}

float seconds() {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return static_cast<float>(static_cast<double>(now.QuadPart - g_startTime.QuadPart) / static_cast<double>(g_frequency.QuadPart));
}

// The game's video export (engine::videoExport), with VideoExportBest on; looked at once per
// frame. Its clock runs at a fixed step: a frame of the video may take seconds to render, and
// on the real clock the exposure adapted, the focus pulled, rain fell and the clouds drifted
// that much faster in the video (and unevenly: as fast as each frame happened to render).
// While it steps, the effects run on the video's clock: one step per rendered frame. Without
// an export it is the real clock; after one it goes on from where the video ended (no jump).
bool g_exporting = false;
engine::VideoExport g_export;
double g_videoClock = -1.0;  // >= 0: the export's clock (s), while it runs at a fixed step
float g_clockOffset = 0.0f;  // added to the real clock after an export (0 until the first one)
struct ExportStats {
    unsigned frames = 0;      // rendered frames of the export
    unsigned stepped = 0;     // of them on the video's clock
    unsigned before = 0;      // before it stepped (its dialog, the first frame)
    unsigned after = 0;       // after it stepped: the game plays the clip again in real time for its sound, or (sound mixed) closes the file
    bool soundMixed = false;  // the sound was mixed with the frames: no sound pass after them
    double clockStart = 0.0;  // the effects' clock at its start
    double gameStart = 0.0;   // the game's clock at its start
    double clockEnd = 0.0, gameEnd = 0.0; // both at its last stepped frame
    // Over the frames on the video's clock only (the sound pass renders one camera a frame).
    int samplesSeen = 0;      // most main cameras shaded in one frame
    int samplesLeast = -1;    // fewest
    int rendersSeen = 0;      // most main camera renders in one frame
    int othersSeen = 0;       // most other cameras into a target of the video's size in one frame
    unsigned engineMatrices = 0; // main cameras shaded with the engine's matrices
    unsigned noneSet = 0;        // of them with no view or projection set within the camera
    unsigned floatCopies = 0;    // copied from a float target
    D3DFORMAT targetFormat = D3DFMT_UNKNOWN; // the last shaded target
    UINT targetWidth = 0, targetHeight = 0;
} g_exportStats;
bool g_frameStepped = false; // the frame being rendered is on the video's clock

// The video export's own frames (VideoOwnFrames, src/videofile.h). Every sample of a video frame
// (the game's supersamples inside one engine frame, or the sub-frames of its motion blur, one per
// engine frame) is lit by the pipeline and added to a float sum; the frame's last sample grades
// the average into `frame` and converts it into the encoder's planes on the GPU. The game's next
// write of a video frame hands those planes to the encoder (ownDeliver), so the video has exactly
// the game's frames and stays in sync with its sound. The game's own target only gets the last
// finished frame, as the preview on screen. The planes reach the encoder a write or two later
// (PlaneReadback: the read-back no longer waits for the GPU), in order; before the game's own
// image goes in, and when the frames on the video's clock end, the ones on their way go first.
struct OwnExport {
    int framesSinceWrite = 0;  // sub-frame mode: frames on the video's clock since the game's last write
    int subIndex = 0;          // this frame's sub-frame within its video frame
    int lensSamples = 0;       // samples over the lens this video frame (accumulation depth of field), 0 = none
    float lensFocus = 0.0f;    // the auto focus's distance (m), read back with each frame handed over
    bool lensSet = false;      // the engine has a lens offset set
    unsigned videoFrame = 0;   // frames finished (turns the lens pattern between frames)
    bool fresh = false;        // a finished frame waits in the planes for the game's write
    bool haveFrame = false;    // a frame was finished in this export
    bool tenBit = false;       // the planes hold P010
    int tenBitOk = -1;         // 16-bit unorm targets (P010 planes): -1 not asked yet
    gfx::Target frame;         // the finished frame (float, the shaded size)
    gfx::Target luma, chroma;  // its planes
    PlaneReadback read;        // their way into system memory (lives through a device reset)
    // For the log: frames finished, handed over (fresh), handed over again (no new one since the
    // game's last write), finished and replaced before a write, sub-frames past the shutter,
    // samples summed, handed over but lost on the way (a failed lock, the encoder gone); the time
    // the game spent handing frames over and the time between two finished frames.
    unsigned finished = 0, delivered = 0, repeated = 0, dropped = 0, skipped = 0, samples = 0, lensFrames = 0, lost = 0;
    double readMs = 0.0, betweenMs = 0.0;
    LARGE_INTEGER lastFinish{};
} g_own;

// A device reset takes the render targets (and the read-back's queries); the frames on their way
// stay in system memory. The export's end takes everything.
void releaseOwnExport(bool exportOver) {
    g_own.frame.destroy();
    g_own.luma.destroy();
    g_own.chroma.destroy();
    g_own.read.releaseQueries();
    if (exportOver) {
        if (g_own.read.pending() > 0) {
            g_own.lost += static_cast<unsigned>(g_own.read.pending());
            TMVS_LOG("video export: %d of the mod's frames were still on their way to the encoder when it ended: lost", g_own.read.pending());
        }
        g_own.read.release();
    }
    g_own.fresh = false;
    g_own.haveFrame = false;
}

// What this sample of the export does for the mod's own frame (Pipeline::Inputs::accumulate).
struct OwnSample {
    int accumulate = 0;  // 0 not the mod's frame, 1 summed, 2 summed and the frame finished
    bool first = false;  // the video frame's first sample
    bool skip = false;   // a sub-frame past the shutter: nothing to do
    int index = 0;       // which sample of the frame
    int count = 1;       // samples summed per frame
};
OwnSample ownSample(int sampleIndex, bool part) {
    OwnSample o;
    const Settings& s = Config::get().settings;
    videofile::OwnFormat format;
    if (!g_exporting || !g_frameStepped || part || !s.enabled || !s.videoOwnFrames || !videofile::ownFormat(format)) return o;
    if (g_export.samplesPerFrame > 1) {
        // The supersamples, all in this engine frame.
        o.count = g_export.samplesPerFrame;
        o.index = std::min(sampleIndex, o.count - 1);
        o.first = sampleIndex == 0;
        o.accumulate = sampleIndex >= o.count - 1 ? 2 : 1;
    } else if (g_export.subFrames && g_export.samplesPerVideoFrame > 1) {
        // The motion blur's sub-frames, one per engine frame; the shutter keeps the first part of
        // the frame's time (180 degrees: half of them) and the rest is skipped.
        const int n = g_export.samplesPerVideoFrame;
        const int shutter = std::clamp(static_cast<int>(lroundf(n * s.videoShutter / 360.0f)), 1, n);
        o.index = g_own.subIndex % n;
        o.count = shutter;
        if (o.index >= shutter) {
            o.skip = true;
            return o;
        }
        o.first = o.index == 0;
        o.accumulate = o.index == shutter - 1 ? 2 : 1;
    } else {
        o.first = true;
        o.accumulate = 2;
    }
    return o;
}

// The finished frame (or the last one) onto the game's target: the preview on screen.
void showOwnFrame(IDirect3DDevice9* device, IDirect3DSurface9* target, UINT width, UINT height) {
    if (!g_own.haveFrame || !g_own.frame.valid() || g_own.frame.width != width || g_own.frame.height != height) return;
    const RECT all = {0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
    videofile::OwnFormat format;
    if (videofile::ownFormat(format) && format.hdrWhite > 0.0f) {
        g_pipeline.showLinear(device, g_own.frame.texture, target, all);
    } else {
        g_pipeline.resolveScene(device, g_own.frame.texture, target, all);
    }
}

// Horizon's widgets in a video frame (horizon::drawWidgets) into `target` of width x height, into its part crop (uv: x, y,
// w, h), at the video's clock (ms since the export started).
void drawHorizonWidgets(IDirect3DDevice9* device, IDirect3DSurface9* target, UINT width, UINT height, const float crop[4]) {
    const int x = static_cast<int>(std::lround(crop[0] * static_cast<float>(width)));
    const int y = static_cast<int>(std::lround(crop[1] * static_cast<float>(height)));
    const int w = static_cast<int>(std::lround(crop[2] * static_cast<float>(width)));
    const int h = static_cast<int>(std::lround(crop[3] * static_cast<float>(height)));
    const double clock = g_videoClock >= 0.0 ? g_videoClock - g_exportStats.clockStart : -1.0;
    hook::InternalScope internal; // the host's device calls are not the game's
    horizon::drawWidgets(device, target, x, y, std::min(w, static_cast<int>(width) - x), std::min(h, static_cast<int>(height) - y), horizon::kVideoFrame,
                         clock >= 0.0 ? static_cast<int>(clock * 1000.0 + 0.5) : -1);
}

// The frame's last sample is shaded into g_own.frame: preview, then the encoder's planes.
void finishOwnFrame(IDirect3DDevice9* device, IDirect3DSurface9* target, UINT width, UINT height) {
    videofile::OwnFormat format;
    if (!videofile::ownFormat(format)) return;
    if (g_own.tenBitOk < 0) g_own.tenBitOk = Pipeline::tenBitPlanesSupported(device) ? 1 : 0;
    // P010 wanted but no 16-bit target: NV12 planes, the encoder takes those too.
    const bool tenBit = format.tenBit && g_own.tenBitOk == 1;
    // The Misc page's minimap: only here, in the video's frames.
    misc::drawIntoVideo(device, g_own.frame.surface, g_own.frame.width, g_own.frame.height, format.crop,
                        g_export.fps > 0.0f ? 1.0f / g_export.fps : 0.0f);
    // Horizon's widgets chosen for videos (Input Display, the run widgets ...), drawn by the host into the part the video
    // shows, at the video's clock.
    drawHorizonWidgets(device, g_own.frame.surface, g_own.frame.width, g_own.frame.height, format.crop);
    // Half a step of dither: enough to break the bands of a dark sky, while a full step of noise
    // on every pixel cost the encoder bits everywhere.
    if (!g_pipeline.exportPlanes(device, g_own.frame.texture, static_cast<UINT>(format.width), static_cast<UINT>(format.height), format.crop, tenBit,
                                 0.5f, tenBit ? format.hdrWhite : 0.0f, g_own.luma, g_own.chroma)) {
        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            TMVS_LOG("video export: the frame's planes could not be made (%dx%d): the game's image goes in", format.width, format.height);
        }
        return;
    }
    if (g_own.fresh) g_own.dropped++;
    g_own.fresh = true;
    g_own.tenBit = tenBit;
    g_own.finished++;
    g_own.videoFrame++;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (g_own.haveFrame) g_own.betweenMs += static_cast<double>(now.QuadPart - g_own.lastFinish.QuadPart) * 1000.0 / static_cast<double>(g_frequency.QuadPart);
    g_own.lastFinish = now;
    g_own.haveFrame = true;
    showOwnFrame(device, target, width, height);
}

// The oldest frame on its way back into the encoder (waits for its copy if need be). Every frame
// handed over comes out here exactly once, so the video keeps the game's frame count.
void ownSubmitOldest(venc::Encoder& encoder, const videofile::OwnFormat& format) {
    bool copied = false;
    const bool locked = g_own.read.pop([&](const PlaneReadback::Frame& frame) {
        if (static_cast<int>(frame.width) * 4 != format.width || static_cast<int>(frame.height) != format.height) return;
        uint8_t* out = encoder.acquire(frame.tenBit ? venc::Pixels::P010 : venc::Pixels::NV12);
        if (!out) return;
        PlaneReadback::pack(frame, out);
        encoder.submit();
        copied = true;
        // The auto focus for a coming frame's lens (copied back with these planes).
        if (frame.focus > 0.0f) g_own.lensFocus = frame.focus;
    });
    if (!copied) {
        if (g_own.lost++ == 0)
            TMVS_LOG("video export: one of the mod's frames was lost on its way to the encoder (%s)",
                     locked ? "the encoder took no frame, or the size changed" : "its system memory copy could not be locked");
    }
}

// Every frame on its way, in order (before the game's own image goes in, and at the end).
void ownFlush(venc::Encoder& encoder, const videofile::OwnFormat& format) {
    while (g_own.read.pending() > 0) ownSubmitOldest(encoder, format);
}

// The planes finished last start their way back (or the frame queued last once more).
bool ownQueue(venc::Encoder& encoder, const videofile::OwnFormat& format) {
    IDirect3DDevice9* device = g_device;
    if (!device || !g_own.haveFrame || !g_own.luma.valid() || !g_own.chroma.valid()) return false;
    if (static_cast<int>(g_own.luma.width) * 4 != format.width || static_cast<int>(g_own.luma.height) != format.height) return false;
    if (g_own.fresh) {
        // Every slot taken: the oldest goes in first (the GPU is a frame or more past it).
        while (!g_own.read.canQueue() && g_own.read.pending() > 0) ownSubmitOldest(encoder, format);
        if (!g_own.read.queue(device, g_own.luma, g_own.chroma, g_pipeline.focusTarget(), g_own.tenBit)) return false;
    } else if (!g_own.read.queueAgain()) {
        return false;
    }
    (g_own.fresh ? g_own.delivered : g_own.repeated)++;
    g_own.fresh = false;
    return true;
}

// videofile: the game writes a video frame; the planes finished last go to the encoder. They are
// copied to system memory without waiting, and the frames whose copies are done (normally the
// one before) go into the encoder. False: the game's image goes in, after every frame on its way.
bool ownDeliver(venc::Encoder& encoder, const videofile::OwnFormat& format) {
    LARGE_INTEGER start, end;
    QueryPerformanceCounter(&start);
    const bool queued = ownQueue(encoder, format);
    if (queued) {
        while (g_own.read.pending() > 0 && g_own.read.oldestDone()) ownSubmitOldest(encoder, format);
    } else {
        ownFlush(encoder, format);
    }
    QueryPerformanceCounter(&end);
    g_own.readMs += static_cast<double>(end.QuadPart - start.QuadPart) * 1000.0 / static_cast<double>(g_frequency.QuadPart);
    return queued;
}

// videofile: the export's file closes, or the frames on the video's clock ended.
void ownFlushAll(venc::Encoder& encoder, const videofile::OwnFormat& format) {
    if (g_own.read.pending() <= 0) return;
    LARGE_INTEGER start, end;
    QueryPerformanceCounter(&start);
    ownFlush(encoder, format);
    QueryPerformanceCounter(&end);
    g_own.readMs += static_cast<double>(end.QuadPart - start.QuadPart) * 1000.0 / static_cast<double>(g_frequency.QuadPart);
}

// videofile: will ownDeliver have a frame for the game's coming write? (Its own checks, before
// the read-backs; then the game needn't read its image back.)
bool ownReady(const videofile::OwnFormat& format) {
    return g_device && g_own.haveFrame && g_own.luma.valid() && g_own.chroma.valid() && static_cast<int>(g_own.luma.width) * 4 == format.width &&
           static_cast<int>(g_own.luma.height) == format.height;
}

// videofile: the game wrote a video frame; the next sub-frame starts the next one.
void ownWritten() {
    g_own.framesSinceWrite = 0;
}

// Accumulation depth of field: each sample of a video frame sees the scene from another point of
// the lens (a disc in the camera's plane), sheared so the focus plane stays put: what is out of
// focus lands somewhere else in each sample and the sum blurs it, with the lens's own bokeh and no
// halos at edges. With few samples the copies would stay apart: 16 at least, else the usual blur.
// The engine makes a camera's projection before the camera begins, so the offsets go to it as a
// table at the start of each video frame (engine::setLensSamples), indexed by the game's own
// sample number (docs/engine-video-export.md). Called once a frame, after updateVideoExport.
void updateLens() {
    const Settings& s = Config::get().settings;
    const OwnSample sample = ownSample(0, false); // supersampling: this frame starts a video frame
    const auto off = [] {
        if (g_own.lensSet) engine::setLensSamples(nullptr, 0, 0.0f);
        g_own.lensSet = false;
        g_own.lensSamples = 0;
    };
    if (sample.accumulate == 0 && !sample.skip) {
        off();
        return;
    }
    if (!sample.first) return; // the video frame's table is set
    const float focus = s.focusDistance > 0.0f ? s.focusDistance : g_own.lensFocus;
    const float p11 = g_scene.haveEngine ? g_scene.engineProjection[5] : 0.0f;
    if (!s.videoLensDof || s.depthOfField <= 0.0f || sample.count < 16 || focus <= 0.1f || p11 <= 0.0f) {
        off();
        return;
    }
    // The lens's radius: a point at infinity blurs as far as the usual depth of field takes it
    // (circleOfConfusion in the shader: BokehSize px at 1080p, times DepthOfField x 2.5 up to 1).
    // Its image moves P11 a / F in NDC, half the screen's height per unit.
    const float blurPx = std::min(s.depthOfField * 2.5f, 1.0f) * s.bokehSize;
    const float radius = blurPx / 1080.0f * 2.0f * focus / p11;
    // One entry per sample of the game's video frame; the ones past the shutter are never summed.
    // The game's sub-pixel raster runs column by column: the k-th sample takes the lens point
    // k x stride (a stride coprime to the count), so lens and raster don't move in step. The points
    // lie on a Vogel spiral (even over the disc for any count), turned from frame to frame.
    const int total = std::min(g_export.samplesPerFrame > 1 ? g_export.samplesPerFrame : g_export.samplesPerVideoFrame, 128);
    const int used = std::min(sample.count, total);
    int stride = std::max(1, static_cast<int>(used * 0.618034f));
    while (std::gcd(stride, used) != 1) stride++;
    float table[2 * 128] = {};
    const float turn = static_cast<float>(g_own.videoFrame) * 0.618034f * 6.2831853f;
    for (int j = 0; j < used; j++) {
        const int k = static_cast<int>((static_cast<long long>(j) * stride) % used);
        const float r = radius * sqrtf((k + 0.5f) / used);
        const float angle = k * 2.39996323f + turn;
        table[2 * j] = r * cosf(angle);
        table[2 * j + 1] = r * sinf(angle);
    }
    engine::setLensSamples(table, total, focus);
    g_own.lensSet = true;
    g_own.lensSamples = used;
    g_own.lensFrames++;
}

// The time the effects see (s).
float effectTime() {
    return g_videoClock >= 0.0 ? static_cast<float>(g_videoClock) : seconds() + g_clockOffset;
}

// CPU time the mod's own rendering takes (D3D calls of the pipeline, not the GPU work):
// logged now and then for the first frames, to see whether the CPU side is worth working on.
struct CpuStats {
    double total = 0.0, worst = 0.0;
    unsigned frames = 0;
} g_cpuStats;

// Hangs: a frame the mod held up for long (logged with the time, so a sound glitch or stutter the
// player noticed can be matched to it), and long gaps between two shaded frames in a race (the
// game or the driver stood still: loading is no race).
void logHangs(double ms, double captureMs, bool racing) {
    static int s_logged = 0;
    static float s_last = -1.0f;
    static int s_maps = -1;
    const float now = seconds();
    // A map loaded or closed in between: that wait is the loading screen.
    const int maps = engine::mapLoads() + engine::mapCloses();
    if (maps != s_maps) s_last = -1.0f;
    s_maps = maps;
    if (s_logged < 60) {
        if (ms > 100.0) {
            s_logged++;
            TMVS_LOG("cpu: one frame of the mod took %.0f ms (%.0f ms of it reading back the F12 capture)", ms, captureMs);
        }
        if (racing && s_last >= 0.0f && now - s_last > 0.25f) {
            s_logged++;
            TMVS_LOG("frame: %.0f ms since the last shaded frame in a race", (now - s_last) * 1000.0f);
        }
    }
    s_last = racing ? now : -1.0f;
}

void setUnshadedWhy(const char* why) {
    strncpy_s(g_unshadedWhy, why, _TRUNCATE);
}

// The effects on, game cameras drawing, but no frame shaded for 2 s: logged once per stretch
// with the reason, and when shading starts again. After an alt-tab during a replay the effects
// stayed off whatever F7 did and the log showed nothing (my test, 2026-11-08). Frames without
// any camera (loading screens) don't count.
void trackUnshaded(const Settings& s) {
    static DWORD s_since = 0;
    static int s_frames = 0;
    static bool s_logged = false;
    static int s_lines = 0;
    // Watch-only (the VR mod's default hand-over): no frame is shaded on purpose.
    if (g_shadedThisFrame || !s.enabled || hook::observeOnly()) {
        if (s_logged && g_shadedThisFrame)
            TMVS_LOG("scene: shading again after %.1f s", static_cast<float>(GetTickCount() - s_since) / 1000.0f);
        s_frames = 0;
        s_logged = false;
    } else if (g_cameraThisFrame) {
        if (s_frames++ == 0) s_since = GetTickCount();
        if (!s_logged && GetTickCount() - s_since > 2000 && s_lines < 20) {
            s_logged = true;
            s_lines++;
            TMVS_LOG("scene: effects on, but no frame shaded for %.1f s (%d frames): %s", static_cast<float>(GetTickCount() - s_since) / 1000.0f,
                     s_frames, g_unshadedWhy[0] ? g_unshadedWhy : "no camera drew into the screen (only smaller targets)");
        }
    }
    g_lastFrameShaded = g_shadedThisFrame;
    g_cameraThisFrame = false;
    g_unshadedWhy[0] = '\0';
}

void countPipelineCpu(double ms) {
    perflog::addCpu(ms);
    if (g_cpuStats.frames >= 20000) return;
    g_cpuStats.total += ms;
    g_cpuStats.worst = ms > g_cpuStats.worst ? ms : g_cpuStats.worst;
    if (++g_cpuStats.frames % 2000 == 0) {
        TMVS_LOG("cpu: the mod's rendering takes %.2f ms per shaded frame on the CPU (worst %.1f ms, %u frames)", g_cpuStats.total / g_cpuStats.frames,
                 g_cpuStats.worst, g_cpuStats.frames);
        g_cpuStats.worst = 0.0;
    }
}

float iniFloat(const wchar_t* ini, const wchar_t* key, float fallback) {
    wchar_t value[64] = {};
    if (!GetPrivateProfileStringW(L"dev", key, L"", value, 64, ini)) return fallback;
    return static_cast<float>(_wtof(value));
}

void loadDevOptions() {
    std::wstring path = log::dataDir() + L"\\dev.ini";
    const wchar_t* ini = path.c_str();
    g_dev.traceAt = iniFloat(ini, L"TraceAt", 0.0f);
    g_dev.traceVideoFrame = GetPrivateProfileIntW(L"dev", L"TraceVideoFrame", 0, ini);
    g_dev.captureAt = iniFloat(ini, L"CaptureAt", 0.0f);
    g_dev.captureInterval = iniFloat(ini, L"CaptureInterval", 2.0f);
    g_dev.captureCount = GetPrivateProfileIntW(L"dev", L"CaptureCount", 1, ini);
    g_dev.exitAt = iniFloat(ini, L"ExitAt", 0.0f);
    g_dev.fakeBlockRank = GetPrivateProfileIntW(L"dev", L"FakeBlockRank", 0, ini) != 0;
    g_dev.hardExitAt = iniFloat(ini, L"HardExitAt", 0.0f);
    g_dev.waterSplashTest = GetPrivateProfileIntW(L"dev", L"WaterSplashTest", 0, ini);
    g_dev.vrProfiling = GetPrivateProfileIntW(L"dev", L"VrProfiling", 0, ini);
    g_dev.vrLensSign = iniFloat(ini, L"VrLensSign", 1.0f);
    wchar_t buffer[MAX_PATH] = {};
    GetPrivateProfileStringW(L"dev", L"ShaderDir", L"", buffer, MAX_PATH, ini);
    g_dev.shaderDir = buffer;
    const auto readKeys = [&](const wchar_t* name, std::vector<std::pair<float, std::wstring>>& keys) {
        GetPrivateProfileStringW(L"dev", name, L"", buffer, MAX_PATH, ini);
        for (wchar_t* token = wcstok(buffer, L","); token; token = wcstok(nullptr, L",")) {
            float at = 0.0f;
            wchar_t action[32] = {};
            if (swscanf(token, L"%f:%31ls", &at, action) == 2) keys.emplace_back(at, action);
        }
    };
    readKeys(L"Keys", g_dev.keys);
    readKeys(L"SceneKeys", g_dev.sceneKeys);
    g_nextCaptureAt = g_dev.captureAt;
    engine::forceShadows(GetPrivateProfileIntW(L"dev", L"ForceShadows", -1, ini));
    engine::shaderCensus(GetPrivateProfileIntW(L"dev", L"LogShaders", 0, ini) != 0);
    engine::legacyCensus(GetPrivateProfileIntW(L"dev", L"LegacyCensus", 0, ini) != 0);
}

void runDevAutomation(IDirect3DDevice9* device) {
    // Trace/capture times count from the first gameplay frame, so loading and menus don't matter.
    const float now = seconds();
    const float sceneNow = g_sceneStart >= 0.0f ? now - g_sceneStart : -1.0f;
    if (g_dev.traceAt > 0.0f && sceneNow >= g_dev.traceAt) {
        g_dev.traceAt = 0.0f;
        tracer::arm();
    }
    if (g_dev.captureAt > 0.0f && sceneNow >= g_nextCaptureAt && g_capturesWritten < g_dev.captureCount) {
        g_nextCaptureAt = sceneNow + g_dev.captureInterval;
        g_capturePending = true;
    }
    const std::wstring* action = nullptr;
    if (g_nextKey < g_dev.keys.size() && now >= g_dev.keys[g_nextKey].first) {
        action = &g_dev.keys[g_nextKey++].second;
    } else if (g_nextSceneKey < g_dev.sceneKeys.size() && sceneNow >= g_dev.sceneKeys[g_nextSceneKey].first) {
        action = &g_dev.sceneKeys[g_nextSceneKey++].second;
    }
    if (action) {
        D3DDEVICE_CREATION_PARAMETERS cp{};
        device->GetCreationParameters(&cp);
        HWND window = cp.hFocusWindow;
        if (*action == L"photomode") {
            photo::toggle();
        } else if (*action == L"photo" || *action == L"photohires") {
            photo::request(*action == L"photohires");
        } else if (*action == L"min") {
            ShowWindow(window, SW_MINIMIZE);
        } else if (*action == L"restore") {
            ShowWindow(window, SW_RESTORE);
            SetForegroundWindow(window);
        } else if ((*action)[0] == L'a') {
            const WPARAM vk = static_cast<WPARAM>(_wtoi(action->c_str() + 1));
            PostMessageW(window, WM_SYSKEYDOWN, vk, 1 | (1 << 29));
            PostMessageW(window, WM_SYSKEYUP, vk, 0xE0000001);
        } else {
            const WPARAM vk = static_cast<WPARAM>(_wtoi(action->c_str()));
            PostMessageW(window, WM_KEYDOWN, vk, 1);
            PostMessageW(window, WM_KEYUP, vk, 0xC0000001);
        }
        TMVS_LOG("dev: action %ls", action->c_str());
    }
    if ((g_dev.exitAt > 0.0f && sceneNow >= g_dev.exitAt) || (g_dev.hardExitAt > 0.0f && now >= g_dev.hardExitAt)) {
        TMVS_LOG("dev: ExitAt reached, terminating");
        TerminateProcess(GetCurrentProcess(), 0);
    }
}

void traceMatrix(const char* label, const float* m) {
    tracer::event("    %s [%.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f]", label, m[0], m[1],
                  m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10], m[11], m[12], m[13], m[14], m[15]);
}

// The main 3D camera renders at full back-buffer size with the shadowed depth buffer bound.
// In races that target is the back buffer; with the engine's own camera effects (menus,
// replays) it is an offscreen texture that is composited afterwards.
// TrackMania Sunrise also renders a view into a texture with a depth buffer of its own (512x512
// every frame, before the main camera; most likely its planar water/mirror reflection, not
// confirmed in the engine). On the 2006-engine games (ESWC, Sunrise, Original) such views, and any
// camera smaller than a main camera of the last frames, are not the main camera (maincamera.h).
// Forever keeps the rule as it was.
maincamera::SizeHistory g_mainSizes;

bool waterMirrorTarget(IDirect3DSurface9* rt); // SharpWaterMirror (below)
bool waterRefractionTarget(IDirect3DSurface9* rt); // ... the pool floor's
UINT waterMirrorSwappedSide();                 // ... the bigger texture's side while it is in the game's slot, else 0
void mirrorLogOnce(unsigned bit, const char* text);

bool isMainTarget(IDirect3DDevice9* device, IDirect3DSurface9* rt) {
    if (!rt) return false;
    // The sea's mirror made bigger is square and may get a depth buffer of its own size from the game
    // (a driver without depth buffers larger than the target): never the main camera.
    if (waterMirrorTarget(rt) || waterRefractionTarget(rt)) return false;
    IDirect3DSurface9* ds = nullptr;
    device->GetDepthStencilSurface(&ds);
    IDirect3DTexture9* readable = depth::textureFor(ds);
    D3DSURFACE_DESC rtDesc{}, depthDesc{};
    if (ds) {
        ds->GetDesc(&depthDesc);
        ds->Release();
    }
    if (!readable) return false;
    rt->GetDesc(&rtDesc);
    maincamera::Target t;
    t.width = rtDesc.Width;
    t.height = rtDesc.Height;
    t.depthWidth = depthDesc.Width;
    t.depthHeight = depthDesc.Height;
    t.depthReadable = true;
    t.depthIsScreens = ds != nullptr && ds == depth::surface();
    if (!maincamera::sameSizeAsDepth(t)) return false;
    // Forever, and the VR mod's eyes (its own targets, its own switching: processScene): as before.
    if (!engine::legacy() || hook::eyeProvider()) return true;
    // The size the views are measured against: the screen, or the video export's frame while it runs.
    // The export starting, ending or changing its size sets the main camera's size anew.
    static bool s_exporting = false;
    static int s_exportWidth = 0, s_exportHeight = 0;
    if (g_exporting != s_exporting || (g_exporting && (g_export.width != s_exportWidth || g_export.height != s_exportHeight))) {
        s_exporting = g_exporting;
        s_exportWidth = g_export.width;
        s_exportHeight = g_export.height;
        g_mainSizes.reset();
    }
    UINT refWidth = 0, refHeight = 0;
    if (g_exporting && g_export.width > 0 && g_export.height > 0) {
        refWidth = static_cast<UINT>(g_export.width);
        refHeight = static_cast<UINT>(g_export.height);
    } else if (IDirect3DSurface9* screen = depth::surface()) {
        D3DSURFACE_DESC screenDesc{};
        if (SUCCEEDED(screen->GetDesc(&screenDesc))) {
            refWidth = screenDesc.Width;
            refHeight = screenDesc.Height;
        }
    }
    const bool view = maincamera::isTextureView(t, refWidth, refHeight);
    // The export's frames are its own (sub-frames, the sound pass): only the views stay out there.
    const bool smaller = !view && !g_exporting && !g_mainSizes.accept(t.width, t.height, g_frame);
    if (!view && !smaller) return true;
    // Each kind once (a handful of lines: the views keep their size for the map).
    static std::vector<std::array<UINT, 3>> s_logged;
    const std::array<UINT, 3> kind = {t.width, t.height, view ? 1u : 0u};
    if (s_logged.size() < 8 && std::find(s_logged.begin(), s_logged.end(), kind) == s_logged.end()) {
        s_logged.push_back(kind);
        if (view)
            TMVS_LOG("scene: a camera into %ux%u with a depth buffer of its own is a view into a texture (smaller than the %ux%u %s), "
                     "not the main camera: left as the game draws it",
                     t.width, t.height, refWidth, refHeight, g_exporting ? "video frame" : "screen");
        else
            TMVS_LOG("scene: a camera into %ux%u right after one into %ux%u: the smaller one is not the main camera (the effects stay "
                     "at %ux%u instead of making their targets again for each)",
                     t.width, t.height, g_mainSizes.width(), g_mainSizes.height(), g_mainSizes.width(), g_mainSizes.height());
    }
    return false;
}

// World-space direction towards the sun: the look's own (SunElevation) or the game's light.
bool sunDirection(const Settings& s, float out[3]) {
    if (s.sunElevationOverride >= 0.0f) {
        const float el = s.sunElevationOverride * 3.14159265f / 180.0f;
        float az = s.sunAzimuthOverride * 3.14159265f / 180.0f;
        // Below 0 (Golden Hour): the game's light's compass direction, so our shadows fall the way its baked
        // ones do; without a game light 0 as before.
        if (s.sunAzimuthOverride < 0.0f) {
            az = 0.0f;
            if (g_scene.haveLight) {
                const float x = -g_scene.lightDirection[0], z = -g_scene.lightDirection[2];
                if (x * x + z * z > 1e-8f) az = atan2f(z, x);
            }
        }
        out[0] = cosf(el) * cosf(az);
        out[1] = sinf(el);
        out[2] = cosf(el) * sinf(az);
        return true;
    }
    if (!g_scene.haveLight) return false;
    // D3D light direction is the direction the light travels.
    out[0] = -g_scene.lightDirection[0];
    out[1] = -g_scene.lightDirection[1];
    out[2] = -g_scene.lightDirection[2];
    return true;
}

bool materialsWanted(); // the game's material masks this frame (below, with the draw tagging)

// The colour look-up table picked in the menu: loaded when the choice changes, a broken
// file is reported once and left off. Returns how much of it to use (0 = none).
float updateLut() {
    static std::string loaded;
    const Config& config = Config::get();
    if (config.lutFile != loaded) {
        loaded = config.lutFile;
        lut::Table table;
        std::string error;
        if (!loaded.empty() && !lut::loadCube(lut::path(loaded), table, error)) {
            TMVS_LOG("lut: %s: %s", loaded.c_str(), error.c_str());
        } else if (!loaded.empty()) {
            TMVS_LOG("lut: %s (%d^3)", loaded.c_str(), table.size);
        }
        g_pipeline.setLut(table.texels, table.size);
        g_pipelineB.setLut(table.texels, table.size); // the compare split's preset side (also before it starts)
    }
    return loaded.empty() ? 0.0f : config.lutAmount;
}

// CasterShadows for the main pipeline: also notes the light (see castersSideB).
bool castersSideA(IDirect3DDevice9* device, const float sunWorld[3], const float camera[3], casters::Maps& out) {
    memcpy(g_casterSun, sunWorld, sizeof(g_casterSun));
    g_casterSunSet = true;
    return casters::update(device, sunWorld, camera, out);
}

// The compare split's preset side: the same maps when its light comes from where side A's does,
// or its own when side A drew none this frame (your look a night sky without sun, the preset a
// day look: before, it got none and its sun cast only the height map's coarse shadows).
// Another sun than side A's gets none, the height map's shadows stand in: the maps are drawn for
// one light, a second one would redraw them twice a frame.
bool castersSideB(IDirect3DDevice9* device, const float sunWorld[3], const float camera[3], casters::Maps& out) {
    const float d = sunWorld[0] * g_casterSun[0] + sunWorld[1] * g_casterSun[1] + sunWorld[2] * g_casterSun[2];
    if (g_casterSunSet && d < 0.999999f) return false;
    return casters::update(device, sunWorld, camera, out);
}

void releaseSideB() {
    if (g_pipelineB.ready()) TMVS_LOG("photo: compare split with a preset off, its pipeline released");
    g_pipelineB.release();
    g_splitOut.destroy();
    g_pipelineBFailed = false;
}

// The compare split's other side as a preset's look (photo::splitPreset()), from the same frame
// and inputs as side A; or the game's image through the same lens as side A when its aperture
// blurs (a fair reference: the same focus and blur on both sides). Null: the game's image as it
// came in stays there (no depth of field, or it failed).
IDirect3DSurface9* renderSideB(IDirect3DDevice9* device, const Pipeline::Inputs& inputsA, const Settings& mine, const Settings& shownA) {
    const std::string& name = photo::splitPreset();
    // Kept while the split is on, also while it shows the game's image without depth of field
    // (the aperture goes up and down on the wheel: no new pipeline at every step).
    if (!photo::splitOn() || !photo::active()) {
        if (g_pipelineB.ready() || g_splitOut.texture) releaseSideB();
        return nullptr;
    }
    if (!photo::splitShown()) return nullptr;
    const bool game = name.empty();
    if (game && shownA.depthOfField <= 0.0f) return nullptr;
    // Your machine settings (the game's own changes are made once, for both sides), the preset's look.
    Settings b = mine;
    if (game) {
        // Pipeline::render's vanilla photo path (as with the shaders off): the depth of field on
        // the game's image and nothing else of the mod, not even the sharpening.
        b.enabled = false;
        b.sharpen = 0.0f;
    } else {
        // Your own preset is a file read field by field (about 100 GetPrivateProfileString calls,
        // several ms): read once, again when another preset is picked, its file is written or
        // your settings change (the machine settings are yours), not every frame.
        static std::string s_name;
        static unsigned long long s_written = 0;
        static Settings s_mine, s_look;
        static bool s_known = false;
        const unsigned long long written = Config::get().presetWritten(name);
        if (s_name != name || s_written != written || memcmp(&s_mine, &mine, sizeof(Settings)) != 0) {
            s_name = name;
            s_written = written;
            memcpy(&s_mine, &mine, sizeof(Settings));
            s_look = mine;
            s_known = Config::get().presetSettings(name, s_look);
        }
        if (!s_known) return nullptr;
        b = s_look;
        b.enabled = true; // with the shaders off: the preset next to the game's image with photo mode's lens
    }
    b.debugView = shownA.debugView;
    photo::adjust(b);
    // The lens is the camera's, not the look's: the same aperture, focus and largest blur as side A
    // (a preset's own BokehSize made the same f-stop blur more or less on its side).
    b.depthOfField = shownA.depthOfField;
    b.focusDistance = shownA.focusDistance;
    b.dofAutofocus = shownA.dofAutofocus;
    b.bokehSize = shownA.bokehSize;
    // Another preset picked (the bar at the bottom switches it in a click): no exposure, TAA or
    // sky history of the last one blending into the first frames of this one.
    static std::string s_shown;
    const bool switched = s_shown != name;
    if (switched) s_shown = name;
    const char* shown = game ? "the game's image (depth of field)" : name.c_str();
    if (!g_pipelineB.ready()) {
        if (g_pipelineBFailed || !g_pipelineB.init(device, g_dev.shaderDir)) {
            if (!g_pipelineBFailed) TMVS_LOG("photo: compare split with %s: its pipeline failed (%s)", shown, g_pipelineB.lastError().c_str());
            g_pipelineBFailed = true;
            return nullptr;
        }
        TMVS_LOG("photo: compare split with %s%s (a second pipeline)", game ? "" : "the preset ", shown);
    } else if (switched) {
        g_pipelineB.resetHistory();
        TMVS_LOG("photo: compare split now with %s%s", game ? "" : "the preset ", shown);
    }
    if (switched && !game) {
        // The frame is lit for your look; say once when the preset would have been lit otherwise.
        const std::string note = photo::splitLightNote();
        if (!note.empty()) TMVS_LOG("photo: compare split: %s", note.c_str());
    }
    if (!g_splitOut.create(device, inputsA.width, inputsA.height, D3DFMT_A8R8G8B8)) return nullptr;
    Pipeline::Inputs in = inputsA;
    in.materialClasses = nullptr; // the F12 capture is side A's
    if (game) {
        in.materials = false; // the vanilla path needs the depth only
        in.casterMap = nullptr;
    } else {
        // The preset's own sun position (SunElevation), not yours; without one the game's light.
        in.sunKnown = sunDirection(b, in.sunDirection);
        if (in.casterMap) in.casterMap = castersSideB;
    }
    // Your side's neon trail on the preset's side too (the trail is a machine setting, the same on both).
    g_pipelineB.shareTrail(game ? nullptr : &g_pipeline);
    g_pipelineB.render(device, in, b, g_splitOut.surface);
    return g_splitOut.surface;
}

float halfToFloat(uint16_t h) {
    const unsigned sign = (h >> 15) & 1, exponent = (h >> 10) & 31, mantissa = h & 1023;
    float value;
    if (exponent == 0) value = ldexpf(static_cast<float>(mantissa), -24);
    else if (exponent == 31) value = 65504.0f; // inf / nan: as bright as it gets
    else value = ldexpf(static_cast<float>(mantissa | 1024), static_cast<int>(exponent) - 25);
    return sign ? -value : value;
}

// How much of the game's image lies above 1.0, i.e. what its own 8-bit target cut away.
// `keep` receives the half floats (RGBA, rows top-down) when given.
// The numbers alone (any thread: the F12 capture's are counted on its writer).
void hdrStats(const std::vector<uint16_t>& half, const char* when) {
    const size_t count = half.size() / 4;
    size_t above1 = 0, above125 = 0, above2 = 0, negative = 0;
    float brightest = 0.0f;
    std::vector<size_t> bins(129, 0); // brightest channel in steps of 1/16 up to 8
    for (size_t i = 0; i < count; i++) {
        const float r = halfToFloat(half[i * 4]), g = halfToFloat(half[i * 4 + 1]), b = halfToFloat(half[i * 4 + 2]);
        const float m = std::max(r, std::max(g, b));
        above1 += m > 1.0f + 1.0f / 255.0f;
        above125 += m > 1.25f;
        above2 += m > 2.0f;
        negative += std::min(r, std::min(g, b)) < 0.0f;
        brightest = std::max(brightest, m);
        bins[static_cast<size_t>(std::min(std::max(m, 0.0f), 8.0f) * 16.0f)]++;
    }
    size_t seen = 0, p999 = 0;
    for (size_t i = 0; i < bins.size(); i++) {
        seen += bins[i];
        if (seen >= count - count / 1000) {
            p999 = i;
            break;
        }
    }
    const double n = count ? static_cast<double>(count) / 100.0 : 1.0;
    TMVS_LOG("hdr (%s): %.2f%% of the image above 1.0, %.2f%% above 1.25, %.2f%% above 2.0; brightest %.2f, 99.9%% at most %.2f; %.2f%% negative",
             when, above1 / n, above125 / n, above2 / n, brightest, (p999 + 1) / 16.0, negative / n);
}

// Once per map (endHdr): the float image's numbers. Read back without waiting (AsyncReadback: the
// copy queued now, locked a frame or more later in collectHdrStats) and counted on a thread of its
// own: read and counted at once it held the game's thread up for the whole copy of the 2560x1440
// float image (the GPU's frame first) and the count of its 3.7 million pixels, a few seconds into
// every map. Every other row is kept (half the copy on the game's thread; the numbers are shares).
AsyncReadback g_hdrStatsRead;

void queueHdrStats(IDirect3DDevice9* device) {
    if (!g_hdrStatsRead.queue(device, g_hdrScene.surface)) TMVS_LOG("hdr: readback failed");
}

void collectHdrStats() {
    if (!g_hdrStatsRead.ready()) return;
    auto half = std::make_shared<std::vector<uint16_t>>();
    g_hdrStatsRead.read([&](const AsyncReadback::Data& d) {
        if (d.format != D3DFMT_A16B16G16R16F) return;
        const size_t row = static_cast<size_t>(d.width) * 4;
        half->resize(row * ((d.height + 1) / 2));
        for (UINT y = 0, out = 0; y < d.height; y += 2, out++)
            memcpy(&(*half)[row * out], static_cast<const BYTE*>(d.bits) + static_cast<size_t>(d.pitch) * y, row * sizeof(uint16_t));
    });
    g_hdrStatsRead.release(); // 29 MB of system memory at 1440p, once per map: not kept
    if (half->empty()) return;
    std::thread([half] { hdrStats(*half, "map"); }).detach();
}

// RenderScale: the main camera draws into GameHdr's float target made smaller, through a viewport
// and scissor rect scaled to it. The game's projection stays as it is, so its whole 3D image lands
// in the smaller target at the lower resolution; the depth buffer stays the game's (a larger one
// is allowed), the image in its top left corner. The effects run at that size and FSR 1 brings the
// shaded image up into the game's target before the HUD, which the game then draws at full size.
// The game reads back its own numbers (GetViewport, GetScissorRect). Draws in screen pixels
// (pre-transformed vertices, no viewport applies: the sun's sprite, lens flares) get a vertex
// shader that scales them (scaleScreenDraw). The game's passes into full-size targets in the same
// camera (Stadium: the depth for its shadow mask) share the depth buffer with the scaled image:
// its depth clears are repeated at the full size, and the scaled image's corner of the depth is
// cleared before the scaled drawing starts on it (scaledDepthBeforeDraw). A second camera into
// the same target in a frame (a small 3D view in a corner) is drawn at full size straight into the
// game's target. What the scaling still can't follow falls back to the full size: draws in screen
// pixels it can't scale and depth written at both sizes for the rest of the map, the first camera
// into part of the screen (the MediaTracker editor, the replay menu's band) for a few seconds, and
// photo mode, captures and the video export always.
struct RenderScaleState {
    bool active = false;      // the main camera being drawn is scaled (beginHdr .. endHdr)
    bool pending = false;     // the last one was and nothing has filled the game's target yet
    bool sceneScaled = false; // g_hdrScene has the scaled size (its rects scale in StretchRect)
    UINT fullWidth = 0, fullHeight = 0; // the game's target
    UINT width = 0, height = 0;         // the scaled float target
    D3DVIEWPORT9 logical{};   // the game's viewport in its own numbers
    D3DVIEWPORT9 device{};    // ... and what was set for it
    RECT logicalScissor{};
    RECT deviceScissor{};
    RECT area{};              // the camera's viewport in the scaled target (at its end)
    int offMap = -1;          // engine::mapLoads() of a map it was turned off for
    const char* offWhy = nullptr; // ... and why (for the log)
    DWORD partUntil = 0;      // a camera into part of the screen was seen: full size until then
    float biasSaved[16] = {}; // the samplers' mip bias before the camera (DWORDs as floats)
    // The game's depth buffer during the scaled camera (only compared, not held).
    IDirect3DSurface9* depth = nullptr;
    bool fullDepth = false;   // depth written through a full-size target since the scaled corner was clean
    bool scaledDepth = false; // depth written by the scaled image since its corner was cleared
    float clearZ = 1.0f;      // the game's last depth clear value
    // What the game did with the scaled target (this map; the log tells once, a few seconds in).
    struct Counts {
        unsigned cameras = 0, viewports = 0, scissors = 0, readBacks = 0, rectClears = 0, rectStretches = 0, sized = 0,
                 pretransformed = 0, fallbacks = 0, screenScaled = 0, fullClears = 0, cornerClears = 0, secondCameras = 0;
    } counts;
    unsigned cameraPretransformed = 0; // in the camera being drawn: draws in screen pixels left unscaled
    const char* cameraPretransformedWhy = nullptr; // ... why
    unsigned cameraMixed = 0;          // ... depth written at the full size after the scaled image's
} g_rs;

// The scale for the main camera starting now: 1 = the full size.
float renderScaleNow(const Settings& s, const char** why) {
    *why = nullptr;
    if (s.renderScale >= 0.99f) return 1.0f;
    if (!modules::on(modules::kUpscaling)) return 1.0f; // TMVS 2.0 modules: Upscaling off or not loaded
    if (photo::active()) *why = "photo mode";
    else if (g_exporting) *why = "the video export";
    else if (g_captureRequested) *why = "a capture (F12)";
    else if (g_rs.offMap == engine::mapLoads()) *why = g_rs.offWhy ? g_rs.offWhy : "off for this map (see above)";
    else if (g_rs.partUntil && static_cast<LONG>(GetTickCount() - g_rs.partUntil) < 0) *why = "a camera into part of the screen";
    if (*why) return 1.0f;
    return s.renderScale < 0.5f ? 0.5f : s.renderScale;
}

// From the game's numbers to the scaled target's: the edges are scaled, so the full size maps to
// exactly the scaled one.
LONG scaleX(LONG x) {
    const LONG v = static_cast<LONG>(static_cast<double>(x) * g_rs.width / g_rs.fullWidth + 0.5);
    return v < 0 ? 0 : (v > static_cast<LONG>(g_rs.width) ? static_cast<LONG>(g_rs.width) : v);
}
LONG scaleY(LONG y) {
    const LONG v = static_cast<LONG>(static_cast<double>(y) * g_rs.height / g_rs.fullHeight + 0.5);
    return v < 0 ? 0 : (v > static_cast<LONG>(g_rs.height) ? static_cast<LONG>(g_rs.height) : v);
}
LONG unscaleX(LONG x) { return static_cast<LONG>(static_cast<double>(x) * g_rs.fullWidth / g_rs.width + 0.5); }
LONG unscaleY(LONG y) { return static_cast<LONG>(static_cast<double>(y) * g_rs.fullHeight / g_rs.height + 0.5); }

D3DVIEWPORT9 scaledViewport(const D3DVIEWPORT9& v) {
    const LONG x0 = scaleX(static_cast<LONG>(v.X)), y0 = scaleY(static_cast<LONG>(v.Y));
    LONG x1 = scaleX(static_cast<LONG>(v.X + v.Width)), y1 = scaleY(static_cast<LONG>(v.Y + v.Height));
    if (x1 <= x0) x1 = x0 + 1;
    if (y1 <= y0) y1 = y0 + 1;
    return {static_cast<DWORD>(x0), static_cast<DWORD>(y0), static_cast<DWORD>(x1 - x0), static_cast<DWORD>(y1 - y0), v.MinZ, v.MaxZ};
}

RECT scaledRect(const RECT& r) {
    return {scaleX(r.left), scaleY(r.top), scaleX(r.right), scaleY(r.bottom)};
}

bool sameViewport(const D3DVIEWPORT9& a, const D3DVIEWPORT9& b) {
    return a.X == b.X && a.Y == b.Y && a.Width == b.Width && a.Height == b.Height;
}

// The game draws into the scaled target right now.
bool onScaledTarget(IDirect3DDevice9* device) {
    if (!g_rs.active || !g_hdrScene.surface) return false;
    IDirect3DSurface9* rt = nullptr;
    device->GetRenderTarget(0, &rt);
    if (rt) rt->Release();
    return rt == g_hdrScene.surface;
}

// SharpWaterMirror with the game's own antialiasing on: the game then draws its mirror camera into a
// multisampled target of its own with a depth buffer to match, both the size its mirror texture had
// when it made them (my log 2026-12-05: CreateRenderTarget 256x256 ms=4, CreateDepthStencilSurface
// 256x256 D24S8 ms=4), and resolves it into SeaRenderReflection with a StretchRect at the camera's end
// (my trace_0: SetRenderTarget, SetDepthStencilSurface, SetViewport 0,0 256x256, Clear, the draws,
// StretchRect -> the texture). The bigger texture alone only got that small picture stretched into it
// without filtering: hard blocks of 4 x 4 texels, worse than the game's own (my screens 399/402). So
// that target and its depth are swapped for ones of the bigger texture's side whenever the game binds
// them, its viewport scaled to match, and the resolve copies from ours. The pair is found by the resolve
// itself: the first StretchRect from a multisampled square surface into the bigger texture names it
// (that frame still stretches; from the next one on the camera draws at the full side).
struct MirrorMs {
    IDirect3DSurface9* gameColour = nullptr; // the game's (only compared, never used)
    IDirect3DSurface9* gameDepth = nullptr;
    UINT gameSide = 0;
    IDirect3DSurface9* colour = nullptr; // ours, `side` square
    IDirect3DSurface9* depth = nullptr;
    UINT side = 0;
    D3DVIEWPORT9 logical{}, device{}; // the game's viewport in its numbers, and what was set
    IDirect3DSurface9* failedFor = nullptr; // the game's target ours could not be made for
    unsigned resolves = 0;                  // resolves taken from ours (the log, once)
} g_mirrorMs;

void releaseMirrorMs() {
    if (g_mirrorMs.colour) g_mirrorMs.colour->Release();
    if (g_mirrorMs.depth) g_mirrorMs.depth->Release();
    g_mirrorMs = MirrorMs();
}

// The game's multisampled mirror target (or depth) as it binds it: ours while the swap is on, else null.
bool mirrorMsGameSurface(IDirect3DSurface9* surface, IDirect3DSurface9* known) {
    if (!surface || surface != known || !waterMirrorSwappedSide()) return false;
    // A surface the game made anew at a freed one's address is not the mirror's.
    D3DSURFACE_DESC d{};
    return SUCCEEDED(surface->GetDesc(&d)) && d.Width == g_mirrorMs.gameSide && d.MultiSampleType != D3DMULTISAMPLE_NONE;
}

IDirect3DSurface9* mirrorMsTarget(IDirect3DSurface9* surface) {
    if (!g_mirrorMs.colour || !g_mirrorMs.depth || g_mirrorMs.side != waterMirrorSwappedSide()) return nullptr;
    return mirrorMsGameSurface(surface, g_mirrorMs.gameColour) ? g_mirrorMs.colour : nullptr;
}

IDirect3DSurface9* mirrorMsDepth(IDirect3DSurface9* surface) {
    if (!g_mirrorMs.colour || !g_mirrorMs.depth || g_mirrorMs.side != waterMirrorSwappedSide()) return nullptr;
    return mirrorMsGameSurface(surface, g_mirrorMs.gameDepth) ? g_mirrorMs.depth : nullptr;
}

bool onMirrorMsTarget(IDirect3DDevice9* device) {
    if (!g_mirrorMs.colour) return false;
    IDirect3DSurface9* rt = nullptr;
    device->GetRenderTarget(0, &rt);
    if (rt) rt->Release();
    return rt == g_mirrorMs.colour;
}

// The game's resolve of its mirror camera into the mirror texture: from ours once there is a pair (true);
// the first time it is seen, the pair is made for the next frames.
bool mirrorMsResolve(IDirect3DSurface9** src, const RECT** srcRect, IDirect3DSurface9* dst, const RECT** dstRect) {
    const UINT side = waterMirrorSwappedSide();
    if (!side || !*src || !dst || !waterMirrorTarget(dst)) return false;
    MirrorMs& m = g_mirrorMs;
    if (m.colour && m.side == side && (*src == m.colour || mirrorMsGameSurface(*src, m.gameColour))) {
        *src = m.colour;
        *srcRect = nullptr; // the whole of both: the game's rects are in its own size
        *dstRect = nullptr;
        if (m.resolves++ == 0) {
            TMVS_LOG("water: sharp mirror: the game's mirror camera drew at %ux%u into the multisampled target that stands in for its %ux%u one",
                     m.side, m.side, m.gameSide, m.gameSide);
        }
        return true;
    }
    D3DSURFACE_DESC d{};
    if (FAILED((*src)->GetDesc(&d)) || !mirrorms::isGameMirrorResolve(d.Width, d.Height, d.MultiSampleType, side)) return false;
    if (m.failedFor == *src) return false;
    hook::InternalScope internal;
    IDirect3DSurface9* ds = nullptr;
    g_device->GetDepthStencilSurface(&ds);
    D3DSURFACE_DESC dd{};
    if (ds) {
        ds->GetDesc(&dd);
        ds->Release();
    }
    releaseMirrorMs();
    m.failedFor = *src;
    if (!ds || !mirrorms::depthFitsMirrorResolve(d.Width, d.Height, d.MultiSampleType, dd.Width, dd.Height, dd.MultiSampleType)) {
        mirrorLogOnce(32, "the game resolves a multisampled mirror image without a depth buffer of its size bound: its camera stays at its own size");
        return false;
    }
    HRESULT hr = g_device->CreateRenderTarget(side, side, d.Format, d.MultiSampleType, d.MultiSampleQuality, FALSE, &m.colour, nullptr);
    if (SUCCEEDED(hr)) hr = g_device->CreateDepthStencilSurface(side, side, dd.Format, dd.MultiSampleType, dd.MultiSampleQuality, FALSE, &m.depth, nullptr);
    if (FAILED(hr) || !m.colour || !m.depth) {
        releaseMirrorMs();
        m.failedFor = *src;
        TMVS_LOG("water: sharp mirror: no %ux%u multisampled target for the game's mirror camera (0x%08lx): it stays at %ux%u", side, side,
                 static_cast<unsigned long>(hr), d.Width, d.Height);
        return false;
    }
    m.failedFor = nullptr;
    m.gameColour = *src;
    m.gameDepth = ds; // only compared
    m.gameSide = d.Width;
    m.side = side;
    const double mb = side * side * 8.0 * static_cast<double>(d.MultiSampleType) / (1024.0 * 1024.0);
    TMVS_LOG("water: sharp mirror: the game draws its mirror with its own antialiasing (%ux%u, %d samples, resolved into the mirror texture): "
             "its target and depth buffer %ux%u from the next frame on (%.0f MB video memory)",
             d.Width, d.Height, static_cast<int>(d.MultiSampleType), side, side, mb);
    return false; // this frame: the game's copy as it asked
}

const D3DVIEWPORT9* onSetViewport(IDirect3DDevice9* device, const D3DVIEWPORT9* vp) {
    if (onMirrorMsTarget(device)) {
        // The game's numbers are for its own (smaller) target: scaled to ours, edges to edges.
        MirrorMs& m = g_mirrorMs;
        m.logical = *vp;
        m.device = mirrorms::scaleViewport(*vp, m.gameSide, m.side);
        return &m.device;
    }
    if (!onScaledTarget(device)) return vp;
    g_rs.logical = *vp;
    // The scaled target's own size: the game sized it from the target it was handed (GetDesc).
    // Scaled again, its image would shrink into a corner.
    if (vp->X == 0 && vp->Y == 0 && vp->Width == g_rs.width && vp->Height == g_rs.height) {
        g_rs.counts.sized++;
        g_rs.device = *vp;
        return vp;
    }
    g_rs.counts.viewports++;
    g_rs.device = scaledViewport(*vp);
    return &g_rs.device;
}

void onGetViewport(IDirect3DDevice9* device, D3DVIEWPORT9* vp) {
    if (onMirrorMsTarget(device)) {
        const MirrorMs& m = g_mirrorMs;
        if (sameViewport(*vp, m.device)) {
            *vp = m.logical;
            return;
        }
        *vp = mirrorms::unscaleViewport(*vp, m.gameSide, m.side); // set by the device (SetRenderTarget: the whole target)
        return;
    }
    if (!onScaledTarget(device)) return;
    g_rs.counts.readBacks++;
    if (sameViewport(*vp, g_rs.device)) {
        *vp = g_rs.logical;
        return;
    }
    // Set by the device itself (SetRenderTarget resets it to the whole target).
    const LONG x0 = unscaleX(static_cast<LONG>(vp->X)), y0 = unscaleY(static_cast<LONG>(vp->Y));
    const LONG x1 = unscaleX(static_cast<LONG>(vp->X + vp->Width)), y1 = unscaleY(static_cast<LONG>(vp->Y + vp->Height));
    vp->X = static_cast<DWORD>(x0);
    vp->Y = static_cast<DWORD>(y0);
    vp->Width = static_cast<DWORD>(x1 - x0);
    vp->Height = static_cast<DWORD>(y1 - y0);
}

const RECT* onSetScissorRect(IDirect3DDevice9* device, const RECT* rect) {
    if (!onScaledTarget(device)) return rect;
    g_rs.counts.scissors++;
    g_rs.logicalScissor = *rect;
    g_rs.deviceScissor = scaledRect(*rect);
    return &g_rs.deviceScissor;
}

void onGetScissorRect(IDirect3DDevice9* device, RECT* rect) {
    if (!onScaledTarget(device)) return;
    g_rs.counts.readBacks++;
    if (EqualRect(rect, &g_rs.deviceScissor)) {
        *rect = g_rs.logicalScissor;
        return;
    }
    *rect = {unscaleX(rect->left), unscaleY(rect->top), unscaleX(rect->right), unscaleY(rect->bottom)};
}

// A depth or stencil clear of the game's whole screen while the scaled target is bound: D3D9 clears
// the viewport, which can't be larger than the bound target, so only the scaled image's corner of
// the depth buffer would be cleared. The game's passes into full-size targets in this camera use
// the rest (Stadium: the depth for its shadow mask, drawn right after such a clear; with last
// frame's depth around the corner its shadows would break up): the same clear over the whole
// buffer, through the game's own target.
void clearDepthFullSize(IDirect3DDevice9* device, DWORD flags, float z, DWORD stencil) {
    hook::InternalScope internal;
    IDirect3DSurface9* ds = nullptr;
    device->GetDepthStencilSurface(&ds);
    if (!ds) return;
    D3DSURFACE_DESC desc{};
    ds->GetDesc(&desc);
    ds->Release();
    if (!g_hdrGame || desc.Width < g_rs.fullWidth || desc.Height < g_rs.fullHeight) return;
    IDirect3DSurface9* rt = nullptr;
    device->GetRenderTarget(0, &rt);
    if (!rt) return;
    D3DVIEWPORT9 viewport{};
    RECT scissor{};
    DWORD scissorTest = FALSE;
    device->GetViewport(&viewport);
    device->GetScissorRect(&scissor);
    device->GetRenderState(D3DRS_SCISSORTESTENABLE, &scissorTest);
    if (SUCCEEDED(device->SetRenderTarget(0, g_hdrGame))) {
        const D3DVIEWPORT9 all = {0, 0, g_rs.fullWidth, g_rs.fullHeight, 0.0f, 1.0f};
        device->SetViewport(&all);
        device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        if (SUCCEEDED(device->Clear(0, nullptr, flags & (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL), 0, z, stencil))) g_rs.counts.fullClears++;
        device->SetRenderTarget(0, rt);
        device->SetViewport(&viewport);
        device->SetScissorRect(&scissor);
        device->SetRenderState(D3DRS_SCISSORTESTENABLE, scissorTest);
    }
    rt->Release();
}

const D3DRECT* onClearRects(IDirect3DDevice9* device, DWORD count, const D3DRECT* rects, DWORD flags, float z, DWORD stencil) {
    if (flags & D3DCLEAR_ZBUFFER) g_msaa.clearZ = z;
    // MSAA: a depth or stencil clear of the multisampled depth clears the readable one too (the game's
    // passes into single-sample targets in the camera draw into it after such a clear).
    if (g_msaa.active && (flags & (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL))) {
        IDirect3DSurface9* ds = nullptr;
        device->GetDepthStencilSurface(&ds);
        if (ds) ds->Release();
        if (ds && ds == msaa::targets().depth) {
            hook::InternalScope internal;
            msaa::mirrorClear(device, g_msaa.depth, count, rects, flags, z, stencil);
        }
    }
    if (!onScaledTarget(device)) return rects;
    if (flags & D3DCLEAR_ZBUFFER) g_rs.clearZ = z;
    const D3DVIEWPORT9& v = g_rs.logical;
    bool wholeScreen = v.X == 0 && v.Y == 0 && v.Width >= g_rs.fullWidth && v.Height >= g_rs.fullHeight;
    DWORD scissorTest = FALSE;
    device->GetRenderState(D3DRS_SCISSORTESTENABLE, &scissorTest);
    const RECT& r = g_rs.logicalScissor;
    if (scissorTest && (r.left > 0 || r.top > 0 || r.right < static_cast<LONG>(g_rs.fullWidth) || r.bottom < static_cast<LONG>(g_rs.fullHeight))) {
        wholeScreen = false;
    }
    if ((flags & (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL)) && !count && wholeScreen) {
        clearDepthFullSize(device, flags, z, stencil);
        // The whole depth is clean again: neither size has drawn into it.
        if (flags & D3DCLEAR_ZBUFFER) g_rs.scaledDepth = g_rs.fullDepth = false;
    }
    if (!count || !rects) return rects;
    static std::vector<D3DRECT> s_scaled;
    s_scaled.assign(rects, rects + count);
    for (D3DRECT& r : s_scaled) r = {scaleX(r.x1), scaleY(r.y1), scaleX(r.x2), scaleY(r.y2)};
    g_rs.counts.rectClears++;
    return s_scaled.data();
}

// A copy from or into the scaled target with rects in the game's numbers (a whole-surface copy
// stretches by itself).
void onStretchRects(IDirect3DSurface9** srcIn, const RECT** srcRect, IDirect3DSurface9* dst, const RECT** dstRect) {
    if (mirrorMsResolve(srcIn, srcRect, dst, dstRect)) return; // SharpWaterMirror: the mirror camera's resolve from ours
    // MSAA: a copy out of the multisampled image during the camera (the water's refraction takes the
    // scene) can't stretch or convert from it: it copies from the image resolved into GameHdr's target.
    if (g_msaa.active && multisampledTarget(*srcIn)) {
        hook::InternalScope internal;
        const bool added = *srcIn == msaa::targets().added;
        IDirect3DSurface9* single = added ? g_hdrAdded.surface : g_hdrScene.surface;
        if (single && SUCCEEDED(g_device->StretchRect(*srcIn, nullptr, single, nullptr, D3DTEXF_NONE))) {
            *srcIn = single;
            g_msaa.resolvedCopies++;
        }
    }
    if (g_msaa.active && multisampledTarget(dst)) {
        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            TMVS_LOG("msaa: the game copies into its image during the camera (Direct3D can't copy into a multisampled one): that copy is lost");
        }
    }
    IDirect3DSurface9* const src = *srcIn;
    if (!g_rs.sceneScaled || !g_hdrScene.surface || (src != g_hdrScene.surface && dst != g_hdrScene.surface)) return;
    static RECT s_src, s_dst;
    if (src == g_hdrScene.surface && *srcRect) {
        s_src = scaledRect(**srcRect);
        *srcRect = &s_src;
        g_rs.counts.rectStretches++;
    }
    if (dst == g_hdrScene.surface && *dstRect) {
        s_dst = scaledRect(**dstRect);
        *dstRect = &s_dst;
        g_rs.counts.rectStretches++;
    }
}

// RenderScale: draws in screen pixels. Pre-transformed vertices (a declaration with POSITIONT, or
// the FVF XYZRHW) take no viewport: as they come they land at their full-size spot in the smaller
// image. In the Stadium's main camera these are the sun's sprite, the lens flares and, at the
// camera's end, two quads that mark the sky in the alpha channel (CVisionViewportDx9::RasterizeQuads:
// quads in pixels of the full size the engine knows). For that one draw a vertex shader of the mod
// takes over: the same vertices read as POSITION, their pixels scaled into the smaller image, 1/rhw
// back as w (the interpolation stays perspective-correct), colours and texture coordinates passed on.
struct ScreenLayout {
    std::vector<D3DVERTEXELEMENT9> elements;     // the game's vertices (with POSITIONT)
    IDirect3DVertexDeclaration9* decl = nullptr; // the same read as POSITION
    IDirect3DVertexShader9* vs = nullptr;
    const char* failed = nullptr;                // why its draws can't be scaled
};
std::vector<ScreenLayout> g_screenLayouts;

// What scaleScreenDraw changed for the draw, given back after it (screenDrawDone).
struct ScreenDrawSaved {
    bool active = false;
    IDirect3DVertexDeclaration9* decl = nullptr; // held
    DWORD fvf = 0;
    float constants[8] = {};
    DWORD clipPlanes = 0;
} g_screenSaved;

void releaseScreenLayouts() {
    for (ScreenLayout& l : g_screenLayouts) {
        gfx::release(l.decl);
        gfx::release(l.vs);
    }
    g_screenLayouts.clear();
}

// The vertices of the draw about to happen, if they are in screen pixels.
bool screenElements(IDirect3DDevice9* device, std::vector<D3DVERTEXELEMENT9>& elements) {
    elements.clear();
    IDirect3DVertexDeclaration9* decl = nullptr;
    device->GetVertexDeclaration(&decl);
    if (decl) {
        D3DVERTEXELEMENT9 e[MAXD3DDECLLENGTH + 1] = {};
        UINT n = MAXD3DDECLLENGTH + 1;
        if (SUCCEEDED(decl->GetDeclaration(e, &n))) {
            for (UINT i = 0; i < n && e[i].Stream != 0xFF; i++) elements.push_back(e[i]);
        }
        decl->Release();
    } else {
        // An FVF and no declaration to read: its layout, as D3D9 defines it.
        DWORD fvf = 0;
        device->GetFVF(&fvf);
        if ((fvf & D3DFVF_POSITION_MASK) != D3DFVF_XYZRHW) return false;
        WORD offset = 0;
        auto add = [&](BYTE type, BYTE usage, BYTE index, WORD size) {
            elements.push_back({0, offset, type, static_cast<BYTE>(D3DDECLMETHOD_DEFAULT), usage, index});
            offset = static_cast<WORD>(offset + size);
        };
        add(D3DDECLTYPE_FLOAT4, D3DDECLUSAGE_POSITIONT, 0, 16);
        if (fvf & D3DFVF_PSIZE) add(D3DDECLTYPE_FLOAT1, D3DDECLUSAGE_PSIZE, 0, 4);
        if (fvf & D3DFVF_DIFFUSE) add(D3DDECLTYPE_D3DCOLOR, D3DDECLUSAGE_COLOR, 0, 4);
        if (fvf & D3DFVF_SPECULAR) add(D3DDECLTYPE_D3DCOLOR, D3DDECLUSAGE_COLOR, 1, 4);
        const DWORD count = (fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
        for (DWORD i = 0; i < count && i < 8; i++) {
            // D3DFVF_TEXCOORDSIZEn: 0 = 2 floats, 1 = 3, 2 = 4, 3 = 1.
            static const BYTE kTypes[4] = {D3DDECLTYPE_FLOAT2, D3DDECLTYPE_FLOAT3, D3DDECLTYPE_FLOAT4, D3DDECLTYPE_FLOAT1};
            static const WORD kSizes[4] = {8, 12, 16, 4};
            const DWORD format = (fvf >> (16 + i * 2)) & 3;
            add(kTypes[format], D3DDECLUSAGE_TEXCOORD, static_cast<BYTE>(i), kSizes[format]);
        }
    }
    for (const D3DVERTEXELEMENT9& e : elements) {
        if (e.Usage == D3DDECLUSAGE_POSITIONT) return true;
    }
    return false;
}

// The declaration and vertex shader for one layout of screen-pixel vertices (made once).
ScreenLayout& screenLayout(IDirect3DDevice9* device, const std::vector<D3DVERTEXELEMENT9>& elements) {
    for (ScreenLayout& l : g_screenLayouts) {
        if (l.elements.size() == elements.size() && !memcmp(l.elements.data(), elements.data(), elements.size() * sizeof(D3DVERTEXELEMENT9))) {
            return l;
        }
    }
    g_screenLayouts.push_back(ScreenLayout());
    ScreenLayout& l = g_screenLayouts.back();
    l.elements = elements;
    std::vector<D3DVERTEXELEMENT9> mine = elements;
    std::string inputs, outputs, copies, fog = "    o.fog = 1.0;\n";
    char line[160];
    for (size_t i = 0; i < mine.size() && !l.failed; i++) {
        D3DVERTEXELEMENT9& e = mine[i];
        if (e.Usage == D3DDECLUSAGE_POSITIONT) {
            if (e.Type != D3DDECLTYPE_FLOAT4 || e.UsageIndex != 0) l.failed = "their pixel positions aren't 4 floats";
            e.Usage = D3DDECLUSAGE_POSITION;
            continue;
        }
        if (e.Usage == D3DDECLUSAGE_PSIZE && e.UsageIndex == 0) {
            // Point sprites: their size in pixels scales too.
            inputs += "    float size : PSIZE;\n";
            outputs += "    float size : PSIZE;\n";
            copies += "    o.size = v.size * u_Depth.z;\n";
            continue;
        }
        const char* semantic = (e.Usage == D3DDECLUSAGE_COLOR && e.UsageIndex < 2)      ? "COLOR"
                               : (e.Usage == D3DDECLUSAGE_TEXCOORD && e.UsageIndex < 8) ? "TEXCOORD"
                                                                                        : nullptr;
        if (!semantic) {
            l.failed = "their vertices carry more than colours and texture coordinates";
            break;
        }
        snprintf(line, sizeof(line), "    float4 a%u : %s%u;\n", static_cast<unsigned>(i), semantic, static_cast<unsigned>(e.UsageIndex));
        inputs += line;
        outputs += line;
        snprintf(line, sizeof(line), "    o.a%u = v.a%u;\n", static_cast<unsigned>(i), static_cast<unsigned>(i));
        copies += line;
        // Vertex fog of pre-transformed vertices is the specular colour's alpha.
        if (e.Usage == D3DDECLUSAGE_COLOR && e.UsageIndex == 1) {
            snprintf(line, sizeof(line), "    o.fog = v.a%u.a;\n", static_cast<unsigned>(i));
            fog = line;
        }
    }
    if (l.failed) return l;
    mine.push_back(D3DDECL_END());
    if (FAILED(device->CreateVertexDeclaration(mine.data(), &l.decl)) || !l.decl) {
        l.failed = "no vertex declaration for them";
        return l;
    }
    const std::string source = std::string(
                                   "// RenderScale: the game's vertices in pixels of the full size, into the scaled image.\n"
                                   "float4 u_Pixels : register(c0); // pixels -> clip space: x, y scale, x, y offset\n"
                                   "float4 u_Depth : register(c1);  // depth in the viewport's range: scale, offset; point size scale\n"
                                   "struct VSIn {\n"
                                   "    float4 pos : POSITION0;\n") +
                               inputs + "};\nstruct VSOut {\n    float4 pos : POSITION;\n" + outputs +
                               "    float fog : FOG;\n};\n"
                               "VSOut main(VSIn v) {\n"
                               "    VSOut o;\n"
                               "    float w = v.pos.w > 0.0 ? 1.0 / v.pos.w : 1.0;\n"
                               "    o.pos = float4((v.pos.x * u_Pixels.x + u_Pixels.z) * w, (v.pos.y * u_Pixels.y + u_Pixels.w) * w,\n"
                               "                   (v.pos.z * u_Depth.x + u_Depth.y) * w, w);\n" +
                               copies + fog + "    return o;\n}\n";
    // vs_2_0: with the fixed-function pixel stage or the game's ps_2_x shaders.
    l.vs = gfx::compileVertexShader(device, source, "main", "RenderScaleScreenVS", nullptr, "vs_2_0");
    if (!l.vs) l.failed = "their vertex shader didn't compile (see above)";
    static int s_lines = 0;
    if (s_lines++ < 8) {
        TMVS_LOG("render scale: draws in screen pixels (%u vertex elements): %s", static_cast<unsigned>(elements.size()),
                 l.failed ? l.failed : "scaled into the smaller image by a vertex shader of the mod");
    }
    return l;
}

// The major version of the bound pixel shader (0: none, the fixed-function stage).
int pixelShaderMajor(IDirect3DDevice9* device) {
    IDirect3DPixelShader9* ps = nullptr;
    device->GetPixelShader(&ps);
    if (!ps) return 0;
    static IDirect3DPixelShader9* s_last = nullptr;
    static int s_major = 0;
    if (ps != s_last) {
        s_last = ps;
        s_major = 0;
        UINT size = 0;
        if (SUCCEEDED(ps->GetFunction(nullptr, &size)) && size >= sizeof(DWORD)) {
            std::vector<DWORD> code(size / sizeof(DWORD) + 1);
            if (SUCCEEDED(ps->GetFunction(code.data(), &size))) s_major = static_cast<int>((code[0] >> 8) & 0xFF);
        }
    }
    ps->Release();
    return s_major;
}

// Before a draw into the scaled image: screen-pixel vertices get the mod's vertex shader for it.
void scaleScreenDraw(IDirect3DDevice9* device) {
    IDirect3DVertexShader9* vs = nullptr;
    device->GetVertexShader(&vs);
    if (vs) {
        vs->Release();
        return;
    }
    static std::vector<D3DVERTEXELEMENT9> s_elements;
    if (!screenElements(device, s_elements)) return;
    const char* why = nullptr;
    ScreenLayout* layout = nullptr;
    // A vs_2_0 shader works in hardware vertex processing and with pixel shaders before ps_3_0.
    if (device->GetSoftwareVertexProcessing()) {
        why = "software vertex processing";
    } else if (pixelShaderMajor(device) >= 3) {
        why = "a ps_3_0 pixel shader";
    } else {
        layout = &screenLayout(device, s_elements);
        why = layout->failed;
    }
    if (why) {
        g_rs.cameraPretransformed++;
        g_rs.cameraPretransformedWhy = why;
        return;
    }
    hook::InternalScope internal;
    D3DVIEWPORT9 vp{};
    device->GetViewport(&vp); // the scaled one (the game's numbers are only handed to the game)
    ScreenDrawSaved& s = g_screenSaved;
    device->GetVertexDeclaration(&s.decl);
    device->GetFVF(&s.fvf);
    device->GetVertexShaderConstantF(0, s.constants, 2);
    device->GetRenderState(D3DRS_CLIPPLANEENABLE, &s.clipPlanes);
    // A pixel x of the full size is (x + 0.5) * sx - 0.5 in the scaled image (pixel edges meet);
    // D3D9 puts clip space -1 on the viewport's first pixel centre: ndc = (x - vp.X) * 2 / vp.Width - 1.
    const float sx = static_cast<float>(g_rs.width) / static_cast<float>(g_rs.fullWidth);
    const float sy = static_cast<float>(g_rs.height) / static_cast<float>(g_rs.fullHeight);
    const float w = vp.Width ? static_cast<float>(vp.Width) : 1.0f, h = vp.Height ? static_cast<float>(vp.Height) : 1.0f;
    const float range = vp.MaxZ - vp.MinZ;
    const bool flat = fabsf(range) < 1e-6f;
    const float constants[8] = {2.0f * sx / w,
                                -2.0f * sy / h,
                                (0.5f * sx - 0.5f - static_cast<float>(vp.X)) * 2.0f / w - 1.0f,
                                1.0f - (0.5f * sy - 0.5f - static_cast<float>(vp.Y)) * 2.0f / h,
                                flat ? 1.0f : 1.0f / range,
                                flat ? 0.0f : -vp.MinZ / range,
                                sx,
                                0.0f};
    device->SetVertexDeclaration(layout->decl);
    device->SetVertexShader(layout->vs);
    device->SetVertexShaderConstantF(0, constants, 2);
    // User clip planes apply to transformed vertices only (in clip space): not to these.
    if (s.clipPlanes) device->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    s.active = true;
    g_rs.counts.screenScaled++;
}

// After the draw: the game's vertex state as it was (its state caches stay true).
void screenDrawDone(IDirect3DDevice9* device) {
    ScreenDrawSaved& s = g_screenSaved;
    if (!s.active) return;
    s.active = false;
    hook::InternalScope internal;
    device->SetVertexShader(nullptr);
    if (s.fvf) device->SetFVF(s.fvf);
    else device->SetVertexDeclaration(s.decl);
    gfx::release(s.decl);
    device->SetVertexShaderConstantF(0, s.constants, 2);
    if (s.clipPlanes) device->SetRenderState(D3DRS_CLIPPLANEENABLE, s.clipPlanes);
}

// Before the scaled image draws over depth the game wrote at the full size: its corner of the depth
// buffer cleared (and of the stencil, while the material masks are the mod's).
void clearScaledCorner(IDirect3DDevice9* device) {
    hook::InternalScope internal;
    D3DVIEWPORT9 viewport{};
    DWORD scissorTest = FALSE;
    device->GetViewport(&viewport);
    device->GetRenderState(D3DRS_SCISSORTESTENABLE, &scissorTest);
    const D3DVIEWPORT9 corner = {0, 0, g_rs.width, g_rs.height, 0.0f, 1.0f};
    device->SetViewport(&corner);
    device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    bool ok = materialsWanted() && SUCCEEDED(device->Clear(0, nullptr, D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0, g_rs.clearZ, 0));
    if (!ok) ok = SUCCEEDED(device->Clear(0, nullptr, D3DCLEAR_ZBUFFER, 0, g_rs.clearZ, 0)); // no stencil in the format
    if (ok) g_rs.counts.cornerClears++;
    device->SetViewport(&viewport);
    device->SetRenderState(D3DRS_SCISSORTESTENABLE, scissorTest);
}

// RenderScale and the game's depth buffer. The scaled image uses its top left corner; the game's
// passes into full-size targets in the same camera write the whole buffer at the full size
// (Stadium, by day: the depth for its shadow mask, which the scene's drawing then tests against, as
// a depth pre-pass). There the full-size depth belongs to other pixels and would cut holes into the
// scaled scene, so the corner is cleared before the scaled image draws over it. Depth written at the
// full size after the scaled image's own can't be undone: counted, that map goes to the full size.
void scaledDepthBeforeDraw(IDirect3DDevice9* device, bool scaledTarget) {
    DWORD z = FALSE, zwrite = FALSE;
    device->GetRenderState(D3DRS_ZENABLE, &z);
    device->GetRenderState(D3DRS_ZWRITEENABLE, &zwrite);
    const bool writes = z != FALSE && zwrite != FALSE;
    if (!scaledTarget) {
        if (writes && !g_rs.fullDepth) {
            IDirect3DSurface9* ds = nullptr;
            device->GetDepthStencilSurface(&ds);
            if (ds) ds->Release();
            g_rs.fullDepth = ds && ds == g_rs.depth;
        }
        return;
    }
    if (g_rs.fullDepth) {
        g_rs.fullDepth = false;
        if (g_rs.scaledDepth) g_rs.cameraMixed++;
        else clearScaledCorner(device);
    }
    if (writes) g_rs.scaledDepth = true;
}

// Every draw of the scaled camera (before the game's draw).
void onDrawScaled(IDirect3DDevice9* device) {
    if (!g_rs.active || !g_scene.inMainCamera) return;
    IDirect3DSurface9* rt = nullptr;
    device->GetRenderTarget(0, &rt);
    if (rt) rt->Release();
    const bool scaledTarget = rt && (rt == g_hdrScene.surface || rt == g_hdrAdded.surface);
    scaledDepthBeforeDraw(device, scaledTarget);
    // Screen pixels into a full-size target in the camera are right as they are.
    if (scaledTarget) scaleScreenDraw(device);
}

// Float targets with blending: the game blends glows and particles into the scene.
bool hdrSupported(IDirect3DDevice9* device) {
    if (g_hdrSupported < 0) {
        g_hdrSupported = 0;
        IDirect3D9* d3d = nullptr;
        D3DDEVICE_CREATION_PARAMETERS params{};
        D3DDISPLAYMODE mode{};
        if (SUCCEEDED(device->GetDirect3D(&d3d)) && d3d) {
            if (SUCCEEDED(device->GetCreationParameters(&params)) && SUCCEEDED(device->GetDisplayMode(0, &mode))) {
                g_hdrSupported = SUCCEEDED(d3d->CheckDeviceFormat(params.AdapterOrdinal, params.DeviceType, mode.Format,
                                                                  D3DUSAGE_RENDERTARGET | D3DUSAGE_QUERY_POSTPIXELSHADER_BLENDING,
                                                                  D3DRTYPE_TEXTURE, D3DFMT_A16B16G16R16F))
                                     ? 1
                                     : 0;
            }
            d3d->Release();
        }
        TMVS_LOG("hdr: float render target with blending %s", g_hdrSupported ? "supported" : "not supported (GameHdr stays off)");
    }
    return g_hdrSupported == 1;
}

bool mrtSupported(IDirect3DDevice9* device) {
    if (g_mrtSupported < 0) {
        D3DCAPS9 caps{};
        g_mrtCount = SUCCEEDED(device->GetDeviceCaps(&caps)) ? static_cast<int>(caps.NumSimultaneousRTs) : 0;
        g_mrtSupported = g_mrtCount >= 2 ? 1 : 0;
        if (!g_mrtSupported) TMVS_LOG("gbuffer: the GPU draws into one target at a time: no normals from the game's shaders");
        else if (g_mrtCount < 3 && gameshaders::lightPatching()) TMVS_LOG("gbuffer: the GPU draws into two targets at a time: no light from the game's shaders");
    }
    return g_mrtSupported == 1;
}

// GameGBuffer at the main camera's start (from beginHdr, which keeps the game's viewport): the
// normals start empty. Needs the float scene: two targets must have the same bit depth. GameLight
// takes the same draws (it needs their distance too) and a third target.
void beginGBuffer(IDirect3DDevice9* device, UINT width, UINT height) {
    g_gbufActive = false;
    g_gbufBound = false;
    g_gbufLightActive = false;
    g_gbufLightBound = false;
    g_gbufCounting = GBufferDraws();
    const Settings& s = Config::get().settings;
    if (!s.enabled || !gameshaders::patching() || g_gameMrt || !mrtSupported(device)) return;
    const bool light = s.gameLight && gameshaders::lightPatching() && g_mrtCount >= 3;
    if (!s.gameGBuffer && !light) return;
    if (!g_gbuf.create(device, width, height, D3DFMT_A16B16G16R16F) || FAILED(device->SetRenderTarget(0, g_gbuf.surface))) return;
    DWORD scissorTest = FALSE;
    device->GetRenderState(D3DRS_SCISSORTESTENABLE, &scissorTest);
    device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    g_gbufActive = SUCCEEDED(device->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.0f, 0));
    if (g_gbufActive && light && g_gbufLight.create(device, width, height, D3DFMT_A16B16G16R16F) &&
        SUCCEEDED(device->SetRenderTarget(0, g_gbufLight.surface))) {
        g_gbufLightActive = SUCCEEDED(device->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.0f, 0));
    }
    device->SetRenderState(D3DRS_SCISSORTESTENABLE, scissorTest);
    static bool s_logged = false, s_lightLogged = false;
    if (g_gbufActive && !s_logged) {
        s_logged = true;
        TMVS_LOG("gbuffer: the patched shaders' normals go into a second target (%ux%u)", width, height);
    }
    if (g_gbufLightActive && !s_lightLogged) {
        s_lightLogged = true;
        TMVS_LOG("gbuffer: the patched shaders' light goes into a third target (%ux%u)", width, height);
    }
}

void unbindGBuffer(IDirect3DDevice9* device) {
    if (!device || (!g_gbufBound && !g_gbufLightBound)) return;
    hook::InternalScope internal;
    // The light target first: target 1 never goes while target 2 is bound.
    if (g_gbufLightBound) device->SetRenderTarget(2, nullptr);
    g_gbufLightBound = false;
    if (g_gbufBound) device->SetRenderTarget(1, nullptr);
    g_gbufBound = false;
}

// Before each of the game's draws in the main camera: the normal target is bound for an opaque
// draw with a patched shader into the float scene, and for no other (unbound lazily: draws of
// one kind come in runs). SetRenderTarget(1, ...) keeps the game's viewport and scissor rect.
void onDrawGBuffer(IDirect3DDevice9* device) {
    if (!g_gbufActive) return;
    bool want = false;
    if (g_scene.inMainCamera) {
        DWORD ztest = FALSE, zwrite = FALSE, blend = TRUE;
        device->GetRenderState(D3DRS_ZENABLE, &ztest);
        device->GetRenderState(D3DRS_ZWRITEENABLE, &zwrite);
        device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
        if (ztest && zwrite && !blend) {
            g_gbufCounting.opaque++;
            IDirect3DPixelShader9* ps = nullptr;
            device->GetPixelShader(&ps);
            const bool patched = gameshaders::writesNormal(ps);
            if (ps) ps->Release();
            bool onScene = false;
            if (patched) {
                IDirect3DSurface9* rt = nullptr;
                device->GetRenderTarget(0, &rt);
                onScene = rt && rt == g_hdrScene.surface;
                if (rt) rt->Release();
            }
            want = patched && onScene;
            if (!ps) g_gbufCounting.noShader++;
            else if (!patched) g_gbufCounting.otherShader++;
            else if (!onScene) g_gbufCounting.otherTarget++;
            else g_gbufCounting.written++;
            if (want && g_gbufLightActive && gameshaders::writesLight(ps)) g_gbufCounting.light++;
        }
    }
    // GameLight: every shader patched for it writes COLOR2 too (0 where it has no light).
    const bool wantLight = want && g_gbufLightActive;
    if (want == g_gbufBound && wantLight == g_gbufLightBound) return;
    // F11 traces show where the normal target comes and goes (the mod's own calls aren't traced);
    // the line follows the draw it applies to (the trace writes a draw before its callbacks run).
    if (tracer::tracing()) tracer::event("  gbuffer: normal target %s%s from the draw above on", want ? "bound" : "unbound", wantLight ? " (and the light's)" : "");
    if (!want) {
        unbindGBuffer(device);
        return;
    }
    hook::InternalScope internal;
    if (!g_gbufBound) {
        g_gbufBound = SUCCEEDED(device->SetRenderTarget(1, g_gbuf.surface));
        if (g_gbufBound) g_gbufCounting.binds++;
    }
    if (wantLight && g_gbufBound && !g_gbufLightBound) g_gbufLightBound = SUCCEEDED(device->SetRenderTarget(2, g_gbufLight.surface));
}

// At the main camera's end, before the image is resolved and shaded.
void endGBuffer(IDirect3DDevice9* device) {
    unbindGBuffer(device);
    g_gbufValid = g_gbufActive;
    g_gbufLightValid = g_gbufLightActive;
    if (g_gbufActive) g_gbufDraws = g_gbufCounting;
    g_gbufActive = false;
    g_gbufLightActive = false;
    // Once per map, a few seconds into the driving: how many of the game's opaque draws wrote normals.
    static int s_map = -1;
    static DWORD s_since = 0;
    if (g_gbufValid && g_scene.projection[14] > -1.0f && engine::mapLoads() != s_map) {
        if (!s_since) {
            s_since = GetTickCount();
        } else if (GetTickCount() - s_since > 8000) {
            s_map = engine::mapLoads();
            s_since = 0;
            const GBufferDraws& d = g_gbufDraws;
            TMVS_LOG("gbuffer: %u opaque draws in the main camera, %u wrote normals, %u with shaders that have none, %u without a "
                     "pixel shader, %u into another target; %u binds; %d shaders patched so far",
                     d.opaque, d.written, d.otherShader, d.noShader, d.otherTarget, d.binds, gameshaders::patchedCount());
            if (g_gbufLightValid) TMVS_LOG("gbuffer: %u of those draws wrote their light (GameLight)", d.light);
        }
    }
}

// Why this main camera can't draw multisampled with AntiAliasing On (nullptr: it can, `samples` says
// how many), "" with anti-aliasing off.
const char* msaaWhyNot(IDirect3DDevice9* device, const Settings& s, UINT width, UINT height, bool scaled, D3DMULTISAMPLE_TYPE* samples) {
    *samples = D3DMULTISAMPLE_NONE;
    if (s.antiAliasing < 1) return "";
    if (s.msaaSamples < 2) return "MSAASamples is below 2 in settings.ini";
    if (scaled || s.renderScale < 0.99f) return "Render scale is below 1";
    if (s.gameGBuffer || s.gameLight) return "GameGBuffer or GameLight is on (they draw into more targets at once)";
    if (g_gameMrt || g_msaa.gameMrt) return "the game draws into more than one target at once";
    // The video export draws at the video's size and supersamples by itself: no second set of targets.
    if (g_exporting) return "the video export (it supersamples by itself)";
    const char* why = nullptr;
    *samples = msaa::samplesFor(device, s.msaaSamples, &why);
    if (*samples == D3DMULTISAMPLE_NONE) return why ? why : "the graphics card can't";
    IDirect3DSurface9* ds = nullptr;
    D3DSURFACE_DESC desc{};
    device->GetDepthStencilSurface(&ds);
    if (ds) {
        ds->GetDesc(&desc);
        ds->Release();
    }
    if (!ds || !depth::textureFor(ds)) return "the camera's depth buffer is not the readable one";
    if (desc.Width < width || desc.Height < height) return "the camera's depth buffer is smaller than its image";
    if (width == g_msaa.failedWidth && height == g_msaa.failedHeight) return "the multisampled targets could not be made at this size (video memory?)";
    return nullptr;
}

// MSAA at the main camera's start (from beginHdr, the game's target and viewport still bound): the
// multisampled depth goes in; the float targets are bound by beginHdr through sceneTarget/addedTarget.
void msaaBegin(IDirect3DDevice9* device, const Settings& s, UINT width, UINT height, bool scaled) {
    g_msaa.active = false;
    g_msaa.resolved = false;
    g_msaa.draws = g_msaa.copies = g_msaa.atocDraws = g_msaa.resolvedCopies = 0;
    g_msaa.carForced = g_msaa.opaqueNoWrite = g_msaa.padForced = 0;
    g_msaa.copyCpuMs = 0.0;
    D3DMULTISAMPLE_TYPE samples = D3DMULTISAMPLE_NONE;
    const char* why = msaaWhyNot(device, s, width, height, scaled, &samples);
    if (!why && !msaa::ensure(device, width, height, samples, true, &why)) {
        g_msaa.failedWidth = width;
        g_msaa.failedHeight = height;
    }
    // Each change of the choice, in plain words (a limited number of lines).
    static const char* s_lastWhy = "start";
    static int s_lastSamples = -1, s_lines = 0;
    const int n = why ? 0 : static_cast<int>(samples);
    if ((why != s_lastWhy || n != s_lastSamples) && s_lines < 30) {
        s_lines++;
        if (!why) {
            if (static_cast<int>(samples) < s.msaaSamples)
                TMVS_LOG("anti-aliasing: MSAA %dx for the game's image (%dx asked; the graphics card can't do more)", n, s.msaaSamples);
            else TMVS_LOG("anti-aliasing: MSAA %dx for the game's image, SMAA off for it", n);
        } else if (why[0]) {
            TMVS_LOG("anti-aliasing: SMAA, not MSAA: %s", why);
        }
    }
    s_lastWhy = why;
    s_lastSamples = n;
    if (why) return;
    IDirect3DSurface9* ds = nullptr;
    device->GetDepthStencilSurface(&ds);
    if (ds) ds->Release();
    g_msaa.depth = ds;
    g_msaa.alphaToCoverage = s.msaaAlphaToCoverage && msaa::alphaToCoverageSupported(device);
    if (FAILED(device->SetDepthStencilSurface(msaa::targets().depth))) return;
    g_msaa.active = true;
}

// At the main camera's end, before anything reads the float targets: the multisampled images resolved
// into them, the readable depth bound again.
void msaaEnd(IDirect3DDevice9* device) {
    g_msaa.resolved = false;
    if (!g_msaa.active) return;
    msaaAlphaToCoverageOff(device);
    const msaa::Targets& t = msaa::targets();
    IDirect3DSurface9* ds = nullptr;
    device->GetDepthStencilSurface(&ds);
    if (ds) ds->Release();
    if (ds == t.depth) device->SetDepthStencilSurface(g_msaa.depth);
    g_msaa.active = false;
    perflog::msaaSpan(device, true);
    g_msaa.resolved = msaa::resolve(device, g_hdrScene.surface, g_hdrAddedActive ? g_hdrAdded.surface : nullptr);
    perflog::msaaSpan(device, false);
    perflog::msaaCamera(static_cast<int>(t.samples), g_msaa.copies, g_msaa.draws, g_msaa.copyCpuMs, msaa::megabytes());
    if (!g_msaa.resolved) {
        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            TMVS_LOG("msaa: the multisampled image could not be resolved");
        }
    }
    // Once per map, a few seconds in: what the copies into the readable depth were.
    static int s_map = -1;
    static DWORD s_since = 0;
    if (engine::mapLoads() != s_map) {
        if (!s_since) {
            s_since = GetTickCount();
        } else if (GetTickCount() - s_since > 8000) {
            s_map = engine::mapLoads();
            s_since = 0;
            TMVS_LOG("msaa (map): %dx %ux%u, %u of %u draws in the main camera drawn again into the readable depth (%.2f ms CPU), %u with alpha "
                     "to coverage, %u copies out of the image during the camera; %.0f MB",
                     static_cast<int>(t.samples), t.width, t.height, g_msaa.copies, g_msaa.draws, g_msaa.copyCpuMs, g_msaa.atocDraws,
                     g_msaa.resolvedCopies, msaa::megabytes());
            TMVS_LOG("msaa (map): of them %u draws of your car drawn opaque without depth writes, copied with them on; %u other opaque draws without "
                     "depth writes (not copied); %u draws of booster pads without depth writes, copied with them on", g_msaa.carForced, g_msaa.opaqueNoWrite,
                     g_msaa.padForced);
        }
    }
}

// MSAA, after the game's draw (hook redrawBegin): a draw into the multisampled targets that wrote
// depth or stencil is made once more into the readable depth.
bool ghostRedrawBegin(IDirect3DDevice9* device);
bool ghostRedrawEnd(IDirect3DDevice9* device);
bool g_msaaCopyDone = false; // this draw's copy into the readable depth was made (reset in onDraw)

// Capture 276 (A03, MSAA 4x): the readable depth lacks the player's car body (the wheels, the cockpit
// and the exhausts are in it), while its stencil holds the body's material id. The copy draw of the
// body ran and passed the depth test but its depth was not written. Once per shader and map: the
// states the copy of each of the player's car draws runs with.
// Logged whenever a shader's states change (its depth writes on in one frame, off in the next: my run
// 2026-11-29 19:41/19:42, the body copied first, then not), 80 lines a map at most. Called before the
// copy starts: the game's own states.
void logPlayerCarCopy(IDirect3DDevice9* device, const char* what) {
    // Each (shader, what was done, depth writes, func, colour writes) once a map, 80 lines at most. Blended
    // draws (the glass) are left out: their copy flips with the stencil tag from draw to draw and ate the whole
    // budget in 0.1 s (my log 2026-11-30 15:00:46), so later changes of the body were not seen.
    static int s_map = -1, s_lines = 0;
    static std::set<std::tuple<const void*, const char*, DWORD, DWORD, DWORD>> s_seen;
    if (s_map != engine::mapLoads()) {
        s_map = engine::mapLoads();
        s_seen.clear();
        s_lines = 0;
    }
    DWORD z = 0, zwrite = 0, zfunc = 0, stencil = 0, bias = 0, slope = 0, blend = 0, cw = 0;
    device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    if (blend) return;
    device->GetRenderState(D3DRS_ZENABLE, &z);
    device->GetRenderState(D3DRS_ZWRITEENABLE, &zwrite);
    device->GetRenderState(D3DRS_ZFUNC, &zfunc);
    device->GetRenderState(D3DRS_STENCILENABLE, &stencil);
    device->GetRenderState(D3DRS_COLORWRITEENABLE, &cw);
    if (s_lines >= 80 || !s_seen.insert(std::make_tuple(engine::currentShader(), what, zwrite, zfunc, cw)).second) return;
    s_lines++;
    device->GetRenderState(D3DRS_DEPTHBIAS, &bias);
    device->GetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, &slope);
    D3DVIEWPORT9 vp{};
    device->GetViewport(&vp);
    unsigned targets = 0;
    for (DWORD i = 1; i < 4; i++) {
        IDirect3DSurface9* rt = nullptr;
        if (SUCCEEDED(device->GetRenderTarget(i, &rt)) && rt) {
            targets |= 1u << i;
            rt->Release();
        }
    }
    float b = 0.0f, s = 0.0f;
    memcpy(&b, &bias, sizeof(b));
    memcpy(&s, &slope, sizeof(s));
    wchar_t file[512] = {};
    if (!engine::materialFile(engine::currentShader(), file, 512)) wcscpy_s(file, L"(no shader file)");
    TMVS_LOG("msaa car: your car's draw under %ls %s: z %lu write %lu func %lu, blend %lu, colour writes 0x%lx, stencil %lu, depth bias %g "
             "slope %g, viewport z %.3f..%.3f, render targets 1-3 bound 0x%x",
             file, what, z, zwrite, zfunc, blend, cw, stencil, b, s, vp.MinZ, vp.MaxZ, targets);
}

// An opaque draw that keeps its depth writes off: depth tested, not blended, colour written, the test
// one that lets nearer surfaces through. The game draws the player's car body like this in some frames
// (SportCarSkinPC3: z write 0, func 4, blend 0), so the copy into the readable depth skipped it and the
// effects saw the road and the cockpit through the body (captures 276, 279-281).
bool opaqueWithoutDepthWrite(IDirect3DDevice9* device) {
    DWORD z = FALSE, zwrite = TRUE, blend = TRUE, cw = 0, func = D3DCMP_ALWAYS;
    device->GetRenderState(D3DRS_ZENABLE, &z);
    device->GetRenderState(D3DRS_ZWRITEENABLE, &zwrite);
    device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    device->GetRenderState(D3DRS_COLORWRITEENABLE, &cw);
    device->GetRenderState(D3DRS_ZFUNC, &func);
    return z != D3DZB_FALSE && !zwrite && !blend && (cw & 0x7) &&
           (func == D3DCMP_LESS || func == D3DCMP_LESSEQUAL || func == D3DCMP_EQUAL);
}

void tagStencil(IDirect3DDevice9* device, DWORD value, DWORD mask);
void untagStencil(IDirect3DDevice9* device);
DWORD materialId(const void* shader, bool depthWrite, bool additive);
bool stencilTagged();
char g_carFrameLine[700] = {};
const char* g_copyResult = "";
int g_carFrameLines = 0;
// F12's frame: occlusion queries count the samples the car draw wrote in the game's (MSAA) target and the pixels
// its copy wrote into the readable depth (capture 300: every car draw copied with depth writes on, the shell still
// missing from the readable depth). After the first car copy, Clears and draws straight into the readable depth
// are logged too (something overwriting the copy).
IDirect3DQuery9* g_carQuery[2] = {};
bool g_carQueryRunning[2] = {};
unsigned g_carCopiesThisFrame = 0;
bool g_carSeenThisFrame = false;
bool g_carFrameIsCar = false;
DWORD g_carFrameZWrite = 0;
// The viewport and depth bias of the game's draw and of its copy (raw bits), and the draw's place in the frame.
char g_carFrameReal[160] = {}, g_carFrameCopy[160] = {};
unsigned g_frameDrawIndex = 0;

void describeDepthState(IDirect3DDevice9* device, char* out, size_t size) {
    D3DVIEWPORT9 vp{};
    device->GetViewport(&vp);
    DWORD bias = 0, slope = 0, clip = 0;
    device->GetRenderState(D3DRS_DEPTHBIAS, &bias);
    device->GetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, &slope);
    device->GetRenderState(D3DRS_CLIPPLANEENABLE, &clip);
    sprintf_s(out, size, "viewport %lu,%lu %lux%lu z %.4f..%.4f, bias 0x%08lx slope 0x%08lx, clip planes 0x%lx", vp.X, vp.Y, vp.Width, vp.Height, vp.MinZ,
              vp.MaxZ, bias, slope, clip);
}
int g_carAfterLines = 0;

IDirect3DQuery9* carQuery(IDirect3DDevice9* device, int which) {
    if (!g_carQuery[which]) device->CreateQuery(D3DQUERYTYPE_OCCLUSION, &g_carQuery[which]);
    return g_carQuery[which];
}

void carQueryBegin(IDirect3DDevice9* device, int which) {
    if (IDirect3DQuery9* q = carQuery(device, which)) {
        q->Issue(D3DISSUE_BEGIN);
        g_carQueryRunning[which] = true;
    }
}

void carQueryEnd(int which) {
    if (!g_carQueryRunning[which] || !g_carQuery[which]) return;
    g_carQuery[which]->Issue(D3DISSUE_END);
    g_carQueryRunning[which] = false;
}


// F12's frame, LateCopy: the device's state at our entry detour and where the copy is made (d3d9 + 5), after
// the hooks behind ours. What differs is what such a hook changed for the real draw.
struct StateSnap {
    const void* vs = nullptr;
    const void* ps = nullptr;
    const void* vb = nullptr;
    UINT offset = 0, stride = 0;
    const void* ib = nullptr;
    const void* decl = nullptr;
    DWORD states[8] = {};
    uint32_t vsConstants = 0, psConstants = 0;
};
StateSnap g_carFrameEntry;
char g_carFrameLate[240] = {};

template <typename T>
const void* peek(T* object) {
    if (object) object->Release(); // only compared
    return object;
}

uint32_t hashFloats(const float* values, size_t count) {
    uint32_t h = 2166136261u;
    const auto* bytes = reinterpret_cast<const unsigned char*>(values);
    for (size_t i = 0; i < count * sizeof(float); i++) h = (h ^ bytes[i]) * 16777619u;
    return h;
}

void snapState(IDirect3DDevice9* device, StateSnap& out) {
    IDirect3DVertexShader9* vs = nullptr;
    IDirect3DPixelShader9* ps = nullptr;
    IDirect3DVertexBuffer9* vb = nullptr;
    IDirect3DIndexBuffer9* ib = nullptr;
    IDirect3DVertexDeclaration9* decl = nullptr;
    device->GetVertexShader(&vs);
    device->GetPixelShader(&ps);
    device->GetStreamSource(0, &vb, &out.offset, &out.stride);
    device->GetIndices(&ib);
    device->GetVertexDeclaration(&decl);
    out.vs = peek(vs);
    out.ps = peek(ps);
    out.vb = peek(vb);
    out.ib = peek(ib);
    out.decl = peek(decl);
    static const D3DRENDERSTATETYPE kStates[8] = {D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ZFUNC, D3DRS_CULLMODE,
                                                  D3DRS_ALPHATESTENABLE, D3DRS_ALPHABLENDENABLE, D3DRS_COLORWRITEENABLE, D3DRS_STENCILENABLE};
    for (int i = 0; i < 8; i++) device->GetRenderState(kStates[i], &out.states[i]);
    float constants[256 * 4];
    device->GetVertexShaderConstantF(0, constants, 256);
    out.vsConstants = hashFloats(constants, 256 * 4);
    device->GetPixelShaderConstantF(0, constants, 32);
    out.psConstants = hashFloats(constants, 32 * 4);
}

void describeStateChange(const StateSnap& a, const StateSnap& b, char* out, size_t size) {
    static const char* kNames[8] = {"z", "z write", "z func", "cull", "alpha test", "blend", "colour writes", "stencil"};
    out[0] = 0;
    auto add = [&](const char* what) {
        if (out[0]) strcat_s(out, size, ", ");
        strcat_s(out, size, what);
    };
    if (a.vs != b.vs) add("vertex shader");
    if (a.vsConstants != b.vsConstants) add("vertex shader constants");
    if (a.ps != b.ps) add("pixel shader");
    if (a.psConstants != b.psConstants) add("pixel shader constants");
    if (a.vb != b.vb || a.offset != b.offset || a.stride != b.stride) add("vertex buffer");
    if (a.ib != b.ib) add("index buffer");
    if (a.decl != b.decl) add("vertex declaration");
    for (int i = 0; i < 8; i++) {
        if (a.states[i] != b.states[i]) add(kNames[i]);
    }
    if (!out[0]) strcpy_s(out, size, "the same state");
}

// LateCopy (hook.cpp): around the copy made at d3d9 + 5.
void onLateDraw(IDirect3DDevice9* device, bool before) {
    if (!g_carFrameLine[0]) return;
    hook::InternalScope internal;
    if (before) {
        StateSnap now;
        snapState(device, now);
        char change[200];
        describeStateChange(g_carFrameEntry, now, change, sizeof(change));
        sprintf_s(g_carFrameLate, "at d3d9 after the hooks behind ours: %s", change);
    } else if (!g_carQueryRunning[0]) {
        carQueryBegin(device, 0); // the real draw (d3d9's body, after this) counted again
    }
}

// Waits for the count (F12's frame only, a few dozen draws). -1: no answer.
long carQueryResult(int which) {
    if (!g_carQuery[which]) return -1;
    DWORD pixels = 0;
    for (int i = 0; i < 2000000; i++) {
        const HRESULT hr = g_carQuery[which]->GetData(&pixels, sizeof(pixels), D3DGETDATA_FLUSH);
        if (hr == S_OK) return static_cast<long>(pixels);
        if (hr != S_FALSE) return -1;
    }
    return -1;
}

void releaseCarQueries() {
    for (auto*& q : g_carQuery) gfx::release(q);
    g_carQueryRunning[0] = g_carQueryRunning[1] = false;
}

bool g_carCopyTagged = false; // the forced copy tagged the stencil itself (put back in onRedrawEnd)
msaa::DepthOnlyPass g_carDepthPass; // without MSAA: the player's car body once more into the game's depth
unsigned g_carDepthPasses = 0;      // ... how many (logged once per map)

// Without MSAA the effects read the game's own depth (INTZ), which lacks the player's car body when the game
// draws it opaque without depth writes (the same draws as with MSAA). The draw is made once more with colour
// writes off and depth writes on: the image stays the game's own (forcing depth writes in the game's draw
// would also hide the body's own back faces, which the game draws over each other), only the depth changes.
bool carDepthPassBegin(IDirect3DDevice9* device) {
    if (!g_scene.inMainCamera || g_msaa.active || hook::foreignDrawCaller() || !Config::get().settings.enabled) return false;
    const uintptr_t player = engine::playerCarItem();
    if (!player || engine::currentItem() != player || !opaqueWithoutDepthWrite(device)) return false;
    IDirect3DSurface9* ds = nullptr;
    device->GetDepthStencilSurface(&ds);
    if (ds) ds->Release();
    if (!ds || !depth::textureFor(ds)) return false; // not the readable depth: nothing of ours reads it
    msaa::beginDepthOnly(device, g_carDepthPass);
    g_carCopyTagged = false;
    if (materialsWanted() && !stencilTagged()) {
        tagStencil(device, g_idFrame ? materialId(engine::currentShader(), true, false) : static_cast<DWORD>(engine::currentMaterial()), 0xFF);
        g_carCopyTagged = true;
    }
    g_carDepthPasses++;
    static int s_map = -1;
    if (s_map != engine::mapLoads()) {
        s_map = engine::mapLoads();
        wchar_t file[512] = {};
        if (!engine::materialFile(engine::currentShader(), file, 512)) wcscpy_s(file, L"(no shader file)");
        TMVS_LOG("car: your car's draw under %ls is opaque without depth writes: drawn once more into the depth (no MSAA)", file);
    }
    return true;
}

// A booster pad's decal blended over the road (SRCALPHA) without an alpha test: its copy into the
// readable depth tags only what it draws visibly (alpha above 1/8), not the clear rim of its quad. The
// game's own draw keeps its states (its look is unchanged). TMUF's turbo pads are alpha-tested already.
bool g_padAlphaTest = false;
DWORD g_padAlphaSaved[3] = {};

// A booster pad's draw without depth writes of its own (selflit::padCopyWritesDepth); once a map its states in
// tmvs.log. Scenery glass the same way (engine::currentSceneryGlass: the roof panels over the sky).
bool padWithoutDepthWrite(IDirect3DDevice9* device) {
    if (!(engine::currentSelfLit() || engine::currentSceneryGlass()) || hook::foreignDrawCaller()) return false;
    selflit::PadStates s;
    device->GetRenderState(D3DRS_ZENABLE, &s.zEnable);
    device->GetRenderState(D3DRS_ZWRITEENABLE, &s.zWrite);
    device->GetRenderState(D3DRS_ZFUNC, &s.zFunc);
    device->GetRenderState(D3DRS_ALPHABLENDENABLE, &s.blend);
    device->GetRenderState(D3DRS_SRCBLEND, &s.srcBlend);
    device->GetRenderState(D3DRS_DESTBLEND, &s.destBlend);
    device->GetRenderState(D3DRS_COLORWRITEENABLE, &s.colourWrite);
    const bool write = selflit::padCopyWritesDepth(s);
    const int kind = engine::currentSelfLit() ? 0 : 1; // a pad, scenery glass: each once a map
    static int s_map[2] = {-1, -1};
    static int s_lines[2] = {};
    if (!s.zWrite && s_map[kind] != engine::mapLoads() && s_lines[kind] < 16) {
        s_map[kind] = engine::mapLoads();
        s_lines[kind]++;
        DWORD test = 0, ref = 0;
        device->GetRenderState(D3DRS_ALPHATESTENABLE, &test);
        device->GetRenderState(D3DRS_ALPHAREF, &ref);
        wchar_t file[512] = {};
        if (!engine::materialFile(engine::currentShader(), file, 512)) wcscpy_s(file, L"(no shader file)");
        TMVS_LOG("pads: %s drawn without depth writes (%ls: z %lu func %lu, blend %lu (%lu/%lu), alpha test %lu ref %lu): %s",
                 kind ? "scenery glass" : "a booster pad", file,
                 s.zEnable, s.zFunc, s.blend, s.srcBlend, s.destBlend, test, ref & 0xff,
                 write ? "its copy into the readable depth writes its depth (the effects see it, not what lies behind it)"
                       : "left out of the readable depth (added light or no depth test)");
    }
    return write;
}

void padCopyAlphaTest(IDirect3DDevice9* device, bool depthWrite) {
    g_padAlphaTest = false;
    if ((!stencilTagged() && !depthWrite) || !(engine::currentSelfLit() || engine::currentSceneryGlass())) return;
    DWORD blend = FALSE, src = 0, test = FALSE;
    device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    device->GetRenderState(D3DRS_SRCBLEND, &src);
    device->GetRenderState(D3DRS_ALPHATESTENABLE, &test);
    if (!blend || src != D3DBLEND_SRCALPHA || test) return;
    device->GetRenderState(D3DRS_ALPHATESTENABLE, &g_padAlphaSaved[0]);
    device->GetRenderState(D3DRS_ALPHAFUNC, &g_padAlphaSaved[1]);
    device->GetRenderState(D3DRS_ALPHAREF, &g_padAlphaSaved[2]);
    device->SetRenderState(D3DRS_ALPHATESTENABLE, TRUE);
    device->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATER);
    device->SetRenderState(D3DRS_ALPHAREF, 0x20);
    g_padAlphaTest = true;
}

void padCopyAlphaTestEnd(IDirect3DDevice9* device) {
    if (!g_padAlphaTest) return;
    device->SetRenderState(D3DRS_ALPHATESTENABLE, g_padAlphaSaved[0]);
    device->SetRenderState(D3DRS_ALPHAFUNC, g_padAlphaSaved[1]);
    device->SetRenderState(D3DRS_ALPHAREF, g_padAlphaSaved[2]);
    g_padAlphaTest = false;
}

// The game's own draw of such a pad (all paths, with MSAA or without): the stencil bit is written wherever
// the quad passes, even at alpha 0, so its clear rim lit up as a shadowless rectangle around the pad. The
// draw gets the same alpha test (> 0x20), put back in onDrawDone: its colour only loses pixels that were
// (nearly) clear anyway.
bool g_padDrawAlphaTest = false;
DWORD g_padDrawAlphaSaved[3] = {};

void padDrawAlphaTest(IDirect3DDevice9* device) {
    DWORD blend = FALSE, src = 0, test = FALSE;
    device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    device->GetRenderState(D3DRS_SRCBLEND, &src);
    device->GetRenderState(D3DRS_ALPHATESTENABLE, &test);
    if (!blend || src != D3DBLEND_SRCALPHA || test) return;
    g_padDrawAlphaSaved[0] = test;
    device->GetRenderState(D3DRS_ALPHAFUNC, &g_padDrawAlphaSaved[1]);
    device->GetRenderState(D3DRS_ALPHAREF, &g_padDrawAlphaSaved[2]);
    device->SetRenderState(D3DRS_ALPHATESTENABLE, TRUE);
    device->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATER);
    device->SetRenderState(D3DRS_ALPHAREF, 0x20);
    g_padDrawAlphaTest = true;
}

void padDrawAlphaTestEnd(IDirect3DDevice9* device) {
    if (!g_padDrawAlphaTest) return;
    device->SetRenderState(D3DRS_ALPHATESTENABLE, g_padDrawAlphaSaved[0]);
    device->SetRenderState(D3DRS_ALPHAFUNC, g_padDrawAlphaSaved[1]);
    device->SetRenderState(D3DRS_ALPHAREF, g_padDrawAlphaSaved[2]);
    g_padDrawAlphaTest = false;
}

// The road-surface pad (selflit::padIsRoadSurface): its own draw writes depth while the effects are on, so the
// floodlight glows drawn after it and below it stay hidden (my capture 429). Its states otherwise as the game
// set them (selflit::padCopyWritesDepth: depth test on, colour written, not added light). Put back in
// onDrawDone. Once a map in tmvs.log.
bool g_padDrawDepth = false;

void padDrawWritesDepth(IDirect3DDevice9* device) {
    g_padDrawDepth = false;
    if (!g_scene.inMainCamera || !engine::currentSelfLit() || hook::foreignDrawCaller() || !Config::get().settings.enabled) return;
    const void* shader = engine::currentShader();
    static std::unordered_map<const void*, bool> s_road;
    static int s_map = -1;
    if (s_map != engine::mapLoads()) {
        s_map = engine::mapLoads();
        s_road.clear();
    }
    auto it = s_road.find(shader);
    if (it == s_road.end()) {
        wchar_t file[512] = {};
        const bool road = engine::materialFile(shader, file, 512) && selflit::padIsRoadSurface(file);
        if (road) TMVS_LOG("pads: %ls is the road surface itself: its draw writes depth (the floodlight glows behind it stay hidden)", file);
        it = s_road.emplace(shader, road).first;
    }
    if (!it->second) return;
    selflit::PadStates s;
    device->GetRenderState(D3DRS_ZENABLE, &s.zEnable);
    device->GetRenderState(D3DRS_ZWRITEENABLE, &s.zWrite);
    device->GetRenderState(D3DRS_ZFUNC, &s.zFunc);
    device->GetRenderState(D3DRS_ALPHABLENDENABLE, &s.blend);
    device->GetRenderState(D3DRS_SRCBLEND, &s.srcBlend);
    device->GetRenderState(D3DRS_DESTBLEND, &s.destBlend);
    device->GetRenderState(D3DRS_COLORWRITEENABLE, &s.colourWrite);
    if (!selflit::padCopyWritesDepth(s)) return;
    device->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
    g_padDrawDepth = true;
}

void padDrawWritesDepthEnd(IDirect3DDevice9* device) {
    if (!g_padDrawDepth) return;
    device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    g_padDrawDepth = false;
}

bool onRedrawBegin(IDirect3DDevice9* device) {
    carQueryEnd(0); // the game's own draw is done
    // A brighter ghost first (the same targets), then the copy into the readable depth.
    if (ghostRedrawBegin(device)) return true;
    if (!g_msaaCopyDone && !g_msaa.active) {
        g_msaaCopyDone = true; // once per draw, as the copy
        hook::InternalScope internal;
        const bool pass = carDepthPassBegin(device);
        g_copyResult = pass ? "drawn once more into the depth (no MSAA)" : "no MSAA, left as it is";
        return pass;
    }
    if (g_msaaCopyDone || !g_msaa.active || !g_scene.inMainCamera) return false;
    // Effects off (F7): only the anti-aliasing runs, nothing reads the depth, so no second draw.
    if (!Config::get().settings.enabled) return false;
    g_msaaCopyDone = true;
    hook::InternalScope internal;
    msaaAlphaToCoverageOff(device); // the copy keeps the alpha test as it is
    IDirect3DSurface9* ds = nullptr;
    device->GetDepthStencilSurface(&ds);
    if (ds) ds->Release();
    const uintptr_t player = engine::playerCarItem();
    const bool playerCar = player && engine::currentItem() == player && !hook::foreignDrawCaller();
    if (!ds || ds != msaa::targets().depth) {
        if (playerCar) logPlayerCarCopy(device, "not copied: another depth buffer is bound");
        g_copyResult = "not copied: another depth buffer";
        return false;
    }
    g_msaa.draws++;
    // The player's car drawn opaque without depth writes: copied with them on, so the effects see the body.
    // Glass and the other blended passes stay out (blended). Every other such draw is only counted.
    const bool opaqueNoWrite = opaqueWithoutDepthWrite(device);
    // A booster pad drawn without depth writes (TMUF's TurboRoulette, the road surface itself): copied with
    // them on, so the effects see the pad and not the sea below it (selflit::padCopyWritesDepth).
    const bool padForced = !playerCar && padWithoutDepthWrite(device);
    const bool forced = (playerCar && opaqueNoWrite) || padForced;
    if (opaqueNoWrite && !playerCar && !padForced) g_msaa.opaqueNoWrite++;
    if (!forced && !msaa::writesDepthOrStencil(device)) {
        if (playerCar) logPlayerCarCopy(device, "not copied: writes neither depth nor stencil");
        g_copyResult = opaqueNoWrite ? "not copied: opaque without depth writes, not your car" : "not copied: writes neither depth nor stencil";
        return false;
    }
    if (playerCar) logPlayerCarCopy(device, forced ? "copied with depth writes on (the game's off)" : "copied");
    QueryPerformanceCounter(&g_msaa.copyStart);
    if (!msaa::beginDepthCopy(device, g_msaa.depth, g_msaa.copy, forced)) {
        if (playerCar) logPlayerCarCopy(device, "not copied: the copy could not start");
        g_copyResult = "not copied: the copy could not start";
        return false;
    }
    hook::setRedrawForOtherMods(true); // another mod's hook behind ours sees the game's target in the copy too
    hook::setBareRedraws(Config::get().copyPastMods);
    hook::setLateCopy(Config::get().lateCopy);
    g_copyResult = padForced ? (engine::currentSelfLit() ? "copied, depth writes on (a booster pad)" : "copied, depth writes on (scenery glass)")
                   : forced ? "copied, depth writes forced on" : "copied";
    if (g_carFrameLine[0]) {
        g_carCopiesThisFrame++;
        describeDepthState(device, g_carFrameCopy, sizeof(g_carFrameCopy));
        hook::InternalScope queryScope;
        carQueryBegin(device, 1);
    }
    // Its material id as a draw with depth writes gets it (onDraw tagged nothing: no depth writes).
    g_carCopyTagged = false;
    if (forced && !padForced && materialsWanted() && !stencilTagged()) {
        tagStencil(device, g_idFrame ? materialId(engine::currentShader(), true, false) : static_cast<DWORD>(engine::currentMaterial()), 0xFF);
        g_carCopyTagged = true;
    }
    if (forced && !padForced) g_msaa.carForced++;
    if (padForced) g_msaa.padForced++;
    padCopyAlphaTest(device, padForced);
    g_msaa.copies++;
    return true;
}

void onRedrawEnd(IDirect3DDevice9* device) {
    if (ghostRedrawEnd(device)) return;
    hook::InternalScope internal;
    carQueryEnd(1);
    if (g_carCopyTagged) {
        untagStencil(device); // the game's stencil states again, as onDraw left them
        g_carCopyTagged = false;
    }
    padCopyAlphaTestEnd(device);
    if (g_carDepthPass.active) {
        msaa::endDepthOnly(device, g_carDepthPass);
        return;
    }
    hook::setRedrawForOtherMods(false);
    msaa::endDepthCopy(device, g_msaa.copy);
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    g_msaa.copyCpuMs += static_cast<double>(now.QuadPart - g_msaa.copyStart.QuadPart) * 1000.0 / static_cast<double>(g_frequency.QuadPart);
}

// Coverage mips (msaa::makeCoverageTexture): a cut-out with hard alpha (no texel in between, as 1-bit
// DXT1; msaaBeforeDraw judges it) drawn with alpha to coverage gets, for the
// draw, a copy of its stage-0 texture whose smaller mip levels keep the holes' share, read half a mip
// level softer. The grates beside Stadium's road, its roof grids and light frames: 1-bit alpha in
// every level, so far away their holes crawled and popped (my screen 367 and its capture's depth).
// The depth copy of the draw (onRedrawBegin) runs with the same texture and states, so the readable
// depth takes the same alpha (cut at the game's own reference). The shadow casters record the game's
// texture (coverageHide), their shadows stay as they were. Made once per texture, at most one a frame
// (the game's texture until then), in video memory: released before a Reset and at a map change.
constexpr float kCoverageBias = 0.5f;      // mip levels softer: the grid at a texel a pixel is where it crawls
constexpr double kCoverageBudgetMB = 96.0; // all copies together
struct CoverageCopies {
    // The game's texture (AddRef'd while kept, so its address isn't reused) and its copy (null: none).
    std::unordered_map<IDirect3DBaseTexture9*, IDirect3DTexture9*> made;
    int map = -1;
    double megabytes = 0.0;
    unsigned builtFrame = ~0u;
    int lines = 0;
    // The draw being made.
    IDirect3DBaseTexture9* saved = nullptr; // the game's texture on stage 0 (AddRef'd until put back)
    IDirect3DTexture9* bound = nullptr;     // its copy, bound instead
    DWORD savedBias = 0, bias = 0;
    unsigned draws = 0;                     // since the last log line
} g_coverage;

void coverageRelease() {
    for (auto& entry : g_coverage.made) {
        IDirect3DBaseTexture9* source = entry.first;
        if (source) source->Release();
        gfx::release(entry.second);
    }
    g_coverage.made.clear();
    g_coverage.megabytes = 0.0;
}

const char* formatName(D3DFORMAT format) {
    switch (format) {
    case D3DFMT_DXT1: return "DXT1";
    case D3DFMT_DXT2: return "DXT2";
    case D3DFMT_DXT3: return "DXT3";
    case D3DFMT_DXT4: return "DXT4";
    case D3DFMT_DXT5: return "DXT5";
    case D3DFMT_A8R8G8B8: return "A8R8G8B8";
    case D3DFMT_A1R5G5B5: return "A1R5G5B5";
    case D3DFMT_A4R4G4B4: return "A4R4G4B4";
    default: return "other";
    }
}

// The draw about to be made gets alpha to coverage: its texture's copy on stage 0.
void coverageAfterDraw(IDirect3DDevice9* device);

void coverageBind(IDirect3DDevice9* device) {
    coverageAfterDraw(device); // never two at once
    IDirect3DBaseTexture9* texture = nullptr;
    device->GetTexture(0, &texture);
    if (!texture) return;
    if (g_coverage.map != engine::mapLoads()) {
        coverageRelease();
        g_coverage.map = engine::mapLoads();
        g_coverage.lines = 0;
    }
    auto it = g_coverage.made.find(texture);
    if (it == g_coverage.made.end()) {
        // One a frame (a 1024 x 1024 texture takes a few ms), and within the budget.
        if (g_coverage.builtFrame == g_frame || g_coverage.megabytes >= kCoverageBudgetMB || g_coverage.made.size() >= 512) {
            texture->Release();
            return;
        }
        g_coverage.builtFrame = g_frame;
        LARGE_INTEGER start, end;
        QueryPerformanceCounter(&start);
        const char* why = nullptr;
        IDirect3DTexture9* copy = nullptr;
        {
            hook::InternalScope internal;
            copy = msaa::makeCoverageTexture(device, texture, &why);
        }
        QueryPerformanceCounter(&end);
        D3DSURFACE_DESC desc{};
        const DWORD levels = texture->GetLevelCount();
        if (texture->GetType() == D3DRTYPE_TEXTURE) static_cast<IDirect3DTexture9*>(texture)->GetLevelDesc(0, &desc);
        double mb = 0.0;
        if (copy) {
            for (UINT w = desc.Width, h = desc.Height, l = 0; l < levels; l++, w = std::max(1u, w / 2), h = std::max(1u, h / 2))
                mb += static_cast<double>(w) * h * 4.0 / (1024.0 * 1024.0);
            g_coverage.megabytes += mb;
        }
        texture->AddRef(); // kept with its copy until the map changes
        it = g_coverage.made.emplace(texture, copy).first;
        if (g_coverage.lines < 40) {
            g_coverage.lines++;
            wchar_t file[512] = {};
            if (!engine::materialFile(engine::currentShader(), file, 512)) wcscpy_s(file, L"(no shader file)");
            const double ms = static_cast<double>(end.QuadPart - start.QuadPart) * 1000.0 / static_cast<double>(g_frequency.QuadPart);
            if (copy)
                TMVS_LOG("msaa: coverage mips for %ls (%ux%u %s, %lu levels): made in %.1f ms, %.1f MB (%.0f MB in all)", file, desc.Width,
                         desc.Height, formatName(desc.Format), levels, ms, mb, g_coverage.megabytes);
            else
                TMVS_LOG("msaa: coverage mips for %ls (%ux%u %s): not made, %s; the game's mips", file, desc.Width, desc.Height,
                         formatName(desc.Format), why ? why : "?");
        }
    }
    IDirect3DTexture9* copy = it->second;
    if (!copy) {
        texture->Release();
        return;
    }
    hook::InternalScope internal;
    g_coverage.saved = texture; // its reference is held until coverageAfterDraw
    g_coverage.bound = copy;
    device->GetSamplerState(0, D3DSAMP_MIPMAPLODBIAS, &g_coverage.savedBias);
    float bias = 0.0f;
    memcpy(&bias, &g_coverage.savedBias, sizeof(bias));
    bias += kCoverageBias;
    memcpy(&g_coverage.bias, &bias, sizeof(bias));
    device->SetTexture(0, copy);
    device->SetSamplerState(0, D3DSAMP_MIPMAPLODBIAS, g_coverage.bias);
    g_coverage.draws++;
}

// The game's texture and bias back while another part of the mod records the draw (the shadow casters).
bool coverageHide(IDirect3DDevice9* device) {
    if (!g_coverage.bound) return false;
    hook::InternalScope internal;
    device->SetTexture(0, g_coverage.saved);
    device->SetSamplerState(0, D3DSAMP_MIPMAPLODBIAS, g_coverage.savedBias);
    return true;
}

void coverageShow(IDirect3DDevice9* device) {
    if (!g_coverage.bound) return;
    hook::InternalScope internal;
    device->SetTexture(0, g_coverage.bound);
    device->SetSamplerState(0, D3DSAMP_MIPMAPLODBIAS, g_coverage.bias);
}

void coverageAfterDraw(IDirect3DDevice9* device) {
    if (!g_coverage.bound) return;
    hook::InternalScope internal;
    device->SetTexture(0, g_coverage.saved);
    device->SetSamplerState(0, D3DSAMP_MIPMAPLODBIAS, g_coverage.savedBias);
    gfx::release(g_coverage.saved);
    g_coverage.bound = nullptr;
}

// MSAA, before each draw of the camera: an alpha-tested draw that isn't blended (fences, grids,
// leaves) gets alpha to coverage, its cut-out edges soft as the geometry's, and coverage mips.
void msaaBeforeDraw(IDirect3DDevice9* device) {
    msaaAlphaToCoverageOff(device);
    if (!g_msaa.active || !g_scene.inMainCamera) return;
    IDirect3DSurface9* ds = nullptr;
    device->GetDepthStencilSurface(&ds);
    if (ds) ds->Release();
    if (ds && ds != msaa::targets().depth) {
        // A depth buffer of the game's own beside the multisampled image: Direct3D draws nothing then
        // (the two must have the same samples). Not seen in my traces; the log says so if it happens.
        static bool s_logged = false;
        IDirect3DSurface9* rt = nullptr;
        if (!s_logged) device->GetRenderTarget(0, &rt);
        if (rt) {
            if (multisampledTarget(rt)) {
                s_logged = true;
                D3DSURFACE_DESC desc{};
                ds->GetDesc(&desc);
                TMVS_LOG("msaa: the game drew into the multisampled image with a depth buffer of its own (%ux%u format %u): those draws are lost",
                         desc.Width, desc.Height, static_cast<unsigned>(desc.Format));
            }
            rt->Release();
        }
    }
    if (!g_msaa.alphaToCoverage) return;
    DWORD alphaTest = FALSE, blend = FALSE, func = D3DCMP_ALWAYS, ref = 0;
    device->GetRenderState(D3DRS_ALPHATESTENABLE, &alphaTest);
    if (!alphaTest) return;
    device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    if (blend) return;
    if (!ds || ds != msaa::targets().depth) return;
    // Only cut-outs (fences, grids, leaves): the texture's alpha must be a mask, else ATOC makes the
    // whole surface see-through (TMUF's turbo pads, capture 237). Judged once per texture and map.
    device->GetRenderState(D3DRS_ALPHAFUNC, &func);
    device->GetRenderState(D3DRS_ALPHAREF, &ref);
    if (func != D3DCMP_GREATER && func != D3DCMP_GREATEREQUAL) return;
    // Never the cars (Vehicles\..., the player's and the ghosts'): a car skin's alpha is a specular / reflection mask,
    // not a cut-out, and ATOC made the player's own car see-through (screen 270, A01, the road showing through the
    // body). And only real cut-outs: an alpha test with a low reference (below 32) only drops what is nearly empty.
    {
        const engine::Material m = engine::currentMaterial();
        const bool car = m == engine::Material::Car || m == engine::Material::Glass || engine::isVehicleDraw();
        if (car || (ref & 0xff) < 32) {
            static std::set<std::pair<const void*, bool>> s_seen;
            static int s_lines = 0;
            if (s_lines < 30 && s_seen.insert({engine::currentShader(), car}).second) {
                s_lines++;
                wchar_t file[512] = {};
                if (!engine::materialFile(engine::currentShader(), file, 512)) wcscpy_s(file, L"(no shader file)");
                TMVS_LOG("msaa: alpha-tested %ls (ref %lu): %s, no alpha to coverage", file, ref & 0xff,
                         car ? "a car's material" : "reference too low for a cut-out");
            }
            return;
        }
    }
    int kind = 0;
    {
        // 0 not a cut-out, 1 a cut-out, 2 a cut-out with hard alpha (no texel in between: 1-bit, the grates)
        static std::unordered_map<uint64_t, int> s_cutout;
        static int s_map = -1, s_lines = 0;
        if (s_map != engine::mapLoads()) {
            s_map = engine::mapLoads();
            s_cutout.clear();
            s_lines = 0;
        }
        IDirect3DBaseTexture9* texture = nullptr;
        device->GetTexture(0, &texture);
        if (!texture) return;
        const uint64_t key = (static_cast<uint64_t>(reinterpret_cast<uintptr_t>(texture)) << 8) ^ (ref & 0xff);
        auto it = s_cutout.find(key);
        if (it == s_cutout.end()) {
            double share = -1.0;
            const bool cutout = msaa::cutoutTexture(texture, ref & 0xff, &share);
            kind = !cutout ? 0 : share <= 0.0 ? 2 : 1;
            if (s_cutout.size() < 4096) s_cutout.emplace(key, kind);
            if (s_lines < 40) {
                s_lines++;
                wchar_t file[512] = {};
                if (!engine::materialFile(engine::currentShader(), file, 512)) wcscpy_s(file, L"(no shader file)");
                if (share < 0.0)
                    TMVS_LOG("msaa: alpha-tested %ls (ref %lu): texture alpha not readable, no alpha to coverage", file, ref & 0xff);
                else
                    TMVS_LOG("msaa: alpha-tested %ls (ref %lu): %.0f%% of its visible texels see-through, %s", file, ref & 0xff, share * 100.0,
                             cutout ? "alpha to coverage" : "not a cut-out, no alpha to coverage");
            }
            texture->Release();
            if (!cutout) return;
        } else {
            texture->Release();
            kind = it->second;
            if (!kind) return;
        }
    }
    device->SetRenderState(D3DRS_ADAPTIVETESS_Y, msaa::kAlphaToCoverage);
    g_msaa.atocSet = true;
    g_msaa.atocDraws++;
    // Coverage mips only for hard alpha: its own mip levels are masks (leaves and the like with soft edges keep the game's).
    if (kind == 2) coverageBind(device);
}

// At the main camera's start: the float target stands in for the game's.
void beginHdr(IDirect3DDevice9* device, IDirect3DSurface9* rt) {
    g_hdrValid = false;
    g_hdrAddedValid = false;
    g_hdrAddedActive = false;
    g_hdrAddedBound = false;
    g_gbufValid = false;
    g_gbufActive = false;
    g_gbufLightValid = false;
    g_gbufLightActive = false;
    g_rs.active = false;
    const Settings& s = Config::get().settings;
    // Effects off with Anti-aliasing On: the camera still draws into the MSAA targets and is resolved
    // into the game's image, nothing else runs (the game's own MSAA stays off since the start, and
    // turning it back on would need a device reset). Only where MSAA itself can run.
    bool msaaOnly = !s.enabled && s.antiAliasing >= 1 && s.renderScale >= 0.99f && !modules::upscaleOnly(s.renderScale, s.enabled) && s.gameHdr &&
                    !g_hdrGame && rt && !hook::eyeProvider() && hdrSupported(device);
    if (msaaOnly) {
        D3DSURFACE_DESC desc{};
        rt->GetDesc(&desc);
        D3DMULTISAMPLE_TYPE samples = D3DMULTISAMPLE_NONE;
        msaaOnly = msaaWhyNot(device, s, desc.Width, desc.Height, false, &samples) == nullptr;
        // The resolve's shaders: the pipeline may never have started with the effects off.
        if (msaaOnly && !g_pipeline.ready() && (g_pipelineFailed || !g_pipeline.init(device, g_dev.shaderDir))) {
            g_pipelineFailed = true;
            msaaOnly = false;
        }
    }
    {
        // Which way the game's image goes with the effects off (each change, a limited number of lines).
        static int s_last = -1, s_lines = 0;
        const int now = s.enabled ? -1 : (msaaOnly ? 1 : 0);
        if (now >= 0 && now != s_last && s_lines < 20) {
            s_lines++;
            TMVS_LOG(now ? "anti-aliasing: effects off, MSAA still draws the game's image (nothing else runs)"
                         : "anti-aliasing: effects off, the game's image as it draws it (no MSAA: Anti-aliasing off or MSAA not possible)");
        }
        if (now >= 0) s_last = now;
    }
    if ((!s.enabled && !modules::upscaleOnly(s.renderScale, s.enabled) && !msaaOnly) || !s.gameHdr || g_hdrGame || !rt || !g_pipeline.ready() ||
        !hdrSupported(device))
        return;
    // VR: the VR mod draws the eyes into its own targets. The float target took the camera's image
    // away from them and the headset showed black (jiink's test with Game HDR on); Render scale goes
    // the same way. Both stay off while the VR mod gives eyes.
    if (hook::eyeProvider()) {
        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            TMVS_LOG("hdr: Game HDR and Render scale are off while the VR mod draws the eyes (the headset would get no image)");
        }
        return;
    }
    // RenderScale: a second camera into the same target in this frame (at a map's start a small 3D
    // view in the corner, 480x272 at 2039,1138 on a 1440p screen) draws straight into the game's
    // target at full size: the first camera's image is already shaded there (the effects don't run
    // twice on one target), and the float target keeps the scaled size instead of switching back
    // and forth (which turned the scaling off for seconds at every map start).
    if (s.renderScale < 0.99f && g_rs.sceneScaled && g_scene.mainRenders > 1 && rt == g_hdrLastGame) {
        g_rs.counts.secondCameras++;
        static int s_map = -1;
        if (s_map != engine::mapLoads()) {
            s_map = engine::mapLoads();
            TMVS_LOG("render scale: a second camera into the screen in the same frame: drawn at full size straight into the game's image, the "
                     "main camera stays scaled");
        }
        return;
    }
    D3DSURFACE_DESC desc{};
    rt->GetDesc(&desc);
    // RenderScale: the float target at the scaled size (at least 320 x 200, as a main camera).
    const char* fullWhy = nullptr;
    const float scale = renderScaleNow(s, &fullWhy);
    UINT width = desc.Width, height = desc.Height;
    if (scale < 1.0f) {
        width = static_cast<UINT>(desc.Width * scale + 0.5f);
        height = static_cast<UINT>(desc.Height * scale + 0.5f);
        width = width < 320 ? 320 : (width > desc.Width ? desc.Width : width);
        height = height < 200 ? 200 : (height > desc.Height ? desc.Height : height);
    }
    const bool scaled = width != desc.Width || height != desc.Height;
    {
        // Each change of the size, and why it is the full size (a limited number of lines; nothing
        // while the render scale stays 1).
        static UINT s_lastWidth = 0;
        static const char* s_lastWhy = nullptr;
        static int s_lines = 0;
        const bool changed = scaled ? width != s_lastWidth : (fullWhy != s_lastWhy || s_lastWidth != 0);
        if (changed && s_lines < 40) {
            s_lines++;
            if (scaled) TMVS_LOG("render scale: the 3D image at %ux%u (%.2f of %ux%u), FSR 1 up to the screen", width, height, scale, desc.Width, desc.Height);
            else TMVS_LOG("render scale: full size (%s)", fullWhy ? fullWhy : "render scale 1");
        }
        s_lastWidth = scaled ? width : 0;
        s_lastWhy = scaled ? nullptr : fullWhy;
    }
    if (!g_hdrScene.create(device, width, height, D3DFMT_A16B16G16R16F)) return;
    g_rs.sceneScaled = scaled;
    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        TMVS_LOG("hdr: the main camera draws into a float target (%ux%u)", width, height);
    }
    hook::InternalScope internal;
    // SetRenderTarget resets the viewport and the scissor rect: the game's stay.
    D3DVIEWPORT9 viewport{};
    RECT scissor{};
    device->GetViewport(&viewport);
    device->GetScissorRect(&scissor);
    // MSAA: the multisampled targets stand in from here (sceneTarget, addedTarget), the float ones
    // take their resolve at the camera's end.
    msaaBegin(device, s, width, height, scaled);
    // The added light starts at 0 (the whole target: no scissor test for the Clear).
    if (g_hdrAdded.create(device, width, height, D3DFMT_A16B16G16R16F) && SUCCEEDED(device->SetRenderTarget(0, addedTarget()))) {
        DWORD scissorTest = FALSE;
        device->GetRenderState(D3DRS_SCISSORTESTENABLE, &scissorTest);
        device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        g_hdrAddedActive = SUCCEEDED(device->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.0f, 0));
        device->SetRenderState(D3DRS_SCISSORTESTENABLE, scissorTest);
    }
    beginGBuffer(device, width, height);
    if (FAILED(device->SetRenderTarget(0, sceneTarget()))) {
        msaaAbandon(device);
        device->SetRenderTarget(0, rt);
        device->SetViewport(&viewport);
        device->SetScissorRect(&scissor);
        g_hdrAddedActive = false;
        g_gbufActive = false;
        g_gbufLightActive = false;
        return;
    }
    // The float target starts the camera as the game's own did. The game clears its target before
    // the camera begins (opaque black), so that clear never reached the float one, which kept the
    // last frames where nothing opaque is drawn: the sky. Some skies (B13-Obstacle, my test
    // 2026-10-17) blend over what is there by its alpha, and the float target doesn't cut the alpha
    // at 1 as the 8-bit one does: the sky added up frame after frame into the hundreds (its alpha
    // counted the frames since the map loaded) and Bloom made white blobs of it. Without a clear of
    // the game's this frame: opaque black, as the game's.
    {
        const bool cleared = g_clearedTop.target == rt && g_clearedTop.frame == g_frame;
        DWORD scissorTest = FALSE;
        device->GetRenderState(D3DRS_SCISSORTESTENABLE, &scissorTest);
        device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        // MSAA: its depth and stencil start as the game cleared the readable one before the camera.
        const DWORD flags = g_msaa.active ? D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL : D3DCLEAR_TARGET;
        device->Clear(0, nullptr, flags, cleared ? g_clearedTop.color : D3DCOLOR_ARGB(255, 0, 0, 0), g_msaa.clearZ, 0);
        device->SetRenderState(D3DRS_SCISSORTESTENABLE, scissorTest);
    }
    if (scaled) {
        g_rs.active = true;
        g_rs.fullWidth = desc.Width;
        g_rs.fullHeight = desc.Height;
        g_rs.width = width;
        g_rs.height = height;
        g_rs.logical = viewport;
        g_rs.device = scaledViewport(viewport);
        g_rs.logicalScissor = scissor;
        g_rs.deviceScissor = scaledRect(scissor);
        g_rs.cameraPretransformed = 0;
        g_rs.cameraPretransformedWhy = nullptr;
        g_rs.cameraMixed = 0;
        IDirect3DSurface9* ds = nullptr;
        device->GetDepthStencilSurface(&ds);
        if (ds) ds->Release();
        g_rs.depth = ds;
        g_rs.fullDepth = false;
        g_rs.scaledDepth = false;
        g_rs.counts.cameras++;
        if (g_scene.mainRenders == 1) perflog::renderScaled(static_cast<float>(width) / desc.Width);
        device->SetViewport(&g_rs.device);
        device->SetScissorRect(&g_rs.deviceScissor);
        // Textures as sharp as at the full size: the GPU picks mip levels by the pixels' size on
        // screen, which grew by 1 / scale (AMD's advice for FSR 1: a bias of log2(scale)).
        const float bias = log2f(static_cast<float>(width) / desc.Width);
        for (DWORD i = 0; i < 16; i++) {
            DWORD saved = 0;
            device->GetSamplerState(i, D3DSAMP_MIPMAPLODBIAS, &saved);
            memcpy(&g_rs.biasSaved[i], &saved, sizeof(saved));
            DWORD value = 0;
            memcpy(&value, &bias, sizeof(value));
            device->SetSamplerState(i, D3DSAMP_MIPMAPLODBIAS, value);
        }
    } else {
        device->SetViewport(&viewport);
        device->SetScissorRect(&scissor);
    }
    rt->AddRef();
    g_hdrGame = rt;
    g_hdrLastGame = rt;
}

// RenderScale's fallback: the scaled camera's image stretched into the game's target where the
// camera's viewport is (bilinear, unshaded, cut to 0..1 as GameHdr's resolve). The effects then run
// on it at the full size (a camera into part of the screen), or nothing does (the shaders off, the
// same target twice in a frame, a failure): the screen is never left without the camera's image.
void fillFromScaled(IDirect3DDevice9* device, IDirect3DSurface9* target) {
    if (!g_rs.pending || !target || !g_hdrScene.texture) return;
    g_rs.pending = false;
    g_rs.counts.fallbacks++;
    hook::InternalScope internal;
    const D3DVIEWPORT9& v = g_rs.logical;
    const RECT to = {static_cast<LONG>(v.X), static_cast<LONG>(v.Y), static_cast<LONG>(v.X + v.Width), static_cast<LONG>(v.Y + v.Height)};
    g_pipeline.beginStateSave(device);
    g_pipeline.stretchScene(device, g_hdrScene.texture, g_rs.area, target, to);
    g_pipeline.endStateSave(device);
    device->SetRenderTarget(0, target);
    device->SetViewport(&g_rs.logical);
    device->SetScissorRect(&g_rs.logicalScissor);
}

// RenderScale, at a scaled camera's end (its image in g_hdrScene, the game's target bound): what it
// couldn't follow, and the log.
void endScaledCamera(IDirect3DDevice9* device) {
    static int s_map = -1;
    static DWORD s_since = 0;
    static bool s_summed = false;
    if (engine::mapLoads() != s_map) {
        s_map = engine::mapLoads();
        g_rs.counts = RenderScaleState::Counts();
        s_since = GetTickCount();
        s_summed = false;
    }
    static int s_lines = 0;
    if (g_rs.cameraPretransformed > 0) {
        g_rs.counts.pretransformed += g_rs.cameraPretransformed;
        g_rs.offMap = engine::mapLoads();
        g_rs.offWhy = "off for this map: draws in screen pixels it can't scale";
        if (s_lines < 20) {
            s_lines++;
            TMVS_LOG("render scale: the game drew %u draws in screen pixels in the main camera that can't be scaled (%s): full size for the "
                     "rest of this map",
                     g_rs.cameraPretransformed, g_rs.cameraPretransformedWhy ? g_rs.cameraPretransformedWhy : "?");
        }
    }
    if (g_rs.cameraMixed > 0) {
        g_rs.offMap = engine::mapLoads();
        g_rs.offWhy = "off for this map: the game's depth written at both sizes";
        if (s_lines < 20) {
            s_lines++;
            TMVS_LOG("render scale: the game wrote its depth through a full-size target after the scaled image's own (%u times in the camera): "
                     "full size for the rest of this map",
                     g_rs.cameraMixed);
        }
    }
    // A camera into part of the screen: as processScene's test, a part is under 95% of the target.
    const D3DVIEWPORT9& v = g_rs.logical;
    if (v.Width < g_rs.fullWidth * 0.95f || v.Height < g_rs.fullHeight * 0.95f) {
        if (!g_rs.partUntil && s_lines < 20) {
            s_lines++;
            TMVS_LOG("render scale: a camera into part of the screen (%lux%lu at %lu,%lu): full size while there are such", v.Width, v.Height, v.X, v.Y);
        }
        g_rs.partUntil = GetTickCount() + 3000;
        IDirect3DSurface9* target = nullptr;
        device->GetRenderTarget(0, &target);
        fillFromScaled(device, target);
        if (target) target->Release();
    } else if (g_rs.partUntil && static_cast<LONG>(GetTickCount() - g_rs.partUntil) >= 0) {
        g_rs.partUntil = 0;
    }
    // Once per map, a few seconds in: what the game did with the scaled target (my log).
    if (!s_summed && GetTickCount() - s_since > 8000) {
        s_summed = true;
        const RenderScaleState::Counts& c = g_rs.counts;
        TMVS_LOG("render scale (map): %ux%u of %ux%u in %u cameras; the game set %u viewports, %u scissor rects (scaled), read them back %u "
                 "times, %u viewports of the scaled target's own size; %u clears and %u copies with rects; %u draws in screen pixels scaled, "
                 "%u not; its depth cleared %u times at the full size too, the scaled corner %u times before drawing over full-size depth; "
                 "%u second cameras at full size; %u fallbacks",
                 g_rs.width, g_rs.height, g_rs.fullWidth, g_rs.fullHeight, c.cameras, c.viewports, c.scissors, c.readBacks, c.sized,
                 c.rectClears, c.rectStretches, c.screenScaled, c.pretransformed, c.fullClears, c.cornerClears, c.secondCameras, c.fallbacks);
    }
}

// At the main camera's end, before the pipeline: the image goes into the game's target
// (cut to 0..1, as the game would have drawn it), which is bound again.
void endHdr(IDirect3DDevice9* device) {
    if (!g_hdrGame) return;
    hook::InternalScope internal;
    D3DVIEWPORT9 viewport{};
    RECT scissor{};
    device->GetViewport(&viewport);
    device->GetScissorRect(&scissor);
    msaaEnd(device); // MSAA: the multisampled images into g_hdrScene and g_hdrAdded first
    const RECT area = {static_cast<LONG>(viewport.X), static_cast<LONG>(viewport.Y), static_cast<LONG>(viewport.X + viewport.Width),
                       static_cast<LONG>(viewport.Y + viewport.Height)};
    g_pipeline.beginStateSave(device);
    // The added light back into the scene (the image is the game's again), then the scene
    // into the game's target. RenderScale: processScene brings it up there (or fillFromScaled).
    g_hdrAddedValid = g_hdrAddedActive && g_pipeline.addScene(device, g_hdrAdded.texture, g_hdrScene.surface, area);
    g_hdrAddedActive = false;
    // Nothing above a ceiling the game's real light never reaches (Pipeline::capScene): what
    // went wrong in the float target can't blow up into Bloom, the light shafts and the exposure.
    g_pipeline.capScene(device, g_hdrScene.surface, area);
    const bool scaled = g_rs.active;
    g_hdrValid = scaled || g_pipeline.resolveScene(device, g_hdrScene.texture, g_hdrGame, area);
    g_pipeline.endStateSave(device);
    device->SetRenderTarget(0, g_hdrGame);
    // RenderScale: the game's own viewport and scissor rect on its target again, the samplers' mip
    // bias as it was.
    device->SetViewport(scaled ? &g_rs.logical : &viewport);
    device->SetScissorRect(scaled ? &g_rs.logicalScissor : &scissor);
    if (scaled) {
        // Only where the bias is still the mod's: the game sets it with its materials, through a
        // cache of what it set last (CDx9StateBlock::FilterSamplerState); a value it set itself in
        // the camera stays, or its cache and the device would disagree after the camera.
        const float bias = log2f(static_cast<float>(g_rs.width) / static_cast<float>(g_rs.fullWidth));
        DWORD ours = 0;
        memcpy(&ours, &bias, sizeof(ours));
        for (DWORD i = 0; i < 16; i++) {
            DWORD now = 0, saved = 0;
            device->GetSamplerState(i, D3DSAMP_MIPMAPLODBIAS, &now);
            if (now != ours) continue;
            memcpy(&saved, &g_rs.biasSaved[i], sizeof(saved));
            device->SetSamplerState(i, D3DSAMP_MIPMAPLODBIAS, saved);
        }
        g_rs.active = false;
        g_rs.pending = true;
        g_rs.area = area;
        endScaledCamera(device);
    }
    g_hdrGame->Release();
    g_hdrGame = nullptr;
    // Once per map, a few seconds into the driving: how much light the float target kept.
    static int s_map = -1;
    static DWORD s_since = 0;
    if (g_hdrValid && g_scene.projection[14] > -1.0f && engine::mapLoads() != s_map) {
        if (!s_since) {
            s_since = GetTickCount();
        } else if (GetTickCount() - s_since > 8000) {
            s_map = engine::mapLoads();
            s_since = 0;
            queueHdrStats(device);
        }
    }
}

IDirect3DSurface9* onSetRenderTarget(DWORD index, IDirect3DSurface9* surface) {
    // GameGBuffer: the normal target never stays bound under a target the game picks.
    unbindGBuffer(g_device);
    if (index > 0 && surface && !g_gameMrt && gameshaders::patching()) {
        g_gameMrt = true;
        g_gbufActive = false;
        g_gbufLightActive = false;
        TMVS_LOG("gbuffer: the game draws into a second target itself: no normals from its shaders");
    }
    // MSAA: a second target beside a multisampled one would have to be multisampled too. Off from the
    // next camera on (this one may show it).
    if (index > 0 && surface && g_msaa.active && !g_msaa.gameMrt) {
        g_msaa.gameMrt = true;
        TMVS_LOG("msaa: the game draws into a second target itself during the camera: MSAA off from the next frame");
    }
    if (index != 0 || !surface) return surface;
    // SharpWaterMirror: the game's multisampled mirror target, ours of the bigger side in its place.
    if (IDirect3DSurface9* mirror = mirrorMsTarget(surface)) return mirror;
    IDirect3DSurface9* out = surface;
    // The game binds its target again during the camera: the float one stays.
    if (g_hdrGame && surface == g_hdrGame) out = sceneTarget();
    // It asked for the target during the camera (GetRenderTarget gave it the float one) and
    // binds that later, for the HUD: its own target.
    else if (!g_hdrGame && (surface == g_hdrScene.surface || multisampledTarget(surface)) && g_hdrLastGame) out = g_hdrLastGame;
    msaaMatchDepth(out);
    return out;
}

// Another mod's GetRenderTarget(0) (hook.cpp tells which caller is one): during the camera it is
// told the game's own target, not the float one (or the added light's) standing in for it.
// CenterSpeed recognises the car's draws only while the back buffer is bound. Risk: a mod that
// saves this target and binds it again mid-camera gets the float one back (onSetRenderTarget), but
// one that draws into it with its own device calls (StretchRect, GetRenderTargetData) touches the
// game's 8-bit target, which the camera's end overwrites.
IDirect3DSurface9* onOtherModRenderTarget(IDirect3DSurface9* bound) {
    // During the MSAA depth copy (render target 0 the colourless stand-in): what it gets during the game's draw.
    // CenterSpeed handles the car's draws by the target it finds; in the copy it found the colourless one and the
    // car's shell never reached the readable depth (my captures 295-357 with CenterSpeed on: the shell missing,
    // the MSAA image solid; with CenterSpeed off the car was fine).
    if (bound && g_msaa.copy.active && bound == msaa::targets().colourless && Config::get().copyGameTarget) {
        if (g_hdrGame) return g_hdrGame;
        return g_msaa.copy.target;
    }
    if (!g_hdrGame || !bound) return nullptr;
    return bound == g_hdrScene.surface || bound == g_hdrAdded.surface || multisampledTarget(bound) ? g_hdrGame : nullptr;
}

// The F12 capture's statistics of the light the game added on top (capture_NNN.add16), counted
// on the capture's writer thread.
void addedStats(const std::vector<uint16_t>& half) {
    const size_t count = half.size() / 4;
    size_t lit = 0, strong = 0;
    float brightest = 0.0f;
    for (size_t i = 0; i < count; i++) {
        const float m = std::max(halfToFloat(half[i * 4]), std::max(halfToFloat(half[i * 4 + 1]), halfToFloat(half[i * 4 + 2])));
        lit += m > 1.0f / 255.0f;
        strong += m > 0.25f;
        brightest = std::max(brightest, m);
    }
    const double n = count ? static_cast<double>(count) / 100.0 : 1.0;
    TMVS_LOG("hdr (capture): added light on %.2f%% of the image, above 0.25 on %.2f%%, brightest %.2f", lit / n, strong / n, brightest);
}

// One-one blending with the colour added (glows, halos, headlight pools) and no depth writes.
bool addsLight(IDirect3DDevice9* device) {
    DWORD blend = FALSE, dest = D3DBLEND_ZERO, op = D3DBLENDOP_ADD, zwrite = TRUE;
    device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    if (!blend) return false;
    device->GetRenderState(D3DRS_DESTBLEND, &dest);
    device->GetRenderState(D3DRS_BLENDOP, &op);
    device->GetRenderState(D3DRS_ZWRITEENABLE, &zwrite);
    return dest == D3DBLEND_ONE && op == D3DBLENDOP_ADD && !zwrite;
}

// GameHdr: an additive draw of the main camera goes into g_hdrAdded, for that draw only (it is
// bound again before the game's next call, so the game never finds it: a copy of the scene for
// the water's refraction takes the float scene). SetRenderTarget resets the viewport and the
// scissor rect: the game's stay.
D3DVIEWPORT9 g_addedViewport{};
RECT g_addedScissor{};

// The player's car, once per map: every draw of its scene item (shader, blend, depth, alpha test, where it went), my
// report of a see-through car (screens 270, 273/274: the road showing through the body, no ghost near).
void logPlayerCarDraw(IDirect3DDevice9* device, bool routedToAdded) {
    static int s_map = -1, s_lines = 0;
    static std::set<std::tuple<const void*, DWORD, DWORD, DWORD, bool>> s_seen;
    if (s_map != engine::mapLoads()) {
        s_map = engine::mapLoads();
        s_seen.clear();
        s_lines = 0;
    }
    if (s_lines >= 30) return;
    DWORD blend = 0, src = 0, dst = 0, zwrite = 0, zfunc = 0, atest = 0, ref = 0, cw = 0, atoc = 0;
    device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    device->GetRenderState(D3DRS_SRCBLEND, &src);
    device->GetRenderState(D3DRS_DESTBLEND, &dst);
    device->GetRenderState(D3DRS_ZWRITEENABLE, &zwrite);
    device->GetRenderState(D3DRS_ZFUNC, &zfunc);
    device->GetRenderState(D3DRS_ALPHATESTENABLE, &atest);
    device->GetRenderState(D3DRS_ALPHAREF, &ref);
    device->GetRenderState(D3DRS_COLORWRITEENABLE, &cw);
    device->GetRenderState(D3DRS_ADAPTIVETESS_Y, &atoc);
    const void* shader = engine::currentShader();
    if (!s_seen.insert({shader, blend ? src : 0, blend ? dst : 0, zwrite, routedToAdded}).second) return;
    s_lines++;
    wchar_t file[512] = {};
    if (!engine::materialFile(shader, file, 512)) wcscpy_s(file, L"(no shader file)");
    TMVS_LOG("car: your car's draw under %ls: blend %lu (%lu/%lu), z write %lu func %lu, alpha test %lu ref %lu, colour writes 0x%lx, "
             "alpha to coverage %s, MSAA %s, %s",
             file, blend, src, dst, zwrite, zfunc, atest, ref, cw, atoc == msaa::kAlphaToCoverage ? "on" : "off", g_msaa.active ? "on" : "off",
             routedToAdded ? "into the added light" : "into the scene");
}

void onDrawAdded(IDirect3DDevice9* device) {
    if (g_scene.inMainCamera && !hook::foreignDrawCaller()) {
        const uintptr_t player = engine::playerCarItem();
        if (player && engine::currentItem() == player) {
            // The player's car stays in the picture: its blended passes are part of its body, not light to add.
            logPlayerCarDraw(device, false);
            return;
        }
    }
    if (!g_hdrAddedActive || !g_hdrGame || !g_scene.inMainCamera || !addsLight(device)) return;
    hook::InternalScope internal;
    IDirect3DSurface9* rt = nullptr;
    device->GetRenderTarget(0, &rt);
    const bool onScene = rt && rt == sceneTarget();
    if (rt) rt->Release();
    if (!onScene) return;
    device->GetViewport(&g_addedViewport);
    device->GetScissorRect(&g_addedScissor);
    if (FAILED(device->SetRenderTarget(0, addedTarget()))) return;
    device->SetViewport(&g_addedViewport);
    device->SetScissorRect(&g_addedScissor);
    g_hdrAddedBound = true;
}

// Draws of other mods' code inside the main camera (CenterSpeed's digits on the car, any overlay): the stencil
// gets Pipeline::kOverlayBit where they draw, TAA keeps those pixels out of its history this frame (the old
// digits blended over the new ones for a second). Counted per frame, logged the first time per module.
unsigned g_overlayDraws = 0;
unsigned g_overlayLoggedFrames = 0;
HMODULE g_overlayModule = nullptr;

void noteOverlayDraw(const void* caller) {
    g_overlayDraws++;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(caller),
                       &g_overlayModule);
}

void logOverlayFrame() {
    if (!g_overlayDraws) return;
    if (g_overlayLoggedFrames++ % 3000 != 0) return;
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(g_overlayModule, path, MAX_PATH);
    const wchar_t* name = wcsrchr(path, L'\\');
    TMVS_LOG("taa overlay: %u draws from %ls masked (stencil bit 0x10; %u frames with them so far)", g_overlayDraws, name ? name + 1 : path,
             g_overlayLoggedFrames);
}

void overlapBiasDone(IDirect3DDevice9* device);

// GhostColor / GhostVisibility. The game draws a ghost car see-through: all of it (body, wheels) with the
// car glass shader SportCarGlassPC3, multiplied (9/1) and added (2/2), the brake discs added (my logs
// 2026-11-27, capture 202), the same shader instance as the player's windscreen. What tells the cars apart
// exactly is the scene item: every game draw comes with its corpus, whose CHmsCorpus +0x48 is the CHmsItem
// it was made for (CHmsZoneDynamic::AddItem -> CHmsCorpus::SetItem), and a ghost's car is one item, its
// CSceneMobil +0x28 (CGameCtnGhost::StartReplay_Prepare; the chain in docs/ghosts.md). A blended draw whose
// item (engine::currentItem) is one of the race's ghosts' (engine::raceGhostItems) is a ghost's; every
// other draw is left alone, the player's car included. The old rule by position (within 2.5 m of a ghost,
// away from the car) only runs as a check: when a map has ghosts but no draw carried a ghost's item, the
// log says how many blended car draws the position would have taken.
// GhostTint Off (the default): nothing is touched, the game's own ghost. On: the game's passes stay as they
// are, and each of the ghost's light draws (added 2/2, or alpha-blended 5/6: once per piece of the car, not
// the darkening 9/1 pass) is drawn once more over itself (hook redrawBegin) with a pixel shader of ours that
// gives the colour, alpha-blended (SRCALPHA / INVSRCALPHA, alpha 0.25 + 0.5 visibility), depth test on, no
// depth writes: a translucent car of that colour on bright and dark ground alike. The first version scaled
// the game's passes instead and the ghost vanished in my test (screens 242/243: a dark smudge where it ran).
// Only render states of that extra draw, put back after it: nothing of the game's data or the race changes.
// The extra draw over a ghost's light draw: wanted after the game's draw, the states it changed kept.
struct GhostPass {
    bool wanted = false;     // the draw being made gets the colour pass
    bool redrawing = false;
    float colour[4] = {};    // rgb, alpha
    IDirect3DPixelShader9* ps = nullptr;
    // the game's states, put back after the colour pass
    IDirect3DPixelShader9* savedPs = nullptr;
    float savedC0[4] = {};
    DWORD src = 0, dst = 0, op = 0, zwrite = 0, separate = 0, blend = 0, colourWrite = 0;
    bool movedFromAdded = false; // drawn into the scene target, not GameHdr's added light
} g_ghostPass;

// Our colour shader, one for the game's shader model (a vs_3_0 needs ps_3_0, a vs_2_x or fixed function ps_2_0).
IDirect3DPixelShader9* ghostColourShader(IDirect3DDevice9* device) {
    static IDirect3DPixelShader9* s_ps[2] = {};
    static bool s_tried[2] = {};
    IDirect3DVertexShader9* vs = nullptr;
    device->GetVertexShader(&vs);
    int model3 = 0;
    if (vs) {
        UINT size = 0;
        if (SUCCEEDED(vs->GetFunction(nullptr, &size)) && size >= 4) {
            std::vector<DWORD> code(size / 4);
            if (SUCCEEDED(vs->GetFunction(code.data(), &size))) model3 = ((code[0] >> 8) & 0xff) >= 3 ? 1 : 0;
        }
        vs->Release();
    }
    if (!s_tried[model3]) {
        s_tried[model3] = true;
        static const char* kSource = "float4 colour : register(c0);\nfloat4 main() : COLOR { return colour; }\n";
        s_ps[model3] = gfx::compilePixelShader(device, kSource, "main", model3 ? "GhostColour3" : "GhostColour2", nullptr,
                                               model3 ? "ps_3_0" : "ps_2_0");
        if (!s_ps[model3]) TMVS_LOG("ghost: the colour shader (%s) could not be made, Ghost colour stays off", model3 ? "ps_3_0" : "ps_2_0");
    }
    return s_ps[model3];
}

struct GhostFrame {
    unsigned frame = ~0u;
    uintptr_t items[8] = {};
    int count = 0;
    // The check by position (only until the map's log line).
    float ghosts[8][3] = {};
    int placedCount = 0;
    float car[3] = {};
    bool carKnown = false;
} g_ghostFrame;

// Per map: the draws marked by a ghost's item, and what the position rule would have taken (my log). Logged
// once per map five seconds in by ghostFrame (every frame, draws or not), also with no ghost and Off.
struct GhostMapLog {
    int map = -1;
    DWORD since = 0;
    bool logged = false;
    int ghosts = 0;            // most ghost items seen in one frame
    unsigned blended = 0;      // blended draws of the main camera
    unsigned withItem = 0;     // ... with a scene item
    unsigned marked = 0;       // blended draws with a ghost's item
    unsigned tinted = 0;       // ... drawn in the colour
    unsigned byPosition = 0;   // blended car draws the position rule took, not marked
    unsigned markedAtCar = 0;  // marked draws within 2 m of the player's car (a ghost driving through it)
} g_ghostMapLog;

// A car's own shader (the body, glass, brake discs): a Vehicles file with "Car" in its name, not marks,
// smoke or dust. Kept per shader for the map.
bool carShader(const void* shader) {
    static std::unordered_map<const void*, bool> s_known;
    static int s_map = -1;
    if (s_map != engine::mapLoads()) {
        s_map = engine::mapLoads();
        s_known.clear();
    }
    const auto it = s_known.find(shader);
    if (it != s_known.end()) return it->second;
    wchar_t path[512] = {};
    bool car = false;
    if (engine::materialFile(shader, path, 512)) {
        const wchar_t* file = wcsrchr(path, L'\\');
        file = file ? file + 1 : path;
        car = wcsstr(path, L"Vehicles\\") && wcsstr(file, L"Car") && !wcsstr(file, L"Mark") && !wcsstr(file, L"Particle") &&
              !wcsstr(file, L"Smoke") && !wcsstr(file, L"Dust") && !wcsstr(file, L"Chunk");
    }
    if (s_known.size() < 4096) s_known[shader] = car;
    return car;
}

float distance(const float a[3], const float b[3]) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return sqrtf(x * x + y * y + z * z);
}

// The rule by position, kept as a check: a blended car draw within 2.5 m of a ghost, more than 2 m from the
// player's car and 1 m nearer the ghost.
bool ghostByPosition(const float world[3]) {
    float toGhost = 1e9f;
    for (int i = 0; i < g_ghostFrame.placedCount; i++) toGhost = std::min(toGhost, distance(world, g_ghostFrame.ghosts[i]));
    const float toCar = g_ghostFrame.carKnown ? distance(world, g_ghostFrame.car) : 1e9f;
    return g_ghostFrame.carKnown && toCar >= 2.0f && toGhost <= 2.5f && toGhost + 1.0f <= toCar;
}

// The items blended car draws came with (the ghost check's log, when no ghost draw is found).
uintptr_t g_ghostCarItems[6] = {};
int g_ghostCarItemCount = 0;

void noteCarItem(IDirect3DDevice9* device) {
    if (!g_scene.inMainCamera || g_ghostCarItemCount >= 6 || !engine::isVehicleDraw()) return;
    DWORD blend = FALSE;
    device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    const uintptr_t item = engine::currentItem();
    if (!blend || !item) return;
    for (int i = 0; i < g_ghostCarItemCount; i++)
        if (g_ghostCarItems[i] == item) return;
    g_ghostCarItems[g_ghostCarItemCount++] = item;
}

// Once a frame (onFrameBegin): the race's ghosts' items, and the map's log line five seconds in.
void ghostFrame() {
    GhostMapLog& log = g_ghostMapLog;
    if (log.map != engine::mapLoads()) {
        log = GhostMapLog{engine::mapLoads(), GetTickCount()};
        g_ghostCarItemCount = 0;
    }
    g_ghostFrame.frame = g_frame;
    g_ghostFrame.count = engine::legacy() ? 0 : engine::raceGhostItems(g_ghostFrame.items, 8);
    log.ghosts = std::max(log.ghosts, g_ghostFrame.count);
    {
        // Also whenever the number of ghosts or the switch changes (his best ghost comes after the first finish).
        static int s_count = -1, s_tint = -1, s_lines = 0;
        const int tint = Config::get().settings.ghostTint ? 1 : 0;
        if (log.logged && (g_ghostFrame.count != s_count || tint != s_tint) && s_lines < 60) {
            s_lines++;
            TMVS_LOG("ghost: now %d ghost(s) in the race, Ghost colour %s; %u ghost draw(s) seen this map, %u colour pass(es)",
                     g_ghostFrame.count, tint ? "on" : "off", log.marked, log.tinted);
        }
        s_count = g_ghostFrame.count;
        s_tint = tint;
        // Ghosts in the race and none of their draws found for 10 s: the items asked for and the items the
        // blended car draws came with (my A03 report: 1 ghost, 0 draws seen), once per map.
        static int s_diagMap = -1;
        static DWORD s_noneSince = 0;
        if (g_ghostFrame.count > 0 && log.marked == 0 && s_diagMap != engine::mapLoads()) {
            if (!s_noneSince) s_noneSince = GetTickCount();
            if (GetTickCount() - s_noneSince > 10000) {
                s_diagMap = engine::mapLoads();
                s_noneSince = 0;
                char seen[200] = "";
                int used = 0;
                for (int i = 0; i < g_ghostCarItemCount && used < 180; i++)
                    used += snprintf(seen + used, sizeof(seen) - used, " %p", reinterpret_cast<void*>(g_ghostCarItems[i]));
                TMVS_LOG("ghost: %d ghost(s) but no draw of theirs found: their items %p%s; your car %p; blended car draws came with items:%s",
                         g_ghostFrame.count, reinterpret_cast<void*>(g_ghostFrame.items[0]), g_ghostFrame.count > 1 ? " ..." : "",
                         reinterpret_cast<void*>(engine::playerCarItem()), used ? seen : " none");
            }
        } else {
            s_noneSince = 0;
        }
    }
    if (log.logged) return;
    g_ghostFrame.placedCount = engine::legacy() ? 0 : engine::raceGhostPositions(g_ghostFrame.ghosts, 8);
    g_ghostFrame.carKnown = !engine::legacy() && engine::carLocation(g_ghostFrame.car);
    if (GetTickCount() - log.since <= 5000) return;
    log.logged = true;
    const Settings& s = Config::get().settings;
    TMVS_LOG("ghost: %d ghost(s) in the race, %u see-through draw(s) marked as a ghost's by its scene item (%u of them at your car), "
             "%u drawn in the colour; %u blended draws of the camera, %u with a scene item; Ghost colour %s",
             log.ghosts, log.marked, log.markedAtCar, log.tinted, log.blended, log.withItem,
             s.ghostTint ? "on" : "off (the game's ghost)");
    if (log.ghosts > 0 && log.marked == 0)
        TMVS_LOG("ghost: no draw carried a ghost's item (the position rule would have taken %u car draw(s)), nothing is tinted", log.byPosition);
}

void ghostBeforeDraw(IDirect3DDevice9* device) {
    g_ghostPass.wanted = false;
    noteCarItem(device);
    if (!g_scene.inMainCamera || hook::foreignDrawCaller() || engine::legacy()) return;
    GhostMapLog& log = g_ghostMapLog;
    DWORD blend = FALSE;
    device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    if (!blend) return;
    if (!log.logged) log.blended++;
    const void* shader = engine::currentShader();
    const uintptr_t item = engine::currentItem();
    if (!shader || !item) return;
    if (!log.logged) log.withItem++;
    bool ghost = false;
    for (int i = 0; i < g_ghostFrame.count && !ghost; i++) ghost = g_ghostFrame.items[i] == item;
    if (ghost && log.logged) log.marked++;
    if (!log.logged) {
        float world[4][3] = {};
        const bool placed = (ghost || carShader(shader)) && g_scene.haveView && g_scene.haveProjection &&
                            casters::drawWorld(device, g_scene.view, g_scene.projection, world);
        if (ghost) {
            log.marked++;
            if (placed && g_ghostFrame.carKnown && distance(world[3], g_ghostFrame.car) < 2.0f) log.markedAtCar++;
        } else if (placed && ghostByPosition(world[3])) {
            log.byPosition++;
        }
    }
    if (!ghost) return;
    DWORD src = 0, dst = 0, op = D3DBLENDOP_ADD;
    device->GetRenderState(D3DRS_SRCBLEND, &src);
    device->GetRenderState(D3DRS_DESTBLEND, &dst);
    device->GetRenderState(D3DRS_BLENDOP, &op);
    const bool additive = src == D3DBLEND_ONE && dst == D3DBLEND_ONE && op == D3DBLENDOP_ADD;
    const bool alpha = src == D3DBLEND_SRCALPHA && dst == D3DBLEND_INVSRCALPHA && op == D3DBLENDOP_ADD;
    const bool multiply = src == D3DBLEND_DESTCOLOR && dst == D3DBLEND_ZERO && op == D3DBLENDOP_ADD;
    const Settings& s = Config::get().settings;
    const bool pass = s.ghostTint && (additive || alpha);
    // Once per map: every ghost shader and blend as the game set it, and what was done with it (my log).
    {
        static int s_map = -1, s_lines = 0;
        static std::set<std::tuple<const void*, DWORD, DWORD, bool>> s_seen;
        if (s_map != engine::mapLoads()) {
            s_map = engine::mapLoads();
            s_seen.clear();
        }
        if (s_lines < 40 && s_seen.insert({shader, src, dst, s.ghostTint}).second) {
            s_lines++;
            wchar_t file[512] = {};
            if (!engine::materialFile(shader, file, 512)) wcscpy_s(file, L"(no shader file)");
            DWORD zwrite = 0, zfunc = 0, ref = 0, alphaTest = 0, separate = 0;
            device->GetRenderState(D3DRS_ZWRITEENABLE, &zwrite);
            device->GetRenderState(D3DRS_ZFUNC, &zfunc);
            device->GetRenderState(D3DRS_ALPHATESTENABLE, &alphaTest);
            device->GetRenderState(D3DRS_ALPHAREF, &ref);
            device->GetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, &separate);
            TMVS_LOG("ghost: a ghost's draw under %ls: blend %lu/%lu op %lu (separate alpha %lu), z write %lu func %lu, alpha test %lu ref %lu: %s",
                     file, src, dst, op, separate, zwrite, zfunc, alphaTest, ref,
                     !s.ghostTint ? "left as the game draws it (Ghost colour off)"
                     : pass ? "left as it is, then drawn once more in the colour"
                            : "left as it is (not a light pass)");
        }
    }
    if (!pass) return;
    const float vis = std::clamp(s.ghostVisibility, 0.0f, 1.0f);
    g_ghostPass.colour[0] = s.ghostColor[0];
    g_ghostPass.colour[1] = s.ghostColor[1];
    g_ghostPass.colour[2] = s.ghostColor[2];
    g_ghostPass.colour[3] = 0.25f + 0.5f * vis;
    g_ghostPass.wanted = true;
}

// After the game's light draw of a ghost: the same draw once more, our colour shader, alpha-blended, no depth writes.
bool ghostRedrawBegin(IDirect3DDevice9* device) {
    if (!g_ghostPass.wanted || g_ghostPass.redrawing) return false;
    g_ghostPass.wanted = false;
    hook::InternalScope internal;
    IDirect3DPixelShader9* ps = ghostColourShader(device);
    if (!ps) return false;
    GhostPass& p = g_ghostPass;
    device->GetPixelShader(&p.savedPs);
    device->GetPixelShaderConstantF(0, p.savedC0, 1);
    device->GetRenderState(D3DRS_SRCBLEND, &p.src);
    device->GetRenderState(D3DRS_DESTBLEND, &p.dst);
    device->GetRenderState(D3DRS_BLENDOP, &p.op);
    device->GetRenderState(D3DRS_ZWRITEENABLE, &p.zwrite);
    device->GetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, &p.separate);
    device->SetPixelShader(ps);
    device->SetPixelShaderConstantF(0, p.colour, 1);
    device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    device->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    device->GetRenderState(D3DRS_ALPHABLENDENABLE, &p.blend);
    device->GetRenderState(D3DRS_COLORWRITEENABLE, &p.colourWrite);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    device->SetRenderState(D3DRS_COLORWRITEENABLE, 0xf);
    // The ghost's light draws are additive: GameHdr sends them into its added-light target (onDrawAdded), which
    // only feeds the light, not the picture, so the colour drawn there never showed (my test: 2340 colour passes a
    // map, no green). The colour goes into the scene's own target instead.
    p.movedFromAdded = false;
    if (g_hdrAddedBound) {
        device->SetRenderTarget(0, sceneTarget());
        device->SetViewport(&g_addedViewport);
        device->SetScissorRect(&g_addedScissor);
        p.movedFromAdded = true;
    }
    {
        // Once: what the colour pass draws into, and with what (my log).
        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            IDirect3DSurface9* rt = nullptr;
            IDirect3DSurface9* ds = nullptr;
            device->GetRenderTarget(0, &rt);
            device->GetDepthStencilSurface(&ds);
            D3DSURFACE_DESC rd{};
            if (rt) rt->GetDesc(&rd);
            DWORD zfunc = 0, stencil = 0, fog = 0;
            device->GetRenderState(D3DRS_ZFUNC, &zfunc);
            device->GetRenderState(D3DRS_STENCILENABLE, &stencil);
            device->GetRenderState(D3DRS_FOGENABLE, &fog);
            TMVS_LOG("ghost: colour pass into %p (%ux%u fmt %u ms %u%s), depth %p, z func %lu, stencil %lu, fog %lu, the game's blend on %lu "
                     "colour writes 0x%lx; ours: blend 5/6, alpha %.2f, shader %p",
                     static_cast<void*>(rt), rd.Width, rd.Height, static_cast<unsigned>(rd.Format), static_cast<unsigned>(rd.MultiSampleType),
                     p.movedFromAdded ? ", moved from the added light" : "", static_cast<void*>(ds), zfunc, stencil, fog, p.blend,
                     p.colourWrite, p.colour[3], static_cast<void*>(ps));
            if (rt) rt->Release();
            if (ds) ds->Release();
        }
    }
    p.redrawing = true;
    g_ghostMapLog.tinted++;
    return true;
}

bool ghostRedrawEnd(IDirect3DDevice9* device) {
    if (!g_ghostPass.redrawing) return false;
    GhostPass& p = g_ghostPass;
    p.redrawing = false;
    hook::InternalScope internal;
    device->SetPixelShader(p.savedPs);
    if (p.savedPs) p.savedPs->Release();
    p.savedPs = nullptr;
    device->SetPixelShaderConstantF(0, p.savedC0, 1);
    device->SetRenderState(D3DRS_SRCBLEND, p.src);
    device->SetRenderState(D3DRS_DESTBLEND, p.dst);
    device->SetRenderState(D3DRS_BLENDOP, p.op);
    device->SetRenderState(D3DRS_ZWRITEENABLE, p.zwrite);
    device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, p.separate);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, p.blend);
    device->SetRenderState(D3DRS_COLORWRITEENABLE, p.colourWrite);
    if (p.movedFromAdded) {
        device->SetRenderTarget(0, addedTarget());
        device->SetViewport(&g_addedViewport);
        device->SetScissorRect(&g_addedScissor);
        p.movedFromAdded = false;
    }
    return true;
}

void ghostDrawDone(IDirect3DDevice9*) {
    g_ghostPass.wanted = false; // a draw the redraw never came for (another caller's)
}

// TextureFiltering: anisotropic filtering on the game's own textures, the road and kerbs at flat angles
// (the game filters them trilinear: far away their texture smeared and shimmered, my screens 284-291 of
// A03's curve). Before each draw of the game in the main camera, every stage 0-7 with a mip-mapped texture
// that is no render target or depth texture and is filtered linearly with mip maps gets MINFILTER
// ANISOTROPIC and MAXANISOTROPY of the setting (at most the card's); point-sampled stages, render targets
// and the mod's own passes (hook::InternalScope: they never reach these callbacks) stay. The game's values
// go back after the draw (onDrawDone): its own cache of sampler states stays right.
struct AnisoSaved {
    unsigned mask = 0;
    DWORD minFilter[8] = {}, maxAniso[8] = {};
};
AnisoSaved g_aniso;
struct AnisoCounts {
    unsigned draws = 0, stages = 0, point = 0, targets = 0, already = 0;
} g_anisoCounts;

DWORD anisoLimit(IDirect3DDevice9* device) {
    static DWORD s_max = 0xffffffff;
    if (s_max == 0xffffffff) {
        D3DCAPS9 caps{};
        s_max = SUCCEEDED(device->GetDeviceCaps(&caps)) && (caps.TextureFilterCaps & D3DPTFILTERCAPS_MINFANISOTROPIC) ? caps.MaxAnisotropy : 0;
        TMVS_LOG("texture filtering: the card filters anisotropic up to %lux", s_max);
    }
    return s_max;
}

int roadNormalStage(const void* shader);

void anisoBeforeDraw(IDirect3DDevice9* device) {
    g_aniso.mask = 0;
    const int wanted = Config::get().settings.anisotropy;
    if (wanted < 2 || !g_scene.inMainCamera || hook::foreignDrawCaller()) return;
    const DWORD level = std::min(static_cast<DWORD>(wanted), anisoLimit(device));
    if (level < 2) return;
    unsigned changed = 0;
    for (DWORD stage = 0; stage < 8; stage++) {
        IDirect3DBaseTexture9* base = nullptr;
        if (FAILED(device->GetTexture(stage, &base)) || !base) continue;
        D3DSURFACE_DESC desc{};
        bool ok = base->GetLevelCount() > 1;
        if (ok) {
            const D3DRESOURCETYPE type = base->GetType();
            if (type == D3DRTYPE_TEXTURE) ok = SUCCEEDED(static_cast<IDirect3DTexture9*>(base)->GetLevelDesc(0, &desc));
            else if (type == D3DRTYPE_CUBETEXTURE) ok = SUCCEEDED(static_cast<IDirect3DCubeTexture9*>(base)->GetLevelDesc(0, &desc));
            else ok = false;
        }
        base->Release();
        if (!ok) continue;
        if (desc.Usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)) {
            g_anisoCounts.targets++;
            continue;
        }
        DWORD minFilter = 0, mipFilter = 0;
        device->GetSamplerState(stage, D3DSAMP_MINFILTER, &minFilter);
        device->GetSamplerState(stage, D3DSAMP_MIPFILTER, &mipFilter);
        if (minFilter == D3DTEXF_ANISOTROPIC) {
            g_anisoCounts.already++;
            continue;
        }
        if (minFilter != D3DTEXF_LINEAR || mipFilter == D3DTEXF_NONE) {
            g_anisoCounts.point++;
            continue;
        }
        g_aniso.minFilter[stage] = minFilter;
        device->GetSamplerState(stage, D3DSAMP_MAXANISOTROPY, &g_aniso.maxAniso[stage]);
        device->SetSamplerState(stage, D3DSAMP_MINFILTER, D3DTEXF_ANISOTROPIC);
        device->SetSamplerState(stage, D3DSAMP_MAXANISOTROPY, level);
        g_aniso.mask |= 1u << stage;
        changed++;
    }
    if (!changed) return;
    g_anisoCounts.draws++;
    g_anisoCounts.stages += changed;
    // Once per map, after a few thousand draws: what it changed (my log).
    static int s_map = -1;
    if (s_map != engine::mapLoads() && g_anisoCounts.draws >= 5000) {
        s_map = engine::mapLoads();
        TMVS_LOG("texture filtering: %lux anisotropic on the game's textures: %u draws, %u texture stages changed; left alone: %u "
                 "point-sampled or without mip maps, %u render targets, %u already anisotropic",
                 level, g_anisoCounts.draws, g_anisoCounts.stages, g_anisoCounts.point, g_anisoCounts.targets, g_anisoCounts.already);
        g_anisoCounts = AnisoCounts();
    }
}

void anisoAfterDraw(IDirect3DDevice9* device) {
    if (!g_aniso.mask) return;
    for (DWORD stage = 0; stage < 8; stage++) {
        if (!(g_aniso.mask & (1u << stage))) continue;
        device->SetSamplerState(stage, D3DSAMP_MINFILTER, g_aniso.minFilter[stage]);
        device->SetSamplerState(stage, D3DSAMP_MAXANISOTROPY, g_aniso.maxAniso[stage]);
    }
    g_aniso.mask = 0;
}

// -2: no road; -1: a road without a normal map; else the stage of its normal map. The material's texture files
// are in the order of its stages (my log 2026-11-30: stages 0-3 at 1024, 1024, 1024, 2048 = StadiumRoadD, -S,
// -N, StadiumRoadL), so the normal map's stage is its place in the list (the file ending in "N.Texture").
int roadNormalStage(const void* shader) {
    static std::unordered_map<const void*, int> s_road;
    static int s_map = -1;
    if (s_map != engine::mapLoads()) {
        s_map = engine::mapLoads();
        s_road.clear();
    }
    auto it = s_road.find(shader);
    if (it != s_road.end()) return it->second;
    // The first texture (the diffuse map) names the road: StadiumRoadD, StadiumRoadBorderD, StadiumRoadDetailsD.
    // Not any file: StadiumRoadL / StadiumRoadL2 (the shared light texture) is in nearly every Stadium block's list.
    wchar_t files[2048] = {};
    int result = -2;
    if (engine::materialTextures(shader, files, 2048)) {
        const wchar_t* end = wcschr(files, L';');
        const std::wstring first(files, end ? static_cast<size_t>(end - files) : wcslen(files));
        if (first.find(L"StadiumRoad") != std::wstring::npos) {
            result = -1;
            int index = 0;
            for (const wchar_t* at = files; at && *at && index < 8; index++) {
                const wchar_t* next = wcschr(at, L';');
                std::wstring name(at, next ? static_cast<size_t>(next - at) : wcslen(at));
                for (wchar_t& ch : name) ch = static_cast<wchar_t>(towlower(ch));
                if (name.find(L"n.texture") != std::wstring::npos) {
                    result = index;
                    break;
                }
                at = next ? next + 1 : nullptr;
                while (at && *at == L' ') at++;
            }
        }
    }
    if (s_road.size() < 4096) s_road[shader] = result;
    return result;
}

// A Stadium block's material: its first texture (the diffuse map) is one of Stadium's own (StadiumPlatformD,
// StadiumRoadD, StadiumWarp...), not the car's or another environment's.
bool stadiumBlockMaterial(const void* shader) {
    static std::unordered_map<const void*, bool> s_block;
    static int s_map = -1;
    if (s_map != engine::mapLoads()) {
        s_map = engine::mapLoads();
        s_block.clear();
    }
    auto it = s_block.find(shader);
    if (it != s_block.end()) return it->second;
    wchar_t files[2048] = {};
    bool result = false;
    if (engine::materialTextures(shader, files, 2048)) {
        const wchar_t* end = wcschr(files, L';');
        const std::wstring first(files, end ? static_cast<size_t>(end - files) : wcslen(files));
        result = first.find(L"Stadium") != std::wstring::npos;
    }
    if (s_block.size() < 4096) s_block[shader] = result;
    return result;
}

bool roadShader(const void* shader) {
    return roadNormalStage(shader) >= -1;
}

// WaterLook Calm (water11): the game's own water draw (SeaTransPC3: its normal map, its planar reflection
// target, its Fresnel and refraction) stays as it is: no holes, no hard edges, darker looking down, as in
// the game. Only the fine ripples go: its normal map is sampled softer for the draw, WaterCalm x 4 mip
// levels (lod bias, and the finest level allowed raised by as many whole levels, for a sampler without
// mip filtering), put back after it. Which stage holds the normal map: the texture whose file says
// "normal", else stage 0 (the shader's MapNormal); tmvs.log says once a map what the draw had bound.
int g_calmStage = -1;
DWORD g_calmSaved[2] = {};
unsigned g_calmFiltered = 0;        // stages whose point filtering became bilinear for this water draw
DWORD g_calmFilterSaved[8][2] = {}; // their min and mag filters

int waterNormalStage(const void* shader, wchar_t* files, size_t size) {
    int found = -1, index = 0;
    if (engine::materialTextures(shader, files, size)) {
        for (const wchar_t* at = files; at && *at && index < 8; index++) {
            const wchar_t* next = wcschr(at, L';');
            std::wstring name(at, next ? static_cast<size_t>(next - at) : wcslen(at));
            for (wchar_t& ch : name) ch = static_cast<wchar_t>(towlower(ch));
            if (name.find(L"normal") != std::wstring::npos || name.find(L"nrm") != std::wstring::npos) {
                found = index;
                break;
            }
            at = next ? next + 1 : nullptr;
            while (at && *at == L' ') at++;
        }
    }
    return found >= 0 ? found : 0;
}

// Calm, part two: the ripples' strength. The game bends its mirror image (and its pool floor) by its normal map's
// slopes, as far in the texture as at its own 512 (or 256) size: there a blurred picture, so the bend only
// smeared it. With the sharp mirror the same bend breaks the picture into islands near the camera (my screen
// 410: the stands' mirror in specks; the game's image of capture 410 has them, before any pass of ours). The
// softer mip levels above make the ripples broader, not weaker. So the draw also gets a copy of the normal map
// whose texels are drawn towards the map's own average (its smallest mip level) by
// mirrorms::calmRippleShare: the mean slope, the water's plane, stays as the game has it, whatever the map's channels
// hold. A signed map (the sea's, Q8W8V8U8) on the CPU in its own format (mirrorms::calmSignedTexels: the GPU copy
// cut its negative slopes to 0); any other drawn on the GPU into our own A8R8G8B8 target with an automatic mip chain (the softer levels above
// need it; without one the game's map stays), one per game texture, made again when WaterCalm changes;
// released before a Reset and at a map change. `water: calm: ... ripples at N %` in tmvs.log.
struct CalmNormalCopy {
    IDirect3DBaseTexture9* source = nullptr; // the game's (not AddRef'd: only compared)
    IDirect3DTexture9* copy = nullptr;
    float share = 0.0f;
    bool failed = false;
};
constexpr int kCalmSlots = 4;
CalmNormalCopy g_calmCopies[kCalmSlots];
int g_calmCopiesMap = -1;
IDirect3DBaseTexture9* g_calmTextureSaved = nullptr; // the game's normal map while ours is bound (AddRef'd)

void releaseCalmCopies() {
    for (CalmNormalCopy& c : g_calmCopies) {
        if (c.copy) c.copy->Release();
        c = CalmNormalCopy();
    }
}

IDirect3DTexture9* calmNormalCopy(IDirect3DDevice9* device, IDirect3DBaseTexture9* source, float share) {
    if (g_calmCopiesMap != engine::mapLoads()) {
        g_calmCopiesMap = engine::mapLoads();
        releaseCalmCopies(); // a texture of the last map may come back at the same address
    }
    CalmNormalCopy* slot = nullptr;
    for (CalmNormalCopy& c : g_calmCopies) {
        if (c.source == source) {
            if (c.failed) return nullptr;
            if (c.copy && c.share == share) return c.copy;
            slot = &c;
            break;
        }
        if (!slot && !c.source) slot = &c;
    }
    if (!slot) return nullptr; // all slots taken: the game's own
    if (slot->copy) slot->copy->Release();
    *slot = CalmNormalCopy();
    slot->source = source;
    slot->share = share;
    auto fail = [slot](const char* why) {
        slot->failed = true;
        TMVS_LOG("water: calm: no copy of the water's normal map (%s): its ripples as strong as the game draws them", why);
        return static_cast<IDirect3DTexture9*>(nullptr);
    };
    if (!source || source->GetType() != D3DRTYPE_TEXTURE) return fail("not a 2D texture");
    const DWORD levels = source->GetLevelCount();
    if (levels < 2) return fail("no mip levels");
    D3DSURFACE_DESC desc{};
    static_cast<IDirect3DTexture9*>(source)->GetLevelDesc(0, &desc);
    unsigned texelBytes = 0;
    const bool signedMap = mirrorms::signedNormalFormat(desc.Format, &texelBytes);
    if (signedMap && (desc.Pool == D3DPOOL_MANAGED || desc.Pool == D3DPOOL_SYSTEMMEM)) {
        // Signed (mirrorms::calmSignedTexels): on the CPU, in its own format, every level of its own.
        IDirect3DTexture9* const src = static_cast<IDirect3DTexture9*>(source);
        hook::InternalScope internal;
        signed char mean[4] = {};
        D3DLOCKED_RECT r{};
        if (FAILED(src->LockRect(levels - 1, &r, nullptr, D3DLOCK_READONLY))) return fail("its smallest level could not be read");
        memcpy(mean, r.pBits, texelBytes);
        src->UnlockRect(levels - 1);
        IDirect3DTexture9* copy = nullptr;
        if (FAILED(device->CreateTexture(desc.Width, desc.Height, levels, 0, desc.Format, D3DPOOL_MANAGED, &copy, nullptr)) || !copy)
            return fail("no texture of its format");
        for (DWORD level = 0; level < levels; level++) {
            D3DSURFACE_DESC ld{};
            src->GetLevelDesc(level, &ld);
            D3DLOCKED_RECT from{}, to{};
            if (FAILED(src->LockRect(level, &from, nullptr, D3DLOCK_READONLY))) {
                copy->Release();
                return fail("a level could not be read");
            }
            if (FAILED(copy->LockRect(level, &to, nullptr, 0))) {
                src->UnlockRect(level);
                copy->Release();
                return fail("a level of the copy could not be written");
            }
            for (UINT y = 0; y < ld.Height; y++)
                mirrorms::calmSignedTexels(static_cast<const signed char*>(from.pBits) + static_cast<size_t>(y) * from.Pitch,
                                           static_cast<signed char*>(to.pBits) + static_cast<size_t>(y) * to.Pitch,
                                           static_cast<size_t>(ld.Width) * texelBytes, texelBytes, mean, share);
            copy->UnlockRect(level);
            src->UnlockRect(level);
        }
        slot->copy = copy;
        static int s_signedLines = 0;
        if (s_signedLines++ < 4)
            TMVS_LOG("water: calm: the water's normal map (%ux%u, format %u, signed, %lu mip levels) copied on the CPU with its ripples at %.0f %% "
                     "(towards its own average %d %d %d %d)",
                     desc.Width, desc.Height, static_cast<unsigned>(desc.Format), levels, share * 100.0f, mean[0], mean[1],
                     texelBytes > 2 ? mean[2] : 0, texelBytes > 3 ? mean[3] : 0);
        return copy;
    }
    // A signed map only the card holds: a float copy keeps its negative slopes.
    const D3DFORMAT copyFormat = signedMap ? D3DFMT_A16B16G16R16F : D3DFMT_A8R8G8B8;
    bool mipped = false;
    {
        IDirect3D9* d3d = nullptr;
        D3DDEVICE_CREATION_PARAMETERS creation{};
        D3DDISPLAYMODE mode{};
        if (SUCCEEDED(device->GetDirect3D(&d3d)) && d3d) {
            mipped = SUCCEEDED(device->GetCreationParameters(&creation)) && SUCCEEDED(device->GetDisplayMode(0, &mode)) &&
                     d3d->CheckDeviceFormat(creation.AdapterOrdinal, creation.DeviceType, mode.Format, D3DUSAGE_RENDERTARGET | D3DUSAGE_AUTOGENMIPMAP,
                                            D3DRTYPE_TEXTURE, copyFormat) == D3D_OK;
            d3d->Release();
        }
    }
    if (!mipped) return fail("the card makes no mip chain for it");
    static IDirect3DPixelShader9* s_ps = nullptr;
    static gfx::Quad s_quad;
    static bool s_tried = false;
    if (!s_tried) {
        s_tried = true;
        static const char* kSource =
            "sampler2D src : register(s0);\n"
            "float4 p : register(c0); // x: the share of the ripples kept, y: the smallest mip level\n"
            "float4 main(float2 uv : TEXCOORD0) : COLOR {\n"
            "    float4 v = tex2Dlod(src, float4(uv, 0, 0));\n"
            "    float4 mean = tex2Dlod(src, float4(0.5, 0.5, 0, p.y));\n"
            "    return lerp(mean, v, p.x);\n"
            "}\n";
        s_ps = gfx::compilePixelShader(device, kSource, "main", "CalmNormal");
        if (!s_quad.init(device)) s_ps = nullptr;
    }
    if (!s_ps) return fail("its shader could not be made");
    IDirect3DTexture9* copy = nullptr;
    {
        hook::InternalScope internal;
        if (FAILED(device->CreateTexture(desc.Width, desc.Height, 0, D3DUSAGE_RENDERTARGET | D3DUSAGE_AUTOGENMIPMAP, copyFormat, D3DPOOL_DEFAULT,
                                         &copy, nullptr)) ||
            !copy)
            return fail("no video memory");
    }
    IDirect3DSurface9* level0 = nullptr;
    copy->GetSurfaceLevel(0, &level0);
    IDirect3DStateBlock9* state = nullptr;
    if (!level0 || FAILED(device->CreateStateBlock(D3DSBT_ALL, &state)) || !state) {
        if (level0) level0->Release();
        copy->Release();
        return fail("no state block");
    }
    hook::InternalScope internal;
    IDirect3DSurface9* savedTarget = nullptr;
    IDirect3DSurface9* savedDepth = nullptr;
    device->GetRenderTarget(0, &savedTarget);
    device->GetDepthStencilSurface(&savedDepth);
    device->SetRenderTarget(0, level0);
    device->SetDepthStencilSurface(nullptr);
    device->SetRenderState(D3DRS_ZENABLE, FALSE);
    device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    device->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    device->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    device->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    device->SetTexture(0, source);
    device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_POINT);
    device->SetSamplerState(0, D3DSAMP_MAXMIPLEVEL, 0);
    device->SetSamplerState(0, D3DSAMP_MIPMAPLODBIAS, 0);
    device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
    device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
    device->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
    device->SetPixelShader(s_ps);
    const float params[4] = {share, static_cast<float>(levels - 1), 0.0f, 0.0f};
    device->SetPixelShaderConstantF(0, params, 1);
    s_quad.draw(device, desc.Width, desc.Height);
    device->SetRenderTarget(0, savedTarget);
    device->SetDepthStencilSurface(savedDepth);
    if (savedTarget) savedTarget->Release();
    if (savedDepth) savedDepth->Release();
    level0->Release();
    state->Apply();
    state->Release();
    copy->GenerateMipSubLevels();
    slot->copy = copy;
    static int s_lines = 0;
    if (s_lines++ < 4)
        TMVS_LOG("water: calm: the water's normal map (%ux%u, format %u, %lu mip levels) copied with its ripples at %.0f %% (towards its own average), "
                 "the copy with its mip chain",
                 desc.Width, desc.Height, static_cast<unsigned>(desc.Format), levels, share * 100.0f);
    return copy;
}

void dumpDrawShaders(IDirect3DDevice9* device, const void* shader, int normalStage, const wchar_t* name, bool& done); // below

void waterCalmBeforeDraw(IDirect3DDevice9* device) {
    g_calmStage = -1;
    const Settings& s = Config::get().settings;
    if (!s.enabled || s.waterLook == 0 || s.waterCalm <= 0.0f || hook::foreignDrawCaller()) return;
    if (engine::currentMaterial() != engine::Material::Water) return;
    const void* shader = engine::currentShader();
    static std::unordered_map<const void*, int> s_stages;
    static int s_map = -1;
    if (s_map != engine::mapLoads()) {
        s_map = engine::mapLoads();
        s_stages.clear();
    }
    wchar_t files[2048] = {};
    auto it = s_stages.find(shader);
    const bool first = it == s_stages.end();
    const int stage = first ? waterNormalStage(shader, files, 2048) : it->second;
    if (first && s_stages.size() < 256) s_stages[shader] = stage;
    IDirect3DBaseTexture9* base = nullptr;
    if (FAILED(device->GetTexture(stage, &base)) || !base) return;
    const DWORD levels = base->GetLevelCount();
    base->Release();
    const float calm = std::min(s.waterCalm, 1.0f);
    device->GetSamplerState(stage, D3DSAMP_MIPMAPLODBIAS, &g_calmSaved[0]);
    device->GetSamplerState(stage, D3DSAMP_MAXMIPLEVEL, &g_calmSaved[1]);
    float bias = 0.0f;
    memcpy(&bias, &g_calmSaved[0], sizeof(bias));
    bias += calm * 4.0f;
    DWORD value = 0;
    memcpy(&value, &bias, sizeof(value));
    device->SetSamplerState(stage, D3DSAMP_MIPMAPLODBIAS, value);
    const DWORD finest = std::min<DWORD>(levels > 0 ? levels - 1 : 0, static_cast<DWORD>(calm * 4.0f));
    if (finest > g_calmSaved[1]) device->SetSamplerState(stage, D3DSAMP_MAXMIPLEVEL, finest);
    g_calmStage = stage;
    // The ripples' strength (calmNormalCopy): the game's map put back after the draw.
    g_calmTextureSaved = nullptr;
    {
        IDirect3DBaseTexture9* normal = nullptr;
        if (SUCCEEDED(device->GetTexture(stage, &normal)) && normal) {
            if (IDirect3DTexture9* calmer = calmNormalCopy(device, normal, mirrorms::calmRippleShare(calm, s.sharpWaterMirror))) {
                hook::InternalScope internal;
                g_calmTextureSaved = normal; // keeps the reference until waterCalmAfterDraw
                device->SetTexture(stage, calmer);
            } else {
                normal->Release();
            }
        }
    }
    // Calm shows the game's own mirror image (SeaRenderReflection) and pool floor (SeaRenderRefraction):
    // render targets its own cameras draw ("into square targets" in the perf lines), smaller than the
    // screen. A point-sampled one gets bilinear filtering for this draw. Each such target once a map in
    // the log: in my log of 2026-12-05 both were 512x512 and already bilinear (min/mag filter 2), so the
    // blocks and stairs in the water (my screens 397/398) are their size: SharpWaterMirror (below).
    g_calmFiltered = 0;
    static int s_targetLines = 0;
    for (DWORD i = 0; i < 8; i++) {
        IDirect3DBaseTexture9* t = nullptr;
        if (FAILED(device->GetTexture(i, &t)) || !t) continue;
        D3DSURFACE_DESC d{};
        const bool target = t->GetType() == D3DRTYPE_TEXTURE && SUCCEEDED(static_cast<IDirect3DTexture9*>(t)->GetLevelDesc(0, &d)) &&
                            (d.Usage & D3DUSAGE_RENDERTARGET) != 0;
        t->Release();
        // Only 8-bit colour (the mirror image, the pool floor): a float or depth/distance target must stay
        // point-filtered (a float format is not even filterable on many cards).
        if (!target || (d.Format != D3DFMT_A8R8G8B8 && d.Format != D3DFMT_X8R8G8B8)) continue;
        DWORD minF = 0, magF = 0;
        device->GetSamplerState(i, D3DSAMP_MINFILTER, &minF);
        device->GetSamplerState(i, D3DSAMP_MAGFILTER, &magF);
        const bool point = minF == D3DTEXF_POINT || magF == D3DTEXF_POINT;
        if (first && s_targetLines < 24) {
            s_targetLines++;
            TMVS_LOG("water: calm: stage %lu of the water draw is the game's render target %ux%u (format %u), min filter %lu, mag filter %lu%s", i,
                     d.Width, d.Height, static_cast<unsigned>(d.Format), minF, magF, point ? ": bilinear for the water" : "");
        }
        if (!point) continue;
        g_calmFilterSaved[i][0] = minF;
        g_calmFilterSaved[i][1] = magF;
        device->SetSamplerState(i, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        device->SetSamplerState(i, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        g_calmFiltered |= 1u << i;
    }
    if (first) {
        static bool s_waterDumped = false;
        dumpDrawShaders(device, shader, stage, L"water_shader.txt", s_waterDumped);
        DWORD minFilter = 0, mipFilter = 0;
        device->GetSamplerState(stage, D3DSAMP_MINFILTER, &minFilter);
        device->GetSamplerState(stage, D3DSAMP_MIPFILTER, &mipFilter);
        TMVS_LOG("water: calm: the water draw's normal map on stage %d (%lu mip levels, min filter %lu, mip filter %lu), %.1f levels softer; its textures: %ls",
                 stage, levels, minFilter, mipFilter, calm * 4.0f, files[0] ? files : L"(none read)");
    }
}

void waterCalmAfterDraw(IDirect3DDevice9* device) {
    if (g_calmStage < 0) return;
    for (DWORD i = 0; i < 8; i++) {
        if (!(g_calmFiltered & (1u << i))) continue;
        device->SetSamplerState(i, D3DSAMP_MINFILTER, g_calmFilterSaved[i][0]);
        device->SetSamplerState(i, D3DSAMP_MAGFILTER, g_calmFilterSaved[i][1]);
    }
    g_calmFiltered = 0;
    if (g_calmTextureSaved) {
        hook::InternalScope internal;
        device->SetTexture(g_calmStage, g_calmTextureSaved);
        g_calmTextureSaved->Release();
        g_calmTextureSaved = nullptr;
    }
    device->SetSamplerState(g_calmStage, D3DSAMP_MIPMAPLODBIAS, g_calmSaved[0]);
    device->SetSamplerState(g_calmStage, D3DSAMP_MAXMIPLEVEL, g_calmSaved[1]);
    g_calmStage = -1;
}

// SharpWaterMirror: the game's own mirror image on its water. The game draws it with a camera of its
// own into a render target, SeaRenderReflection, 512 x 512 (A8R8G8B8 with an automatic mip chain, my
// tmvs.log 2026-12-05) and already samples it bilinearly: stretched over the screen one of its texels
// covers 5 x 2.7 pixels at 1440p, the stairs and blocks in the water (my screens 397/398). The bilinear
// filtering above changed nothing there. So the texture is made bigger in its place: the material's
// CDx9TextureKeeper holds it (+0xc, engine::materialTextureSlot) and everything the game does with it
// reads it from there (Ghidra, TMNF): CVisionViewportDx9::RenderTargetSet (0x009b4e70) binds its level 0,
// _RenderTargetSetDevice_ (0x009b46d0) takes the viewport from that surface's size (GetDesc) and keeps
// the screen's depth buffer while that is at least as large (else it makes one of the target's size),
// SetStageTexture binds it for the water's draw; CDx9TextureKeeper::OnDeviceLost (0x00963850) and
// Release (0x00963770) release it. The swap, at the water's draw: a texture made as the game made its
// own (levels, usage, format: hook::gameTargetCreation), its side the largest power of two up to 4x and
// up to the screen's shorter side (the screen's depth buffer stays large enough), the game's picture
// stretched into it, put into the slot. The keeper owns it from then on; the game's own texture is
// released (the device still holds it while it is bound). A keeper made anew (device reset, next map)
// has a 512 one again, swapped at its first water draw. Off (or effects off): the game's size put back
// the same way. GPU cost: the perf line's "its other cameras ... into square targets" (the mirror's camera).
// The pool floor (SeaRenderRefraction) the same way since 2026-12-06: the game draws it with a camera of
// its own too, no copy of the screen (my trace_1: RenderCamera into the 512 texture itself, no
// multisampling, the screen's depth buffer, cleared fd313334), and the water samples it at the screen
// position. At 256 (my log 2026-12-06) one texel is 10 x 5 pixels: the stairs about 20 px wide along the
// pool walls (my screen 422). Only the mirror has a multisampled camera target (MirrorMs above).
struct WaterMirror {
    const wchar_t* texture;                // the material's texture name
    const char* label;                     // the log's words
    IDirect3DBaseTexture9* ours = nullptr; // the bigger texture in the game's slot (compared, never used)
    IDirect3DBaseTexture9* previous = nullptr; // ours before the map change (compared only, maybe freed)
    UINT side = 0;                         // ... its side
    UINT gameSide = 0, levels = 0;         // the game's own texture (to put it back)
    DWORD usage = 0;
    D3DFORMAT format = D3DFMT_UNKNOWN;
    std::unordered_map<const void*, IDirect3DBaseTexture9**> slots; // per water material, this map
    int map = -1;
    int swaps = 0, lookups = 0;            // this map: swaps made, slots looked up
    unsigned logged = 0;                   // bits: log lines given once a session
};
WaterMirror g_mirror{L"SeaRenderReflection", "sharp mirror"};
WaterMirror g_refraction{L"SeaRenderRefraction", "sharp pool floor"};

// A new map: its keeper has a texture of its own and releases ours with the old one. Nothing is compared with
// ours (render targets, the mirror camera's resolve) until a water draw shows the slot still holding it
// (mirrorms::checkOurs: Readopt). Also from the target checks, which can come before the new map's first water draw.
void waterTargetMapCheck(WaterMirror& t) {
    if (t.map == engine::mapLoads()) return;
    t.map = engine::mapLoads();
    t.slots.clear();
    t.swaps = t.lookups = 0;
    if (t.ours) {
        t.previous = t.ours;
        t.ours = nullptr;
        if (&t != &g_refraction) releaseMirrorMs();
    }
}

bool waterRefractionTarget(IDirect3DSurface9* rt) {
    waterTargetMapCheck(g_refraction);
    if (!rt || !g_refraction.ours) return false;
    IDirect3DTexture9* container = nullptr;
    if (FAILED(rt->GetContainer(IID_IDirect3DTexture9, reinterpret_cast<void**>(&container))) || !container) return false;
    container->Release();
    return container == g_refraction.ours;
}

UINT waterMirrorSwappedSide() {
    waterTargetMapCheck(g_mirror);
    return g_mirror.ours ? g_mirror.side : 0;
}

bool waterMirrorTarget(IDirect3DSurface9* rt) {
    waterTargetMapCheck(g_mirror);
    if (!rt || !g_mirror.ours) return false;
    IDirect3DTexture9* container = nullptr;
    if (FAILED(rt->GetContainer(IID_IDirect3DTexture9, reinterpret_cast<void**>(&container))) || !container) return false;
    container->Release();
    return container == g_mirror.ours;
}

IDirect3DBaseTexture9* readMirrorSlot(IDirect3DBaseTexture9** slot) {
    __try {
        return *slot;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

// Puts `next` into the slot if it still holds `expected`.
bool writeMirrorSlot(IDirect3DBaseTexture9** slot, IDirect3DBaseTexture9* expected, IDirect3DBaseTexture9* next) {
    __try {
        if (*slot != expected) return false;
        *slot = next;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void waterTargetLogOnce(WaterMirror& m, unsigned bit, const char* text) {
    if (m.logged & bit) return;
    m.logged |= bit;
    TMVS_LOG("water: %s: %s", m.label, text);
}

void mirrorLogOnce(unsigned bit, const char* text) {
    waterTargetLogOnce(g_mirror, bit, text);
}

// The mirror's side for a game texture of `gameSide`: up to 4x, a power of two, at most the screen's
// shorter side (its depth buffer then serves the mirror's camera as it serves the game's 512).
UINT waterMirrorSide(IDirect3DDevice9* device, UINT gameSide) {
    IDirect3DSurface9* back = nullptr;
    D3DSURFACE_DESC b{};
    if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back)) || !back) return gameSide;
    back->GetDesc(&b);
    back->Release();
    D3DCAPS9 caps{};
    device->GetDeviceCaps(&caps);
    const UINT limit = std::min({b.Width, b.Height, gameSide * 4, static_cast<UINT>(caps.MaxTextureWidth), static_cast<UINT>(caps.MaxTextureHeight)});
    UINT side = gameSide;
    while (side * 2 <= limit) side *= 2;
    return side;
}

// A texture of `side` made like the game's, with the picture of `from` stretched into it.
IDirect3DTexture9* makeMirrorTexture(IDirect3DDevice9* device, IDirect3DTexture9* from, UINT side, UINT levels, DWORD usage, D3DFORMAT format) {
    hook::InternalScope internal;
    IDirect3DTexture9* texture = nullptr;
    const HRESULT hr = device->CreateTexture(side, side, levels, usage, format, D3DPOOL_DEFAULT, &texture, nullptr);
    if (FAILED(hr) || !texture) {
        TMVS_LOG("water: sharp mirror: no %ux%u texture (0x%08lx): the game's mirror stays", side, side, static_cast<unsigned long>(hr));
        return nullptr;
    }
    IDirect3DSurface9 *src = nullptr, *dst = nullptr;
    from->GetSurfaceLevel(0, &src);
    texture->GetSurfaceLevel(0, &dst);
    if (src && dst && FAILED(device->StretchRect(src, nullptr, dst, nullptr, D3DTEXF_LINEAR))) device->ColorFill(dst, nullptr, 0);
    if (src) src->Release();
    if (dst) dst->Release();
    if (usage & D3DUSAGE_AUTOGENMIPMAP) texture->GenerateMipSubLevels();
    return texture;
}

void waterTargetBeforeDraw(IDirect3DDevice9* device, WaterMirror& t, bool want) {
    if (!want && !t.ours) return;
    waterTargetMapCheck(t);
    const void* shader = engine::currentShader();
    auto it = t.slots.find(shader);
    if (it == t.slots.end()) {
        // Each look reads the textures' file names through the game (a string each): a few a map.
        if (t.lookups >= 16 || t.slots.size() >= 16) return;
        t.lookups++;
        it = t.slots.emplace(shader, engine::materialTextureSlot(shader, t.texture)).first;
        if (!it->second) waterTargetLogOnce(t, 1, "a water draw without the game's texture found: nothing to do there");
    }
    IDirect3DBaseTexture9** const slot = it->second;
    if (!slot) return;
    IDirect3DBaseTexture9* const game = readMirrorSlot(slot);
    // The slot's texture must be bound for this very draw, else the slot is stale (looked up again).
    bool bound = false;
    for (DWORD i = 0; i < 8 && game && !bound; i++) {
        IDirect3DBaseTexture9* t = nullptr;
        if (FAILED(device->GetTexture(i, &t)) || !t) continue;
        bound = t == game;
        t->Release();
    }
    if (!bound) {
        t.slots.erase(it);
        return;
    }
    if (game->GetType() != D3DRTYPE_TEXTURE) return;
    IDirect3DTexture9* const texture = static_cast<IDirect3DTexture9*>(game);
    D3DSURFACE_DESC d{};
    if (FAILED(texture->GetLevelDesc(0, &d))) return;
    switch (mirrorms::checkOurs(t.ours, t.previous, game, d.Width, t.side)) {
        case mirrorms::OursCheck::Readopt:
            t.ours = game; // the keeper kept ours over the map change
            t.previous = nullptr;
            break;
        case mirrorms::OursCheck::Forget:
            // The game made its texture anew: ours is gone with the old one (also when it is not swapped again,
            // 4 times on this map), so no target or resolve is taken for ours any more.
            t.ours = nullptr;
            t.previous = nullptr;
            if (&t != &g_refraction) releaseMirrorMs();
            break;
        case mirrorms::OursCheck::Keep:
            break;
    }
    const bool ours = game == t.ours && d.Width == t.side;
    if (want == ours) return;
    if (!want) {
        // Back to the game's own size.
        IDirect3DTexture9* back = makeMirrorTexture(device, texture, t.gameSide, t.levels, t.usage, t.format);
        if (!back) return;
        if (!writeMirrorSlot(slot, game, back)) {
            back->Release();
            return;
        }
        game->Release(); // ours: the keeper's reference
        t.ours = nullptr;
        if (&t != &g_refraction) releaseMirrorMs();
        TMVS_LOG("water: %s off: the game's image back at %ux%u", t.label, t.gameSide, t.gameSide);
        return;
    }
    if (t.swaps >= 4) {
        waterTargetLogOnce(t, 2, "the game made its texture anew 4 times on this map: left at its own size until the next map");
        return;
    }
    if (!(d.Usage & D3DUSAGE_RENDERTARGET) || d.Pool != D3DPOOL_DEFAULT || d.Width != d.Height || d.MultiSampleType != D3DMULTISAMPLE_NONE ||
        (d.Format != D3DFMT_A8R8G8B8 && d.Format != D3DFMT_X8R8G8B8)) {
        char text[160];
        sprintf_s(text, "the game's texture is %ux%u (format %u, usage 0x%lx, pool %u), not a square 8-bit render target: left as it is", d.Width,
                  d.Height, static_cast<unsigned>(d.Format), d.Usage, static_cast<unsigned>(d.Pool));
        waterTargetLogOnce(t, 4, text);
        return;
    }
    UINT levels = texture->GetLevelCount();
    DWORD usage = D3DUSAGE_RENDERTARGET;
    if (!hook::gameTargetCreation(game, &levels, &usage)) {
        // Not made through the hooks: before them, or ours (the game's size put back when the effects were off, F7).
        // An automatic mip chain reports one level; it is kept (my log 2026-12-05: after F7 off and on the bigger
        // mirror had lost it, "levels 1, usage 0x1").
        mirrorms::chainWithoutCreation(d.Usage, d.Width, d.Format, t.gameSide, t.format, t.usage, &levels, &usage);
        if (!(usage & D3DUSAGE_AUTOGENMIPMAP)) waterTargetLogOnce(t, 8, "the game's texture was made before the hooks: its mip chain as the texture reports it");
    }
    usage &= D3DUSAGE_RENDERTARGET | D3DUSAGE_AUTOGENMIPMAP;
    const UINT side = waterMirrorSide(device, d.Width);
    if (side <= d.Width) {
        char text[128];
        sprintf_s(text, "the screen is too small for a bigger one than the game's %ux%u", d.Width, d.Height);
        waterTargetLogOnce(t, 16, text);
        return;
    }
    IDirect3DTexture9* big = makeMirrorTexture(device, texture, side, levels, usage, d.Format);
    if (!big) return;
    if (!writeMirrorSlot(slot, game, big)) {
        big->Release();
        return;
    }
    game->Release(); // the keeper's reference to the game's own (the device holds it while it is bound)
    t.swaps++;
    t.ours = big;
    t.previous = nullptr;
    t.side = side;
    t.gameSide = d.Width;
    t.levels = levels;
    t.usage = usage;
    t.format = d.Format;
    const double mb = side * side * 4.0 * ((usage & D3DUSAGE_AUTOGENMIPMAP) || levels != 1 ? 4.0 / 3.0 : 1.0) / (1024.0 * 1024.0);
    TMVS_LOG("water: %s: the game's image (%ls) %ux%u -> %ux%u (levels %u, usage 0x%lx, %.1f MB video memory); "
             "its camera's GPU time: the perf line's other cameras into square targets",
             t.label, t.texture, d.Width, d.Height, side, side, levels, usage, mb);
}

// The mirror and the pool floor, both with SharpWaterMirror.
void waterMirrorBeforeDraw(IDirect3DDevice9* device) {
    if (engine::legacy() || engine::currentMaterial() != engine::Material::Water || hook::foreignDrawCaller()) return;
    const Settings& s = Config::get().settings;
    const bool want = s.enabled && s.sharpWaterMirror;
    waterTargetBeforeDraw(device, g_mirror, want);
    waterTargetBeforeDraw(device, g_refraction, want);
}


// Once a session: a draw's pixel and vertex shader as the device runs them (disassembly), into a text file
// next to tmvs.log (road_shader.txt: how the normal map feeds the road's specular; water_shader.txt: how
// far the sea's normal map bends its mirror and pool floor), with its stages and constants.
void dumpDrawShaders(IDirect3DDevice9* device, const void* shader, int normalStage, const wchar_t* name, bool& done) {
    if (done) return;
    done = true;
    const std::wstring path = log::dataDir() + L"\\" + name;
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f) return;
    wchar_t file[512] = {}, files[2048] = {};
    if (!engine::materialFile(shader, file, 512)) wcscpy_s(file, L"(no shader file)");
    if (!engine::materialTextures(shader, files, 2048)) wcscpy_s(files, L"(none read)");
    fprintf(f, "// %ls\n// textures: %ls\n// normal map at stage %d\n", file, files, normalStage);
    auto dump = [f](const char* what, IUnknown* object, bool pixel) {
        if (!object) return;
        UINT size = 0;
        HRESULT hr = pixel ? static_cast<IDirect3DPixelShader9*>(object)->GetFunction(nullptr, &size)
                           : static_cast<IDirect3DVertexShader9*>(object)->GetFunction(nullptr, &size);
        if (FAILED(hr) || !size) return;
        std::vector<BYTE> code(size);
        hr = pixel ? static_cast<IDirect3DPixelShader9*>(object)->GetFunction(code.data(), &size)
                   : static_cast<IDirect3DVertexShader9*>(object)->GetFunction(code.data(), &size);
        if (FAILED(hr)) return;
        ID3DBlob* text = nullptr;
        if (SUCCEEDED(D3DDisassemble(code.data(), size, 0, nullptr, &text)) && text) {
            fprintf(f, "\n// ==== %s\n", what);
            fwrite(text->GetBufferPointer(), 1, text->GetBufferSize() ? text->GetBufferSize() - 1 : 0, f);
            text->Release();
        }
    };
    IDirect3DPixelShader9* ps = nullptr;
    IDirect3DVertexShader9* vs = nullptr;
    device->GetPixelShader(&ps);
    device->GetVertexShader(&vs);
    dump("pixel shader", ps, true);
    dump("vertex shader", vs, false);
    float constants[16 * 4] = {};
    if (SUCCEEDED(device->GetPixelShaderConstantF(0, constants, 16))) {
        fprintf(f, "\n// ==== pixel shader constants c0..c15 at the draw\n");
        for (int i = 0; i < 16; i++) fprintf(f, "// c%d = %g %g %g %g\n", i, constants[i * 4], constants[i * 4 + 1], constants[i * 4 + 2], constants[i * 4 + 3]);
    }
    float vsConstants[32 * 4] = {};
    if (SUCCEEDED(device->GetVertexShaderConstantF(0, vsConstants, 32))) {
        fprintf(f, "\n// ==== vertex shader constants c0..c31 at the draw\n");
        for (int i = 0; i < 32; i++)
            fprintf(f, "// c%d = %g %g %g %g\n", i, vsConstants[i * 4], vsConstants[i * 4 + 1], vsConstants[i * 4 + 2], vsConstants[i * 4 + 3]);
    }
    fprintf(f, "\n// ==== stages at the draw (the mod's own copies already bound where it swaps them)\n");
    for (DWORD i = 0; i < 8; i++) {
        IDirect3DBaseTexture9* t = nullptr;
        if (FAILED(device->GetTexture(i, &t)) || !t) continue;
        D3DSURFACE_DESC d{};
        if (t->GetType() == D3DRTYPE_TEXTURE) static_cast<IDirect3DTexture9*>(t)->GetLevelDesc(0, &d);
        const DWORD levels = t->GetLevelCount();
        t->Release();
        DWORD minF = 0, magF = 0, mipF = 0, addrU = 0, addrV = 0, bias = 0, maxMip = 0;
        device->GetSamplerState(i, D3DSAMP_MINFILTER, &minF);
        device->GetSamplerState(i, D3DSAMP_MAGFILTER, &magF);
        device->GetSamplerState(i, D3DSAMP_MIPFILTER, &mipF);
        device->GetSamplerState(i, D3DSAMP_ADDRESSU, &addrU);
        device->GetSamplerState(i, D3DSAMP_ADDRESSV, &addrV);
        device->GetSamplerState(i, D3DSAMP_MIPMAPLODBIAS, &bias);
        device->GetSamplerState(i, D3DSAMP_MAXMIPLEVEL, &maxMip);
        float lodBias = 0.0f;
        memcpy(&lodBias, &bias, sizeof(lodBias));
        fprintf(f, "// s%lu: %ux%u format %u, %lu levels, usage 0x%lx, pool %u; filters min %lu mag %lu mip %lu, address %lu/%lu, lod bias %.2f, max mip %lu\n",
                i, d.Width, d.Height, static_cast<unsigned>(d.Format), levels, d.Usage, static_cast<unsigned>(d.Pool), minF, magF, mipF, addrU, addrV,
                lodBias, maxMip);
    }
    if (ps) ps->Release();
    if (vs) vs->Release();
    fclose(f);
    TMVS_LOG("shaders of the draw written to %ls (%ls)", path.c_str(), file);
}

// RoadSheenFix: the light bands along the kerbs of curves that move with the view. The road's pixel shader
// (road_shader.txt, my dump 2026-11-30): spec = cube reflection (s5, DefaultCubeReflectSoft) at R = reflect(eye, n)
// x FresnelSpec (s6) at (dot(-eye, n), the spec map's alpha) x a horizon cut, times the spec map. At grazing angles
// the Fresnel column is near its top, and where a banked curve tilts R into the bright sunset horizon of the cube
// the road takes a band of sky. The normal map flat did nothing for it (my test: the geometric normal is as
// grazing); the map white tilted R away from the horizon and the band went. So for road draws the FresnelSpec
// texture is swapped for a copy whose grazing part (the first half of its columns, dot(-eye, n) below 0.5) is
// held at the value the column at 0.5 has and cut to 60 % towards grazing: reflections at steeper angles and the
// normal map's relief stay.
struct FresnelCopy {
    IDirect3DBaseTexture9* source = nullptr; // the game's (not AddRef'd: only compared)
    gfx::Target damped;
    bool failed = false;
};
// One copy per game texture: on ESWC every material holds its own FresnelSpec (my log 2026-12-01: with one slot
// the copy was made again on every draw).
constexpr int kSheenSlots = 32;
FresnelCopy g_fresnelSlots[kSheenSlots];
IDirect3DBaseTexture9* g_sheenSaved = nullptr;
int g_sheenStage = -1;

// The stage of the road material's FresnelSpec texture (its place in the texture list), -1 none.
int roadFresnelStage(const void* shader) {
    static std::unordered_map<const void*, int> s_stage;
    static int s_map = -1;
    if (s_map != engine::mapLoads()) {
        s_map = engine::mapLoads();
        s_stage.clear();
    }
    auto it = s_stage.find(shader);
    if (it != s_stage.end()) return it->second;
    int result = -1;
    wchar_t files[2048] = {};
    if (engine::materialTextures(shader, files, 2048)) {
        int index = 0;
        for (const wchar_t* at = files; at && *at && index < 8; index++) {
            const wchar_t* next = wcschr(at, L';');
            std::wstring name(at, next ? static_cast<size_t>(next - at) : wcslen(at));
            for (wchar_t& ch : name) ch = static_cast<wchar_t>(towlower(ch));
            if (name.find(L"fresnelspec") != std::wstring::npos) {
                result = index;
                break;
            }
            at = next ? next + 1 : nullptr;
            while (at && *at == L' ') at++;
        }
    }
    if (s_stage.size() < 4096) s_stage[shader] = result;
    return result;
}

void releaseFresnelCopy() {
    for (FresnelCopy& c : g_fresnelSlots) {
        c.damped.destroy();
        c = FresnelCopy();
    }
}

// The damped copy of the game's FresnelSpec, drawn on the GPU into our own A8R8G8B8 target of its size (any format
// or pool: the game's is DXT1 or not lockable, my log 2026-11-30 20:40). Its columns are dot(-eye, n): below 0.6
// each texel is held at most at the column at 0.6 and cut towards grazing to a quarter of it (my RoadStage tests:
// FresnelSpec black took the band nearly off, the cube reflection black fully). Below dot 0.15 (the road from about
// 15 m ahead of the chase camera on) it fades on to a tenth: the rest of the glare far down the road against a low
// sun (my test 2026-12-01: less with the fix on, but still there in the distance). Null when it can't be made
// (logged once).
IDirect3DTexture9* dampedFresnel(IDirect3DDevice9* device, IDirect3DBaseTexture9* source) {
    FresnelCopy* slot = nullptr;
    for (FresnelCopy& c : g_fresnelSlots) {
        if (c.source == source) {
            if (c.damped.valid()) return c.damped.texture;
            if (c.failed) return nullptr;
            slot = &c;
            break;
        }
        if (!slot && !c.source) slot = &c;
    }
    if (!slot) return nullptr; // all slots taken: the game's own
    FresnelCopy& g_fresnel = *slot;
    g_fresnel.damped.destroy();
    g_fresnel.source = source;
    g_fresnel.failed = false;
    auto fail = [&g_fresnel](const char* why) {
        g_fresnel.failed = true;
        TMVS_LOG("road: RoadSheenFix can't copy the road's FresnelSpec (%s): left as the game draws it", why);
        return static_cast<IDirect3DTexture9*>(nullptr);
    };
    if (!source || source->GetType() != D3DRTYPE_TEXTURE) return fail("not a 2D texture");
    D3DSURFACE_DESC desc{};
    static_cast<IDirect3DTexture9*>(source)->GetLevelDesc(0, &desc);
    static IDirect3DPixelShader9* s_ps = nullptr;
    static gfx::Quad s_quad;
    static bool s_tried = false;
    if (!s_tried) {
        s_tried = true;
        static const char* kSource =
            "sampler2D src : register(s0);\n"
            "float4 p : register(c0); // x: the column held, y: the share left at grazing, z: where the far fade starts, w: its share left\n"
            "float4 main(float2 uv : TEXCOORD0) : COLOR {\n"
            "    float4 v = tex2D(src, uv);\n"
            "    if (uv.x < p.x) {\n"
            "        float4 cap = tex2D(src, float2(p.x, uv.y));\n"
            "        v = min(v, cap) * lerp(p.y, 1.0, uv.x / p.x);\n"
            "    }\n"
            "    v *= lerp(p.w, 1.0, smoothstep(0.0, p.z, uv.x));\n"
            "    return v;\n"
            "}\n";
        s_ps = gfx::compilePixelShader(device, kSource, "main", "FresnelDamp");
        if (!s_quad.init(device)) s_ps = nullptr;
    }
    if (!s_ps) return fail("its shader could not be made");
    if (!g_fresnel.damped.create(device, desc.Width, desc.Height, D3DFMT_A8R8G8B8)) return fail("no video memory");
    IDirect3DStateBlock9* state = nullptr;
    if (FAILED(device->CreateStateBlock(D3DSBT_ALL, &state)) || !state) return fail("no state block");
    IDirect3DSurface9* savedTarget = nullptr;
    IDirect3DSurface9* savedDepth = nullptr;
    device->GetRenderTarget(0, &savedTarget);
    device->GetDepthStencilSurface(&savedDepth);
    device->SetRenderTarget(0, g_fresnel.damped.surface);
    device->SetDepthStencilSurface(nullptr);
    device->SetRenderState(D3DRS_ZENABLE, FALSE);
    device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    device->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    device->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    device->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    device->SetTexture(0, source);
    device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    device->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
    device->SetPixelShader(s_ps);
    const float params[4] = {0.6f, 0.25f, 0.15f, 0.1f};
    device->SetPixelShaderConstantF(0, params, 1);
    s_quad.draw(device, desc.Width, desc.Height);
    device->SetRenderTarget(0, savedTarget);
    device->SetDepthStencilSurface(savedDepth);
    if (savedTarget) savedTarget->Release();
    if (savedDepth) savedDepth->Release();
    state->Apply();
    state->Release();
    static int s_fresnelLines = 0;
    if (s_fresnelLines++ < 4) TMVS_LOG("road: RoadSheenFix: the road's FresnelSpec (%ux%u, format %u, %lu mip levels; the copy 1) copied, held below dot 0.6, cut to a quarter at grazing "
             "and faded to a tenth below dot 0.15 (the far road)",
             desc.Width, desc.Height, static_cast<unsigned>(desc.Format), source->GetLevelCount());
    return g_fresnel.damped.texture;
}

// RoadSheenFix, part two: the faint rest of the band (my test 2026-11-30 21:05 with the Fresnel damped) is the
// cube reflection's bright horizon itself (the cube black took the band off fully). The road draws get a copy of
// DefaultCubeReflectSoft whose horizon (directions within about 17 degrees of level) is dimmed to 70 %, drawn on
// the GPU face by face; the sky above and the ground below stay. [Debug] RoadHorizonDamp=0: not done.
struct CubeCopy {
    IDirect3DBaseTexture9* source = nullptr; // the game's (not AddRef'd: only compared)
    IDirect3DCubeTexture9* damped = nullptr;
    bool failed = false;
};
CubeCopy g_cubeSlots[kSheenSlots]; // one per game cube, as the Fresnel copies
IDirect3DBaseTexture9* g_cubeSaved = nullptr;
int g_cubeStage = -1;

int roadTextureStage(const void* shader, const wchar_t* part) {
    static std::unordered_map<std::wstring, std::unordered_map<const void*, int>> s_stage;
    static int s_map = -1;
    if (s_map != engine::mapLoads()) {
        s_map = engine::mapLoads();
        s_stage.clear();
    }
    auto& cache = s_stage[part];
    auto it = cache.find(shader);
    if (it != cache.end()) return it->second;
    int result = -1;
    wchar_t files[2048] = {};
    if (engine::materialTextures(shader, files, 2048)) {
        int index = 0;
        for (const wchar_t* at = files; at && *at && index < 8; index++) {
            const wchar_t* next = wcschr(at, L';');
            std::wstring name(at, next ? static_cast<size_t>(next - at) : wcslen(at));
            for (wchar_t& ch : name) ch = static_cast<wchar_t>(towlower(ch));
            if (name.find(part) != std::wstring::npos) {
                result = index;
                break;
            }
            at = next ? next + 1 : nullptr;
            while (at && *at == L' ') at++;
        }
    }
    if (cache.size() < 4096) cache[shader] = result;
    return result;
}

void releaseCubeCopy() {
    for (CubeCopy& c : g_cubeSlots) {
        gfx::release(c.damped);
        c = CubeCopy();
    }
}

IDirect3DCubeTexture9* dampedCube(IDirect3DDevice9* device, IDirect3DBaseTexture9* source) {
    CubeCopy* slot = nullptr;
    for (CubeCopy& c : g_cubeSlots) {
        if (c.source == source) {
            if (c.damped) return c.damped;
            if (c.failed) return nullptr;
            slot = &c;
            break;
        }
        if (!slot && !c.source) slot = &c;
    }
    if (!slot) return nullptr; // all slots taken: the game's own
    CubeCopy& g_cubeCopy = *slot;
    gfx::release(g_cubeCopy.damped);
    g_cubeCopy = CubeCopy();
    g_cubeCopy.source = source;
    auto fail = [&g_cubeCopy](const char* why) {
        g_cubeCopy.failed = true;
        TMVS_LOG("road: RoadSheenFix can't copy the road's reflection cube (%s): left as the game draws it", why);
        return static_cast<IDirect3DCubeTexture9*>(nullptr);
    };
    if (!source || source->GetType() != D3DRTYPE_CUBETEXTURE) return fail("not a cube texture");
    D3DSURFACE_DESC desc{};
    static_cast<IDirect3DCubeTexture9*>(source)->GetLevelDesc(0, &desc);
    static IDirect3DPixelShader9* s_ps = nullptr;
    static gfx::Quad s_quad;
    static bool s_tried = false;
    if (!s_tried) {
        s_tried = true;
        static const char* kSource =
            "samplerCUBE src : register(s0);\n"
            "float4 p : register(c0); // x: the face (0..5)\n"
            "float4 main(float2 uv : TEXCOORD0) : COLOR {\n"
            "    float2 t = uv * 2.0 - 1.0;\n"
            "    float3 d = p.x < 0.5 ? float3(1, -t.y, -t.x) : p.x < 1.5 ? float3(-1, -t.y, t.x) : p.x < 2.5 ? float3(t.x, 1, t.y)\n"
            "             : p.x < 3.5 ? float3(t.x, -1, -t.y) : p.x < 4.5 ? float3(t.x, -t.y, 1) : float3(-t.x, -t.y, -1);\n"
            "    float4 v = texCUBE(src, d);\n"
            "    float level = abs(normalize(d).y);\n"
            "    v.rgb *= lerp(0.7, 1.0, smoothstep(0.05, 0.3, level));\n"
            "    return v;\n"
            "}\n";
        s_ps = gfx::compilePixelShader(device, kSource, "main", "CubeHorizonDamp");
        if (!s_quad.init(device)) s_ps = nullptr;
    }
    if (!s_ps) return fail("its shader could not be made");
    // The copy keeps a mip chain when the game's cube has one: the road's shader reads it with plain texld, so on
    // a bumpy normal map (the ribs of TurboRoulette, the turbo pads' waves) the game's cube is read from its
    // smaller, softer levels. A copy of level 0 alone made those reflections sharp and grainy: wavy white streaks
    // and dots on the pads (my screens 400/401). The chain is generated from the damped level 0.
    const DWORD sourceLevels = source->GetLevelCount();
    bool mipped = false;
    if (sourceLevels > 1) {
        IDirect3D9* d3d = nullptr;
        D3DDEVICE_CREATION_PARAMETERS creation{};
        D3DDISPLAYMODE mode{};
        if (SUCCEEDED(device->GetDirect3D(&d3d)) && d3d) {
            mipped = SUCCEEDED(device->GetCreationParameters(&creation)) && SUCCEEDED(device->GetDisplayMode(0, &mode)) &&
                     d3d->CheckDeviceFormat(creation.AdapterOrdinal, creation.DeviceType, mode.Format, D3DUSAGE_RENDERTARGET | D3DUSAGE_AUTOGENMIPMAP,
                                            D3DRTYPE_CUBETEXTURE, D3DFMT_A8R8G8B8) == D3D_OK;
            d3d->Release();
        }
        if (mipped && (FAILED(device->CreateCubeTexture(desc.Width, 0, D3DUSAGE_RENDERTARGET | D3DUSAGE_AUTOGENMIPMAP, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT,
                                                        &g_cubeCopy.damped, nullptr)) || !g_cubeCopy.damped)) {
            g_cubeCopy.damped = nullptr;
            mipped = false;
        }
    }
    if (!g_cubeCopy.damped &&
        (FAILED(device->CreateCubeTexture(desc.Width, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &g_cubeCopy.damped, nullptr)) ||
         !g_cubeCopy.damped))
        return fail("no video memory");
    IDirect3DStateBlock9* state = nullptr;
    if (FAILED(device->CreateStateBlock(D3DSBT_ALL, &state)) || !state) {
        gfx::release(g_cubeCopy.damped);
        return fail("no state block");
    }
    IDirect3DSurface9* savedTarget = nullptr;
    IDirect3DSurface9* savedDepth = nullptr;
    device->GetRenderTarget(0, &savedTarget);
    device->GetDepthStencilSurface(&savedDepth);
    device->SetDepthStencilSurface(nullptr);
    device->SetRenderState(D3DRS_ZENABLE, FALSE);
    device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    device->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    device->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    device->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    device->SetTexture(0, source);
    device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    device->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
    device->SetPixelShader(s_ps);
    for (int face = 0; face < 6; face++) {
        IDirect3DSurface9* surface = nullptr;
        if (FAILED(g_cubeCopy.damped->GetCubeMapSurface(static_cast<D3DCUBEMAP_FACES>(face), 0, &surface)) || !surface) continue;
        device->SetRenderTarget(0, surface);
        const float params[4] = {static_cast<float>(face), 0.0f, 0.0f, 0.0f};
        device->SetPixelShaderConstantF(0, params, 1);
        s_quad.draw(device, desc.Width, desc.Width);
        surface->Release();
    }
    device->SetRenderTarget(0, savedTarget);
    device->SetDepthStencilSurface(savedDepth);
    if (savedTarget) savedTarget->Release();
    if (savedDepth) savedDepth->Release();
    state->Apply();
    state->Release();
    if (mipped) g_cubeCopy.damped->GenerateMipSubLevels();
    static int s_cubeLines = 0;
    if (s_cubeLines++ < 4) TMVS_LOG("road: RoadSheenFix: the road's reflection cube (%u per face, format %u, %lu mip levels) copied, its horizon at 70 %%%s", desc.Width,
             static_cast<unsigned>(desc.Format), sourceLevels, sourceLevels <= 1 ? "" : mipped ? ", the copy with its mip chain" : ", the copy without mip levels (the card can't make them)");
    return g_cubeCopy.damped;
}

// Game shadows (LegacyGameShadows, the older games, 2.1.1; Off by default): ESWC, Sunrise and Original multiply the
// sunlight of the road and the blocks by the game's own shadow map (road_shader.txt: MapGbxShadow0, texldp, lerp
// from GbxShadowInShaderRgb1 to 1; in trace_0.txt a 4096x4096 D16 depth texture, the depth compare is the
// sampling). Coarse and stair-stepped, it laid blue-grey bands beside the pipes and arches over the road that crawl
// while driving (my screens 453/454; in the game's own image before any effect, the grade made them stronger).
// Our sun shadows do that job. Off: in the main camera every stage holding a depth texture of the game's (not our
// INTZ ones; lightmaps and every colour texture are never touched) gets a white texture instead, and the game's goes
// back after the draw. Effects on only: F7 stays the game's image. The log says once a map what was replaced.
IDirect3DTexture9* g_whiteTexture = nullptr;
struct GameShadowSaved {
    unsigned mask = 0;
    IDirect3DBaseTexture9* texture[16] = {};
} g_gameShadow;

bool gameDepthTexture(IDirect3DBaseTexture9* base, D3DSURFACE_DESC& desc) {
    if (!base || base->GetType() != D3DRTYPE_TEXTURE) return false;
    if (FAILED(static_cast<IDirect3DTexture9*>(base)->GetLevelDesc(0, &desc))) return false;
    if (!(desc.Usage & D3DUSAGE_DEPTHSTENCIL)) return false;
    return desc.Format == D3DFMT_D16 || desc.Format == D3DFMT_D24S8 || desc.Format == D3DFMT_D24X8 || desc.Format == D3DFMT_D32;
}

IDirect3DTexture9* whiteTexture(IDirect3DDevice9* device) {
    if (g_whiteTexture) return g_whiteTexture;
    IDirect3DTexture9* t = nullptr;
    if (FAILED(device->CreateTexture(1, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, nullptr)) || !t) return nullptr;
    D3DLOCKED_RECT lr{};
    if (FAILED(t->LockRect(0, &lr, nullptr, 0))) {
        t->Release();
        return nullptr;
    }
    *static_cast<DWORD*>(lr.pBits) = 0xffffffffu;
    t->UnlockRect(0);
    g_whiteTexture = t;
    return t;
}

void releaseWhiteTexture() {
    if (g_whiteTexture) g_whiteTexture->Release();
    g_whiteTexture = nullptr;
}

void gameShadowBeforeDraw(IDirect3DDevice9* device) {
    g_gameShadow.mask = 0;
    if (!engine::legacy() || !g_scene.inMainCamera || hook::foreignDrawCaller()) return;
    const Settings& s = Config::get().settings;
    if (!s.enabled || s.legacyGameShadows) return;
    // Once a map: each kind of texture replaced (size, format, stage), a few lines at most.
    static int s_map = -1, s_lines = 0;
    static std::set<std::tuple<UINT, UINT, DWORD>> s_seen;
    if (s_map != engine::mapLoads()) {
        s_map = engine::mapLoads();
        s_seen.clear();
        s_lines = 0;
    }
    IDirect3DTexture9* white = nullptr;
    for (DWORD stage = 0; stage < 16; stage++) {
        IDirect3DBaseTexture9* base = nullptr;
        if (FAILED(device->GetTexture(stage, &base)) || !base) continue;
        D3DSURFACE_DESC desc{};
        if (!gameDepthTexture(base, desc)) {
            base->Release();
            continue;
        }
        if (!white) white = whiteTexture(device);
        if (!white) {
            base->Release();
            break;
        }
        if (s_lines < 6 && s_seen.insert({desc.Width, static_cast<UINT>(desc.Format), stage}).second) {
            s_lines++;
            TMVS_LOG("shadow: the game's shadow map (%ux%u %s) at stage %lu left out of the main camera (Game shadows off)", desc.Width, desc.Height,
                     tracer::formatName(desc.Format), stage);
        }
        hook::InternalScope internal;
        g_gameShadow.texture[stage] = base; // keeps the reference until put back
        g_gameShadow.mask |= 1u << stage;
        device->SetTexture(stage, white);
    }
}

void gameShadowAfterDraw(IDirect3DDevice9* device) {
    if (!g_gameShadow.mask) return;
    hook::InternalScope internal;
    for (DWORD stage = 0; stage < 16; stage++) {
        if (!(g_gameShadow.mask & (1u << stage))) continue;
        device->SetTexture(stage, g_gameShadow.texture[stage]);
        g_gameShadow.texture[stage]->Release();
        g_gameShadow.texture[stage] = nullptr;
    }
    g_gameShadow.mask = 0;
}

// Road highlight clamp (LegacyHdrClamp, the older games, 2.1.1; on by default): with Game HDR the game draws into a
// float target, which keeps what its block shaders write above white. On ESWC the road's own sky reflection and sun
// glint (its spec map, tyre-mark patterns and the grates' mesh in it) add up past 1 (capture_454.hdr16: 102 000 pixels
// of the Stadium blocks above 1, up to 1.6); the game's 8-bit target cuts them at white, so in the game they hardly
// show. Taken as real light by the tone curve, they came out as bright tyre-mark shapes beside the dark marks, at
// kerbs and grates most, stronger while driving (my test 2026-12-08: all gone with Game HDR off). On: each Stadium
// block draw of the main camera (not lamps, not cars: their light stays above white) runs a copy of the game's own
// pixel shader whose colour output is saturated (_sat on every write to oC0, nothing else changed); the game's
// shader goes back after the draw. Only while Game HDR's float target is in use.
// The blocks are known by their pixel shader, not by the material: on the older games nearly no draw of the main
// camera tells its material (my log 2026-12-08 21:01: 1.67 million draws, every one "no material", none clamped).
// The blocks' shaders (TDiff_Spec_Nrm TOcc CSpecSoft PC3 and its Trans and Tween kin: road, kerbs, grates, pillars,
// stands, printed banners) are the ones with the soft cube reflection: "ReflectSoft" in their constant table
// (MapReflectSoft, In01Comp1PreMod_ReflectSoft; road_shader.txt). The cars (HemiSpec, CubeInvHemiReflec), the
// grass, the sky, the clouds, the screens and the lamps have other shaders; additive draws are left out as well.
struct ClampedShader {
    IDirect3DPixelShader9* shader = nullptr; // ours (null: could not be made or not a block's)
    bool tried = false;
    bool block = false; // the blocks' shader family (ReflectSoft)
};
std::unordered_map<IDirect3DPixelShader9*, ClampedShader> g_clampedShaders;
IDirect3DPixelShader9* g_clampSaved = nullptr; // the game's, held until put back
unsigned g_clampDraws = 0, g_clampFailed = 0;
// Why a draw of the main camera was or wasn't clamped, for the log once a map (my session 2026-12-08 19:05 had the
// float target but no clamp line: the log tells which test let the draws through).
struct ClampCounts {
    unsigned draws = 0, noHdr = 0, foreign = 0, noShader = 0, notBlock = 0, additive = 0, failed = 0, clamped = 0;
} g_clampCounts;

void releaseClampedShaders() {
    for (auto& entry : g_clampedShaders) gfx::release(entry.second.shader);
    g_clampedShaders.clear();
}

// The shader's clamped copy if it is one of the blocks' (null: not, or it can't be made). Read once per shader.
IDirect3DPixelShader9* clampedShaderFor(IDirect3DDevice9* device, IDirect3DPixelShader9* game) {
    ClampedShader& c = g_clampedShaders[game];
    if (c.tried) return c.shader;
    c.tried = true;
    static int s_lines = 0;
    UINT size = 0;
    HRESULT hr = game->GetFunction(nullptr, &size);
    std::vector<DWORD> code(size >= 8 ? size / 4 : 0);
    if (SUCCEEDED(hr) && size >= 8) hr = game->GetFunction(code.data(), &size);
    if (FAILED(hr) || code.empty()) {
        g_clampFailed++;
        if (s_lines++ < 8)
            TMVS_LOG("road: the highlight clamp can't read shader %p (GetFunction 0x%08lx)", static_cast<void*>(game), static_cast<unsigned long>(hr));
        return nullptr;
    }
    c.block = shaderpatch::containsText(code, "ReflectSoft");
    if (!c.block) return nullptr;
    const DWORD version = code[0];
    // Not _sat on the write to oC0 itself: the runtime refused those copies (D3DERR_INVALIDCALL, my log 2026-12-08
    // 21:39). The writes go to a free temp, saturated and moved to oC0 at the end (src/shaderpatch.h).
    if (!shaderpatch::saturateColourOutput(code)) {
        g_clampFailed++;
        if (s_lines++ < 8)
            TMVS_LOG("road: the highlight clamp can't take block shader %p (version 0x%08lx, %u bytes): no write to the colour output or no free temp register",
                     static_cast<void*>(game), static_cast<unsigned long>(version), size);
        return nullptr;
    }
    hook::InternalScope internal;
    hr = device->CreatePixelShader(code.data(), &c.shader);
    if (FAILED(hr)) {
        c.shader = nullptr;
        g_clampFailed++;
    }
    if (s_lines++ < 8)
        TMVS_LOG("road: highlight clamp for block shader %p (version 0x%08lx, %u bytes): %s (0x%08lx)", static_cast<void*>(game),
                 static_cast<unsigned long>(version), size, c.shader ? "made" : "CreatePixelShader failed", static_cast<unsigned long>(hr));
    return c.shader;
}

void logClampCounts() {
    static int s_map = -1;
    if (s_map == engine::mapLoads() || g_clampCounts.draws < 5000) return;
    s_map = engine::mapLoads();
    const ClampCounts& n = g_clampCounts;
    unsigned blockShaders = 0;
    for (const auto& entry : g_clampedShaders) blockShaders += entry.second.block ? 1 : 0;
    TMVS_LOG("road: highlight clamp, main camera draws %u: clamped %u; not: no float target %u, another mod's %u, no pixel shader %u, "
             "not a block shader %u, additive %u, shader not clampable %u (%u shaders seen, %u of the blocks')",
             n.draws, n.clamped, n.noHdr, n.foreign, n.noShader, n.notBlock, n.additive, n.failed,
             static_cast<unsigned>(g_clampedShaders.size()), blockShaders);
    g_clampCounts = ClampCounts();
}

void hdrClampBeforeDraw(IDirect3DDevice9* device) {
    g_clampSaved = nullptr;
    if (!engine::legacy() || !g_scene.inMainCamera) return;
    const Settings& s = Config::get().settings;
    if (!s.enabled || !s.legacyHdrClamp) return;
    ClampCounts& n = g_clampCounts;
    n.draws++;
    logClampCounts();
    if (!g_hdrGame) {
        n.noHdr++;
        return;
    }
    if (hook::foreignDrawCaller()) {
        n.foreign++;
        return;
    }
    IDirect3DPixelShader9* game = nullptr;
    device->GetPixelShader(&game);
    if (!game) { // fixed function: its output is cut by its own combiner
        n.noShader++;
        return;
    }
    IDirect3DPixelShader9* ours = clampedShaderFor(device, game);
    if (!ours) {
        const auto it = g_clampedShaders.find(game);
        if (it != g_clampedShaders.end() && it->second.block) n.failed++;
        else n.notBlock++;
        game->Release();
        return;
    }
    // Light added on top (dest ONE): what it adds is light, it stays.
    DWORD blend = FALSE, dest = D3DBLEND_ZERO;
    device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    device->GetRenderState(D3DRS_DESTBLEND, &dest);
    if (blend && dest == D3DBLEND_ONE) {
        n.additive++;
        game->Release();
        return;
    }
    hook::InternalScope internal;
    g_clampSaved = game; // the reference GetPixelShader took, given back after the draw
    device->SetPixelShader(ours);
    g_clampDraws++;
    n.clamped++;
}

void hdrClampAfterDraw(IDirect3DDevice9* device) {
    if (!g_clampSaved) return;
    hook::InternalScope internal;
    device->SetPixelShader(g_clampSaved);
    g_clampSaved->Release();
    g_clampSaved = nullptr;
}

void sheenBeforeDraw(IDirect3DDevice9* device) {
    g_sheenStage = -1;
    if (!g_scene.inMainCamera || hook::foreignDrawCaller()) return;
    const void* shader = engine::currentShader();
    if (!shader) return;
    const int normalStage = roadNormalStage(shader);
    static bool s_roadDumped = false;
    if (normalStage >= 0) dumpDrawShaders(device, shader, normalStage, L"road_shader.txt", s_roadDumped);
    if (!Config::get().settings.roadSheenFix) return;
    // Forever only: on ESWC, Sunrise and Original it only made the road darker, the kerbs most (my ESWC test
    // 2026-12-01); the bands it is for weren't seen there.
    if (engine::legacy()) return;
    // Not only the road: the platform blocks and the other Stadium blocks drawn with the same sky reflection
    // took the same glare (my TMUF capture 386, A01's platforms 2026-12-01). Every Stadium block material
    // with the FresnelSpec texture gets the damped copy; the car and the other environments keep theirs.
    if (normalStage < -1 && !stadiumBlockMaterial(shader)) return;
    const int stage = roadFresnelStage(shader);
    if (stage < 0) return;
    hook::InternalScope internal;
    IDirect3DBaseTexture9* bound = nullptr;
    device->GetTexture(stage, &bound); // AddRef'd until put back
    if (!bound) return;
    IDirect3DTexture9* damped = dampedFresnel(device, bound);
    if (!damped) {
        bound->Release();
        return;
    }
    g_sheenSaved = bound;
    device->SetTexture(stage, damped);
    g_sheenStage = stage;
    // The cube's horizon too.
    g_cubeStage = -1;
    const int cubeStage = Config::get().roadHorizonDamp ? roadTextureStage(shader, L"cubereflectsoft") : -1;
    if (cubeStage < 0) return;
    IDirect3DBaseTexture9* cubeBound = nullptr;
    device->GetTexture(cubeStage, &cubeBound);
    if (!cubeBound) return;
    IDirect3DCubeTexture9* cube = dampedCube(device, cubeBound);
    if (!cube) {
        cubeBound->Release();
        return;
    }
    g_cubeSaved = cubeBound;
    device->SetTexture(cubeStage, cube);
    g_cubeStage = cubeStage;
}

void sheenAfterDraw(IDirect3DDevice9* device) {
    if (g_sheenStage < 0) return;
    hook::InternalScope internal;
    if (g_cubeStage >= 0) {
        device->SetTexture(g_cubeStage, g_cubeSaved);
        if (g_cubeSaved) g_cubeSaved->Release();
        g_cubeSaved = nullptr;
        g_cubeStage = -1;
    }
    device->SetTexture(g_sheenStage, g_sheenSaved);
    if (g_sheenSaved) g_sheenSaved->Release();
    g_sheenSaved = nullptr;
    g_sheenStage = -1;
}


void waterAfterDraw(IDirect3DDevice9* device); // WaterClarity: the game's sheet under the water put back (below)

void onDrawDone(IDirect3DDevice9* device) {
    padDrawAlphaTestEnd(device);
    padDrawWritesDepthEnd(device);
    if (g_carFrameLine[0]) {
        carQueryEnd(0);
        const long drawn = g_carQueryRunning[0] || !g_carQuery[0] ? -1 : carQueryResult(0);
        const bool copied = !strncmp(g_copyResult, "copied", 6);
        const long copiedPixels = copied ? carQueryResult(1) : -1;
        // Not a car: only a depth-writing draw whose copy differs from what it drew (by 200 pixels and a quarter).
        const long expected = drawn > 0 ? drawn / std::max<long>(1, static_cast<long>(msaa::targets().samples)) : 0;
        const bool mismatch = copied ? std::labs(copiedPixels - expected) > 200 && std::labs(copiedPixels - expected) * 4 > expected
                                     : g_carFrameZWrite && drawn > 1600 && strncmp(g_copyResult, "not copied: writes neither", 26) != 0;
        // And every big depth-writing draw (2000 pixels and more): the shell's occluder in the MSAA depth is one of them.
        const bool big = g_carFrameZWrite && expected >= 2000;
        g_frameDrawIndex++;
        if (g_carFrameIsCar || mismatch || big) {
            g_carFrameLines++;
            TMVS_LOG("#%u %s: %s; samples drawn in the game's target %ld, pixels written by the copy %ld; game: %s; copy: %s; %s", g_frameDrawIndex,
                     g_carFrameLine, g_copyResult, drawn, copiedPixels, g_carFrameReal, g_carFrameCopy[0] ? g_carFrameCopy : "-", g_carFrameLate);
        }
        g_carFrameLine[0] = 0;
    } else if (g_idFrame && g_carCopiesThisFrame && g_carAfterLines < 24 && g_scene.inMainCamera) {
        // After a car copy: a draw of the game straight into the readable depth (not through the copy).
        IDirect3DSurface9* ds = nullptr;
        device->GetDepthStencilSurface(&ds);
        if (ds) ds->Release();
        DWORD z = 0, zwrite = 0, func = 0;
        device->GetRenderState(D3DRS_ZENABLE, &z);
        device->GetRenderState(D3DRS_ZWRITEENABLE, &zwrite);
        device->GetRenderState(D3DRS_ZFUNC, &func);
        if (ds && ds == g_msaa.depth && z && zwrite) {
            g_carAfterLines++;
            D3DVIEWPORT9 vp{};
            device->GetViewport(&vp);
            wchar_t file[512] = {};
            if (!engine::materialFile(engine::currentShader(), file, 512)) wcscpy_s(file, L"(no shader file)");
            TMVS_LOG("capture after the car: a draw writes the readable depth itself: func %lu, viewport %lu,%lu %lux%lu, %ls", func, vp.X, vp.Y,
                     vp.Width, vp.Height, file);
        }
    }
    waterCalmAfterDraw(device);
    sheenAfterDraw(device);
    waterAfterDraw(device);
    anisoAfterDraw(device);
    gameShadowAfterDraw(device);
    hdrClampAfterDraw(device);
    overlapBiasDone(device);
    ghostDrawDone(device);
    screenDrawDone(device); // RenderScale: the game's vertex state back after a draw in screen pixels
    coverageAfterDraw(device);
    msaaAlphaToCoverageOff(device);
    if (!g_hdrAddedBound) return;
    hook::InternalScope internal;
    device->SetRenderTarget(0, sceneTarget());
    device->SetViewport(&g_addedViewport);
    device->SetScissorRect(&g_addedScissor);
    g_hdrAddedBound = false;
}

// GameGBuffer: the statistics of the normals next to the capture (capture_NNN.nrm16, the same
// format as the .hdr16: world normal xyz, distance from the eye in w, 0 where no patched shader
// drew). On the writer thread, with the draw counts of the captured frame.
void normalsStats(const std::vector<uint16_t>& half, const GBufferDraws& d) {
    const size_t count = half.size() / 4;
    size_t written = 0;
    for (size_t i = 0; i < count; i++) written += halfToFloat(half[i * 4 + 3]) > 0.0f;
    TMVS_LOG("gbuffer (capture): normals on %.1f%% of the image; %u of %u opaque draws wrote them (%u with shaders that have none, %u "
             "without a pixel shader)",
             count ? 100.0 * written / count : 0.0, d.written, d.opaque, d.otherShader, d.noShader);
}

// GameLight: the light next to the capture (capture_NNN.lit16, the same format: the light the
// game's shader multiplied the surface's colour with, rgb, and the distance from the eye in w; 0
// where no shader with its light drew). tools/gbuffer.py --light reads it against the depth.
void lightStats(const std::vector<uint16_t>& half, const GBufferDraws& d) {
    const size_t count = half.size() / 4;
    size_t written = 0;
    float brightest = 0.0f;
    for (size_t i = 0; i < count; i++) {
        if (halfToFloat(half[i * 4 + 3]) <= 0.0f) continue;
        written++;
        brightest = std::max(brightest, std::max(halfToFloat(half[i * 4]), std::max(halfToFloat(half[i * 4 + 1]), halfToFloat(half[i * 4 + 2]))));
    }
    TMVS_LOG("gbuffer (capture): light on %.1f%% of the image, brightest %.2f; %u of %u opaque draws wrote it", count ? 100.0 * written / count : 0.0,
             brightest, d.light, d.opaque);
}

// One F12 capture: what the game's thread read back, owned by the writer thread from then on
// (capwriter; D3D9 and the game's memory stay on the game's thread).
struct CaptureJob {
    struct Half {
        UINT width = 0, height = 0;
        std::vector<uint16_t> pixels; // RGBA half floats, rows top-down (empty: not captured)
    };
    std::wstring base; // dataDir\capture_NNN, the extensions are added
    int keepCaptures = 20; // Config::keepCaptures when F12 was pressed
    int number = -1;       // NNN: always kept by KeepCaptures, whatever its files' time
    FrameCapture frame;
    Half hdr, added, normals, light;
    // WaterClarity's floor under the water (capture_NNN.flc16, .flz: the image in the game's float format
    // and the raw depth, both from just before its water; empty: not copied in that frame).
    Half floorColour;
    std::vector<float> floorDepth;
    GBufferDraws draws;
    // The material ids (capture_NNN.mat): the header and the materials (their names read from the
    // game here), then the ids.
    std::vector<uint8_t> materialTable, ids;
    int materials = 0, lights = 0;
    // The caster maps the shaders read this frame (capture_NNN.cst, the previewer's --casters cst): near and
    // whole-track, each with its placement (casters::MapInfo) and its depth as 16-bit 0..1 (empty: none).
    struct CasterMap {
        float rows[12] = {}, texel[2] = {}, bias = 0.0f;
        uint32_t size = 0;
        std::vector<uint16_t> depth;
    } casterMaps[2];
    double readMs = 0.0; // on the game's thread
};

// One float target of the capture; logs as before when it can't be read.
void readHalf(IDirect3DDevice9* device, const gfx::Target& target, CaptureJob::Half& out, const char* failed) {
    if (!g_pipeline.readHalfColor(device, target.surface, out.pixels)) {
        TMVS_LOG("%s", failed);
        out.pixels.clear();
        return;
    }
    out.width = target.width;
    out.height = target.height;
}

// The material ids: "TMM1", width, height, count, then per id (1..count) class (engine::Material),
// flags (1 depth writes, 2 one-one blending, 4 its textures were read: neon by material), draws, the length and UTF-8 bytes of its shader
// file (and " | " its textures' files, "; " between them, when they can be read); then one id
// byte per pixel, rows top-down (0: none).
void readMaterialCapture(IDirect3DDevice9* device, CaptureJob& job) {
    if (!g_pipeline.readMaterialIds(device, job.ids) || job.ids.size() != static_cast<size_t>(g_frameWidth) * g_frameHeight) {
        TMVS_LOG("capture: material ids not read");
        job.ids.clear();
        return;
    }
    std::vector<uint8_t>& out = job.materialTable;
    const auto append = [&out](const void* data, size_t bytes) {
        const uint8_t* p = static_cast<const uint8_t*>(data);
        out.insert(out.end(), p, p + bytes);
    };
    const uint32_t header[4] = {0x314D4D54u, g_frameWidth, g_frameHeight, static_cast<uint32_t>(g_idMaterials.size())}; // "TMM1"
    append(header, sizeof(header));
    for (const IdMaterial& m : g_idMaterials) {
        wchar_t file[2048] = {};
        char utf8[4096] = {};
        if (!engine::materialFile(m.shader, file, 512)) swprintf(file, 512, m.shader ? L"(unnamed %p)" : L"(none)", m.shader);
        // Which material is which (the neon strips' textures, the paint's): the shader file is
        // shared by most of them.
        const size_t named = wcslen(file);
        const bool textures = named + 3 < 2048 && engine::materialTextures(m.shader, file + named + 3, 2048 - named - 3);
        if (textures) wmemcpy(file + named, L" | ", 3);
        const int bytes = WideCharToMultiByte(CP_UTF8, 0, file, -1, utf8, sizeof(utf8), nullptr, nullptr);
        const uint8_t kind[2] = {static_cast<uint8_t>(engine::materialClass(m.shader)),
                                 static_cast<uint8_t>((m.depthWrite ? 1 : 0) | (m.additive ? 2 : 0) | (textures ? 4 : 0) |
                                                      (engine::selfLitDecal(m.shader) ? 8 : 0))}; // 8: a booster pad, tagged
        const uint32_t draws = static_cast<uint32_t>(m.draws);
        const uint16_t length = static_cast<uint16_t>(bytes > 0 ? bytes - 1 : 0);
        append(kind, sizeof(kind));
        append(&draws, sizeof(draws));
        append(&length, sizeof(length));
        append(utf8, length);
        if (kind[0] == static_cast<uint8_t>(engine::Material::Light)) job.lights++;
    }
    job.materials = static_cast<int>(g_idMaterials.size());
}

// The writer thread's half: the statistics for the log and the files, each under a temporary
// name until it is complete.
void writeCaptureFiles(CaptureJob& job) {
    LARGE_INTEGER start, end;
    QueryPerformanceCounter(&start);
    static bool s_cleaned = false;
    if (!s_cleaned) {
        s_cleaned = true;
        const int removed = capwriter::removeUnfinished(log::dataDir(), L"capture_*.part") + capwriter::removeUnfinished(log::dataDir(), L"screen_*.part");
        if (removed) TMVS_LOG("capture: removed %d unfinished capture files of an earlier session (the game closed while writing)", removed);
    }
    const size_t slash = job.base.find_last_of(L"\\");
    const std::wstring name = job.base.substr(slash + 1);
    double megabytes = 0.0;
    const auto count = [&megabytes](size_t bytes) { megabytes += static_cast<double>(bytes) / (1024.0 * 1024.0); };
    TMVS_LOG("capture: writing %ls.tmcap", name.c_str());
    const bool written = capwriter::writeVia(job.base + L".tmcap", [&job](const std::wstring& path) { return job.frame.save(path); });
    count(job.frame.color.size() * 4 + job.frame.depth.size() * 4);
    TMVS_LOG("capture: %s %ls.tmcap", written ? "wrote" : "could not write", name.c_str());
    const auto writeHalf = [&](const CaptureJob::Half& half, const wchar_t* extension) {
        capwriter::writeVia(job.base + extension, [&half](const std::wstring& path) { return writeHalfFile(path, half.width, half.height, half.pixels); });
        count(half.pixels.size() * 2);
    };
    // GameHdr: the image before the game's target cut it, next to it (capture_NNN.hdr16).
    if (!job.hdr.pixels.empty()) {
        hdrStats(job.hdr.pixels, "capture");
        writeHalf(job.hdr, L".hdr16");
    }
    // ... and the light the game added on top (capture_NNN.add16).
    if (!job.added.pixels.empty()) {
        addedStats(job.added.pixels);
        writeHalf(job.added, L".add16");
    }
    // GameGBuffer: the game's normals (capture_NNN.nrm16).
    if (!job.normals.pixels.empty()) {
        normalsStats(job.normals.pixels, job.draws);
        writeHalf(job.normals, L".nrm16");
    }
    // GameLight: the light the game's shaders lit each surface with (capture_NNN.lit16).
    if (!job.light.pixels.empty()) {
        lightStats(job.light.pixels, job.draws);
        writeHalf(job.light, L".lit16");
    }
    // WaterClarity's floor under the water (capture_NNN.flc16 and .flz: "TMZ1", width, height, raw depth).
    if (!job.floorColour.pixels.empty() && job.floorDepth.size() == static_cast<size_t>(job.floorColour.width) * job.floorColour.height) {
        writeHalf(job.floorColour, L".flc16");
        capwriter::writeVia(job.base + L".flz", [&job](const std::wstring& path) {
            FILE* f = _wfopen(path.c_str(), L"wb");
            if (!f) return false;
            const uint32_t header[3] = {0x315A4D54u, job.floorColour.width, job.floorColour.height};
            bool ok = fwrite(header, sizeof(header), 1, f) == 1 && fwrite(job.floorDepth.data(), sizeof(float), job.floorDepth.size(), f) == job.floorDepth.size();
            ok = fclose(f) == 0 && ok;
            return ok;
        });
        count(job.floorDepth.size() * 4);
    }
    // The caster maps (capture_NNN.cst): "TMS1", 2, then per map its size (0: none), rows (3 x 4 floats),
    // texel (2), bias, and size x size 16-bit depths (0..65535 for 0..1), rows top-down.
    if (!job.casterMaps[0].depth.empty() || !job.casterMaps[1].depth.empty()) {
        capwriter::writeVia(job.base + L".cst", [&job](const std::wstring& path) {
            FILE* f = _wfopen(path.c_str(), L"wb");
            if (!f) return false;
            const uint32_t header[2] = {0x31534D54u, 2};
            bool ok = fwrite(header, sizeof(header), 1, f) == 1;
            for (const CaptureJob::CasterMap& m : job.casterMaps) {
                const uint32_t size = m.depth.empty() ? 0u : m.size;
                ok = ok && fwrite(&size, 4, 1, f) == 1 && fwrite(m.rows, 4, 12, f) == 12 && fwrite(m.texel, 4, 2, f) == 2 && fwrite(&m.bias, 4, 1, f) == 1;
                if (size) ok = ok && fwrite(m.depth.data(), 2, m.depth.size(), f) == m.depth.size();
            }
            return fclose(f) == 0 && ok;
        });
        count((job.casterMaps[0].depth.size() + job.casterMaps[1].depth.size()) * 2);
    }
    // Which material drew each pixel (capture_NNN.mat).
    if (!job.ids.empty()) {
        const bool idsWritten = capwriter::writeVia(job.base + L".mat", [&job](const std::wstring& path) {
            FILE* f = _wfopen(path.c_str(), L"wb");
            if (!f) return false;
            fwrite(job.materialTable.data(), 1, job.materialTable.size(), f);
            fwrite(job.ids.data(), 1, job.ids.size(), f);
            fclose(f);
            return true;
        });
        count(job.materialTable.size() + job.ids.size());
        if (idsWritten) TMVS_LOG("capture: material ids of %d materials (%d lights)", job.materials, job.lights);
    }
    QueryPerformanceCounter(&end);
    TMVS_LOG("capture: %ls done, %.0f MB written in %.0f ms on the writer thread (the game's thread spent %.0f ms reading it back)", name.c_str(),
             megabytes, static_cast<double>(end.QuadPart - start.QuadPart) * 1000.0 / static_cast<double>(g_frequency.QuadPart), job.readMs);
    // KeepCaptures: the raw files of older captures go (this one counts as the newest); screenshots stay.
    int files = 0;
    unsigned long long bytes = 0;
    const int pruned = capwriter::pruneCaptures(log::dataDir(), job.keepCaptures, job.number, &files, &bytes);
    if (pruned) {
        TMVS_LOG("capture: removed the raw files of %d older captures (%d files, %.0f MB; KeepCaptures=%d keeps the newest, screenshots stay)", pruned,
                 files, static_cast<double>(bytes) / (1024.0 * 1024.0), job.keepCaptures);
    }
}

// The screenshot that goes with a capture (screen_NNN.bmp, effects and HUD) is read at the
// frame's Present; -1 = none wanted.
int g_screenshotNumber = -1;

void writeCapture(IDirect3DDevice9* device, const Pipeline::Inputs& inputs, bool materialIds) {
    LARGE_INTEGER start, end;
    QueryPerformanceCounter(&start);
    auto job = std::make_shared<CaptureJob>();
    FrameCapture& cap = job->frame;
    cap.width = inputs.width;
    cap.height = inputs.height;
    memcpy(cap.view, inputs.view, sizeof(cap.view));
    memcpy(cap.projection, inputs.projection, sizeof(cap.projection));
    memcpy(cap.sunDirection, inputs.sunDirection, sizeof(float) * 3);
    cap.sunDirection[3] = inputs.sunKnown ? 1.0f : 0.0f;
    memcpy(cap.sunColor, inputs.sunColor, sizeof(float) * 3);
    cap.sunColor[3] = inputs.sunColorKnown ? 1.0f : 0.0f;
    cap.time = inputs.time;
    // Only the copies here (the GPU's targets into memory): converting, counting and writing the
    // 100-200 MB is the writer's.
    try {
        // The caster maps first (4096 x 4096 each): the depth copy then goes back to the screen's size below.
        casters::Maps maps;
        casters::lastMaps(maps);
        const casters::MapInfo* infos[2] = {&maps.nearMap, &maps.farMap};
        for (int k = 0; k < 2; k++) {
            if (!infos[k]->texture) continue;
            std::vector<float> depth;
            if (!g_pipeline.readDepth(device, infos[k]->texture, depth)) continue;
            CaptureJob::CasterMap& m = job->casterMaps[k];
            m.size = static_cast<uint32_t>(sqrt(static_cast<double>(depth.size())) + 0.5);
            if (static_cast<size_t>(m.size) * m.size != depth.size()) continue;
            memcpy(m.rows, infos[k]->rows, sizeof(m.rows));
            memcpy(m.texel, infos[k]->texel, sizeof(m.texel));
            m.bias = infos[k]->bias;
            m.depth.resize(depth.size());
            for (size_t i = 0; i < depth.size(); i++) {
                const float d = depth[i] < 0.0f ? 0.0f : (depth[i] > 1.0f ? 1.0f : depth[i]);
                m.depth[i] = static_cast<uint16_t>(d * 65535.0f + 0.5f);
            }
        }
        if (!g_pipeline.readColor(device, g_sceneCopy.surface, cap.color) || !g_pipeline.readDepth(device, inputs.depth, cap.depth)) {
            TMVS_LOG("capture: readback failed");
            return;
        }
        // A part of the screen (the replay after a race): its cut-out float images.
        if (inputs.hdr && inputs.hdr == g_partHdr.texture)
            readHalf(device, g_partHdr, job->hdr, "hdr: readback failed");
        else if (g_hdrValid && g_hdrScene.width == inputs.width && g_hdrScene.height == inputs.height)
            readHalf(device, g_hdrScene, job->hdr, "hdr: readback failed");
        if (inputs.added && inputs.added == g_partAdded.texture)
            readHalf(device, g_partAdded, job->added, "hdr: added light not read");
        else if (g_hdrAddedValid && g_hdrAdded.width == inputs.width && g_hdrAdded.height == inputs.height)
            readHalf(device, g_hdrAdded, job->added, "hdr: added light not read");
        if (g_gbufValid && g_gbuf.width == inputs.width && g_gbuf.height == inputs.height)
            readHalf(device, g_gbuf, job->normals, "gbuffer: normals not read");
        if (g_gbufLightValid && g_gbufLight.width == inputs.width && g_gbufLight.height == inputs.height)
            readHalf(device, g_gbufLight, job->light, "gbuffer: light not read");
        if (materialIds) readMaterialCapture(device, *job);
        if (inputs.waterFloorColour && g_waterFloorColour.format == D3DFMT_A16B16G16R16F && g_waterFloorColour.width == inputs.width &&
            g_waterFloorColour.height == inputs.height) {
            readHalf(device, g_waterFloorColour, job->floorColour, "water: the floor's image not read");
            if (!job->floorColour.pixels.empty() && !g_pipeline.readDepth(device, g_waterFloorDepth.texture, job->floorDepth)) {
                job->floorColour.pixels.clear();
                job->floorDepth.clear();
            }
        }
    } catch (const std::bad_alloc&) {
        // A 32-bit game: the copies of a large capture may not fit next to it.
        TMVS_LOG("capture: not enough memory for the copies, no capture");
        return;
    }
    job->draws = g_gbufDraws;
    wchar_t name[64];
    // The next free number: captures of earlier sessions are kept. The counter is past every
    // capture of this session, also one the writer has not finished yet. A number whose screenshot
    // is still there is taken too: the raw files of old captures go (KeepCaptures), their
    // screen_NNN.bmp stays and must not be written over by a new capture of the same number.
    for (;;) {
        wchar_t screen[64];
        swprintf(name, 64, L"\\capture_%03d.tmcap", g_capturesWritten);
        swprintf(screen, 64, L"\\screen_%03d.bmp", g_capturesWritten);
        if (GetFileAttributesW((log::dataDir() + name).c_str()) == INVALID_FILE_ATTRIBUTES &&
            GetFileAttributesW((log::dataDir() + screen).c_str()) == INVALID_FILE_ATTRIBUTES) {
            break;
        }
        g_capturesWritten++;
    }
    job->keepCaptures = Config::get().keepCaptures;
    g_screenshotNumber = g_capturesWritten;
    job->number = g_capturesWritten;
    g_capturesWritten++;
    job->base = log::dataDir() + name;
    job->base.resize(job->base.size() - 6); // without ".tmcap"
    QueryPerformanceCounter(&end);
    job->readMs = static_cast<double>(end.QuadPart - start.QuadPart) * 1000.0 / static_cast<double>(g_frequency.QuadPart);
    capwriter::post([job] { writeCaptureFiles(*job); });
}

// Switching presets (or a map bringing its own look) glides over about a second instead of
// jumping: every number and colour eases toward its new value. Switches (sky, on/off) change
// at once. Angles take the short way round.
Settings g_shown;
float g_shownTime = -1.0f;

void smoothLook(Settings& s, float now) {
    const float dt = now - g_shownTime;
    if (g_shownTime < 0.0f || dt > 0.5f) {
        g_shown = s; // first frame, or after a pause (loading): no glide
        g_shownTime = now;
        return;
    }
    if (dt > 0.0f) { // several cameras in one frame share one step
        g_shownTime = now;
        const float k = 1.0f - expf(-dt / 0.3f);
        char* shown = reinterpret_cast<char*>(&g_shown);
        const char* target = reinterpret_cast<const char*>(&s);
        for (const Field& f : fields()) {
            float* a = reinterpret_cast<float*>(shown + f.offset);
            const float* b = reinterpret_cast<const float*>(target + f.offset);
            if (f.kind == Field::Float || f.kind == Field::Color) {
                const bool angle = strstr(f.key, "Azimuth") || !strcmp(f.key, "SkyRotation");
                for (int i = 0; i < (f.kind == Field::Color ? 3 : 1); i++) {
                    float d = b[i] - a[i];
                    if (angle) d = fmodf(d + 540.0f, 360.0f) - 180.0f;
                    a[i] = fabsf(d) < 1e-4f * (fabsf(b[i]) + 1.0f) ? b[i] : a[i] + d * k;
                    if (angle) a[i] = fmodf(a[i] + 360.0f, 360.0f);
                }
            } else {
                memcpy(shown + f.offset, target + f.offset, f.kind == Field::Bool ? sizeof(bool) : sizeof(int));
            }
        }
    }
    const bool enabled = s.enabled;
    const int debugView = s.debugView;
    s = g_shown;
    s.enabled = enabled;
    s.debugView = debugView;
}

// The replay menu at the end of a race: the replay shrinks into a full-width band between the
// menu's half-transparent bars (2560x1364 at 0,38 down to 2560x1080 at 0,180 within half a
// second) and the game draws nothing above and below it any more. Under the bars stays what the
// shrinking band left there, a strip of each frame: in capture 075 the image jumps exactly at
// rows 38, 56, 72, 88, ... 180 and 1402, 1384, ... 1260, the band's edges frame by frame. A
// stepped, blocky copy, each strip from another frame, scaled differently and shaded on its own
// (the pipeline's targets were new every frame: no history). ShadeMenuBars on: the shaded band,
// mirrored at its edges, fills those rows; off: black, as the game's own bars (under the
// half-transparent bars the mirror reads as the road reflecting the menu: a tester wanted it
// off). Not where the game cleared them itself this frame, not for parts that leave columns free
// (the MediaTracker editor's panels).
void fillMenuBars(IDirect3DDevice9* device, IDirect3DSurface9* target, const D3DSURFACE_DESC& desc, const RECT& area, bool mirrored) {
    // Every change of what happens to the rows goes into the log (a limited number of lines): the
    // replay menu's bars came back with leftovers in a build where the log had only said it once.
    static int s_last = -1, s_lines = 0;
    auto note = [](int what) {
        if (what == s_last || s_lines >= 40) return false;
        s_last = what;
        s_lines++;
        return true;
    };
    if (area.left != 0 || area.right != static_cast<LONG>(desc.Width)) {
        if (note(8)) TMVS_LOG("scene: the camera's part (%ld,%ld .. %ld,%ld) leaves columns free: rows outside it left alone", area.left, area.top, area.right, area.bottom);
        return;
    }
    // Only a clear of the bar rows themselves is the game's own bars. One that also covered the
    // band was the frame's first clear, the band drawn over it after: after an alt-tab the game
    // clears the whole screen black every frame, which left the bars black and unshaded (my test,
    // 2026-10-16: "the mirroring isn't there" after minimising).
    const bool clearedTop = g_clearedTop.target == target && g_clearedTop.frame == g_frame && g_clearedTop.bottom <= area.top;
    const bool clearedBottom = g_clearedBottom.target == target && g_clearedBottom.frame == g_frame && g_clearedBottom.top >= area.bottom;
    const bool top = area.top > 0 && !clearedTop;
    const bool bottom = area.bottom < static_cast<LONG>(desc.Height) && !clearedBottom;
    int state = 0; // 0 left alone (cleared by the game), 1 filled, 2 failed
    if (top || bottom) state = g_pipeline.fillBars(device, mirrored ? g_partOut.texture : nullptr, target, area, top, bottom) ? 1 : 2;
    if (!note(state * 4 + (top ? 1 : 0) + (bottom ? 2 : 0))) return;
    if (state == 1) {
        TMVS_LOG("scene: rows outside the camera's band (%ld above, %ld below; band %ldx%ld at %ld) hold earlier frames: %s",
                 top ? area.top : 0L, bottom ? static_cast<LONG>(desc.Height) - area.bottom : 0L, area.right - area.left, area.bottom - area.top, area.top,
                 mirrored ? "filled with the shaded band, mirrored" : "cleared black");
    } else if (state == 2) {
        TMVS_LOG("scene: filling the rows outside the camera's band (%ld..%ld) failed: left as the game had them", area.top, area.bottom);
    }
    // Rows the game cleared itself this frame (left alone): which clear it was.
    const ClearedRows* clears[2] = {clearedTop && area.top > 0 ? &g_clearedTop : nullptr,
                                    clearedBottom && area.bottom < static_cast<LONG>(desc.Height) ? &g_clearedBottom : nullptr};
    for (int i = 0; i < 2; i++) {
        const ClearedRows* c = clears[i];
        if (!c) continue;
        TMVS_LOG("scene: the game cleared the rows %s the camera's band (%ld..%ld) itself this frame: rows %ld..%ld, colour %08lx, %lu rects, scissor test %s: left alone",
                 i ? "below" : "above", area.top, area.bottom, c->top, c->bottom, c->color, c->rects, c->scissor ? "on" : "off");
    }
}

// One eye of the VR mod's stereo frame, shaded as its own camera (processScene runs it twice).
struct ForcedEye {
    bool active = false;
    D3DVIEWPORT9 viewport{};
    float view[16] = {};
    float projection[16] = {};
    float lensShift = 0.0f; // uv.x shift for the lens drops (see processScene)
    int index = -1;         // 0 left, 1 right
} g_eye;

void processSceneOne(IDirect3DDevice9* device);

// VR in tmvs.log: every 10 s while the VR mod gives eyes, what was shaded and with what, so a
// flicker report comes with what the mod did (frames with eyes, frames left out, the settings in
// the eyes, the eyes' projections).
struct VrStats {
    DWORD lastEyes = 0;       // GetTickCount of the last frame with eyes
    DWORD windowStart = 0;
    int eyeFrames = 0, shaded[2] = {}, monoSkipped = 0, monoShaded = 0, outsideTarget = 0;
    bool loggedProjection = false;
} g_vr;

void logVrStats(const float* left, const float* right, const float* leftView, const float* rightView) {
    const DWORD now = GetTickCount();
    if (!g_vr.windowStart) g_vr.windowStart = now;
    if (!g_vr.loggedProjection && left && right) {
        g_vr.loggedProjection = true;
        // Off-centre terms (P20, P21) and the eyes' distance: an asymmetric frustum per eye is normal.
        const float dx = leftView[12] - rightView[12], dy = leftView[13] - rightView[13], dz = leftView[14] - rightView[14];
        TMVS_LOG("vr: eye projections: left P00 %.3f P11 %.3f P20 %.3f P21 %.3f, right P00 %.3f P11 %.3f P20 %.3f P21 %.3f; eyes %.1f cm apart",
                 left[0], left[5], left[8], left[9], right[0], right[5], right[8], right[9], 100.0f * sqrtf(dx * dx + dy * dy + dz * dz));
    }
    if (now - g_vr.windowStart < 10000) return;
    const Settings& s = Config::get().settings;
    TMVS_LOG("vr: last %.0f s: %d frames with eyes (left %d, right %d shaded), frames without eyes: %d left alone, %d shaded; eyes bigger than the target: %d; "
             "history per eye %s, Comfort %d, Quality in VR %d, TAA in VR %d, drops %d at %.2f m; auto quality: %s",
             (now - g_vr.windowStart) / 1000.0f, g_vr.eyeFrames, g_vr.shaded[0], g_vr.shaded[1], g_vr.monoSkipped, g_vr.monoShaded, g_vr.outsideTarget,
             s.vrTaa ? "on" : "off", s.vrComfort ? 1 : 0, s.vrQuality, s.vrTaa ? 1 : 0, s.vrLensDrops ? 1 : 0, s.vrLensDistance,
             g_autoQuality.summary());
    const bool loggedProjection = g_vr.loggedProjection;
    const DWORD lastEyes = g_vr.lastEyes;
    g_vr = VrStats{};
    g_vr.lastEyes = lastEyes;
    g_vr.windowStart = now;
    g_vr.loggedProjection = loggedProjection;
}

// Runs the post pipeline over the main camera's image, before the HUD is drawn.
void processScene(IDirect3DDevice9* device) {
    const hook::EyeProviderFn provider = hook::eyeProvider();
    struct Eye {
        float view[16];
        float projection[16];
        int rect[4];
        bool valid;
    } eyes[2] = {};
    for (int eye = 0; eye < 2 && provider; eye++) eyes[eye].valid = provider(eye, eyes[eye].view, eyes[eye].projection, eyes[eye].rect) != 0;
    // The log: what the VR mod gave, once each way (eyes, or a frame without them).
    if (provider) {
        static bool s_loggedEyes = false, s_loggedNone = false;
        if ((eyes[0].valid || eyes[1].valid) && !s_loggedEyes) {
            s_loggedEyes = true;
            const int* r = eyes[0].valid ? eyes[0].rect : eyes[1].rect;
            TMVS_LOG("scene: VR eyes shaded: %s%s, %dx%d each at %d,%d (%s)", eyes[0].valid ? "left" : "", eyes[1].valid ? " right" : "", r[2], r[3], r[0],
                     r[1], hook::observeOnly() ? "watch only" : "effects");
        } else if (!eyes[0].valid && !eyes[1].valid && !s_loggedNone) {
            s_loggedNone = true;
            TMVS_LOG("scene: the VR mod gave no eyes this frame: shaded as one camera");
        }
    }
    // No VR mod, or no stereo frame this time (its menus, the headset not ready): the one camera as always.
    if (!eyes[0].valid && !eyes[1].valid) {
        // Between frames with eyes (the race's start in wial663's log: eyes and the 1280x960 window in
        // turn for 2 s) the targets were made again at each switch, every effect's history with them.
        // Within 3 s of the last eyes the frame without them is left as the game drew it.
        if (provider && g_vr.lastEyes && GetTickCount() - g_vr.lastEyes < 3000) {
            g_vr.monoSkipped++;
            static bool s_loggedSkip = false;
            if (!s_loggedSkip) {
                s_loggedSkip = true;
                TMVS_LOG("vr: a frame without eyes between frames with eyes: left as the game drew it (no target switch)");
            }
            return;
        }
        if (provider && g_vr.lastEyes) g_vr.monoShaded++;
        processSceneOne(device);
        return;
    }
    g_vr.lastEyes = GetTickCount();
    g_vr.eyeFrames++;
    // The VR mod draws both eyes side by side into one target: each eye is its own camera, with its
    // own part of the target and matrices, and its own history (Pipeline::selectEye).
    // Rain drops and flakes belong on a windshield or visor, a little way in front of the eyes,
    // not on each eye's lens. The drops are drawn on a plane at Drop distance (VrLensDistance) in front of both eyes: each eye sees them
    // shifted by its share of the eye separation, so they sit at that depth.
    const bool haveSeparation = eyes[0].valid && eyes[1].valid;
    const float mid = haveSeparation ? 0.5f * (eyes[0].view[12] + eyes[1].view[12]) : 0.0f;
    const float lensDistance = Config::get().settings.vrLensDistance;
    // Also in Stadium (all of TMNF): on each eye's lens the drops sat at the same place in both
    // eyes, which reads as infinitely far away, and Drop distance did nothing there (wial663's test).
    const bool plane = haveSeparation && lensDistance > 0.01f;
    const hook::ScenePhaseFn begin = hook::sceneBegin();
    const hook::ScenePhaseFn end = hook::sceneEnd();
    if (begin) begin(device);
    const int before = g_scene.processedCount;
    for (int eye = 0; eye < 2; eye++) {
        if (!eyes[eye].valid) continue;
        const int* rect = eyes[eye].rect;
        memcpy(g_eye.view, eyes[eye].view, sizeof(g_eye.view));
        memcpy(g_eye.projection, eyes[eye].projection, sizeof(g_eye.projection));
        g_eye.viewport = D3DVIEWPORT9{static_cast<DWORD>(rect[0]), static_cast<DWORD>(rect[1]), static_cast<DWORD>(rect[2]),
                                      static_cast<DWORD>(rect[3]), 0.0f, 1.0f};
        g_eye.active = true;
        g_eye.lensShift = plane ? -0.5f * g_eye.projection[0] * (eyes[eye].view[12] - mid) / lensDistance * g_dev.vrLensSign : 0.0f;
        g_eye.index = eye;
        // The first eye wasn't shaded (this target already was in this frame, or no readable depth):
        // the second one isn't either, or it would be shaded twice.
        if (eye == 1 && eyes[0].valid && g_scene.processedCount == before) break;
        const int was = g_scene.processedCount;
        processSceneOne(device);
        if (g_scene.processedCount > was) g_vr.shaded[eye]++;
    }
    g_eye.active = false;
    if (end) end(device);
    if (haveSeparation) {
        logVrStats(eyes[0].projection, eyes[1].projection, eyes[0].view, eyes[1].view);
    } else {
        logVrStats(nullptr, nullptr, nullptr, nullptr);
    }
}

void processSceneOne(IDirect3DDevice9* device) {
    Settings& settings = Config::get().settings;
    // The video export's supersampling (its dialog's "high quality" without the sub-frames of
    // its motion blur): CSceneFxSuperSample::FxRender renders the camera n x n times a frame,
    // each sample with a sub-pixel offset into the texture "FxSS Color" (CameraToTexture), and
    // adds each into "FxSS Accum1"; the average goes to the screen. Each sample is shaded (the
    // video got 1 / (n n) of the effects otherwise), the first as the frame, the rest repeat it
    // (its motion blur, focus, exposure). Only in the video's frames: the sound pass after them
    // renders without it (CHmsViewport::HighQualityDisableAll), one camera a frame.
    const bool samples = g_exporting && g_frameStepped && g_export.samplesPerFrame > 1;
    // A camera drawn into a texture has its view and projection set before it begins (see
    // engine::cameraMatrices): within it the SetTransform hook sees none, or a shadow's or a
    // projector's. During the export the samples take the engine's (all alike), and so does any
    // main camera without them.
    // Outside the export too: on a map of mine (TMUnlimiter, 6095 blocks, night) the main camera
    // set no view of its own all race long, and F7 changed nothing (the log said "the main camera
    // set no view"). Its own matrices from the engine stand in then.
    if (!g_exporting && g_scene.haveEngine && (!g_scene.haveView || !g_scene.haveProjection)) {
        static int s_loggedMap = -1;
        if (s_loggedMap != engine::mapLoads()) {
            s_loggedMap = engine::mapLoads();
            TMVS_LOG("scene: the main camera set no %s of its own: the engine's camera matrices stand in (this map)",
                     !g_scene.haveView && !g_scene.haveProjection ? "view and projection" : (!g_scene.haveView ? "view" : "projection"));
        }
        if (!g_scene.haveView) memcpy(g_scene.view, g_scene.engineView, sizeof(g_scene.view));
        if (!g_scene.haveProjection) memcpy(g_scene.projection, g_scene.engineProjection, sizeof(g_scene.projection));
        g_scene.haveView = g_scene.haveProjection = true;
    }
    if (g_exporting && g_scene.haveEngine && (samples || !g_scene.haveView || !g_scene.haveProjection)) {
        if (g_frameStepped) {
            g_exportStats.engineMatrices++;
            if (!g_scene.haveView || !g_scene.haveProjection) g_exportStats.noneSet++;
        }
        memcpy(g_scene.view, g_scene.engineView, sizeof(g_scene.view));
        memcpy(g_scene.projection, g_scene.engineProjection, sizeof(g_scene.projection));
        g_scene.haveView = g_scene.haveProjection = true;
    }
    if (!g_scene.haveView || !g_scene.haveProjection) {
        char why[192];
        sprintf_s(why, "the main camera set no %s (and the engine's camera matrices were not readable)",
                  !g_scene.haveView && !g_scene.haveProjection ? "view and no projection" : (!g_scene.haveView ? "view" : "projection"));
        setUnshadedWhy(why);
        return;
    }
    // TMVS 2.0 modules: Upscaling without Shaders (or with the effects off) shades nothing but brings
    // the scaled image up (FSR).
    const bool upscaleOnly = modules::upscaleOnly(settings.renderScale, settings.enabled);
    if (!settings.enabled && !photo::active() && !g_captureRequested && !upscaleOnly) {
        if (g_pipelineB.ready()) releaseSideB(); // photo mode ended with the shaders off
        return;
    }
    if (g_sceneStart < 0.0f && g_scene.projection[14] > -1.0f) {
        g_sceneStart = seconds();
        TMVS_LOG("scene: first gameplay camera");
    }
    // A new map: its own look (from its comments), before the mood picks a preset.
    {
        static int s_mapLoads = 0;
        if (engine::mapLoads() != s_mapLoads) {
            s_mapLoads = engine::mapLoads();
            Config::get().onMapOpen(engine::currentMapUid());
            Config::get().onMapComments(engine::mapComments());
        }
    }
    // Map mood, only in gameplay: menu backgrounds have their own light. From the map's time of
    // day when the engine told it (a map lit at midnight keeps its own mood; Rally at noon has
    // a sun warm enough for the colour test to call it sunset), else from the sun's colour.
    if (g_scene.haveLight && g_scene.projection[14] > -1.0f) {
        const float dayTime = engine::mapDayTime();
        Config::get().onMoodDetected(dayTime >= 0.0f ? moodOfDayTime(dayTime) : classifyMood(g_scene.lightColor));
        // The game's light changing its kind during a map (the moon of a real night turning into
        // a sun: reported in end-of-race replays), for the log.
        static int s_lightMood = -1, s_lightMap = -1, s_lightLines = 0;
        const int mood = static_cast<int>(classifyMood(g_scene.lightColor));
        if (engine::mapLoads() != s_lightMap) {
            s_lightMap = engine::mapLoads();
            s_lightMood = mood;
        } else if (mood != s_lightMood && s_lightLines < 20) {
            s_lightLines++;
            TMVS_LOG("engine: the game's light changed from mood %d to %d (colour %.2f %.2f %.2f, direction %.2f %.2f %.2f, cinematic %d, real night %d)",
                     s_lightMood, mood, g_scene.lightColor[0], g_scene.lightColor[1], g_scene.lightColor[2], g_scene.lightDirection[0],
                     g_scene.lightDirection[1], g_scene.lightDirection[2], engine::cinematicActive() ? 1 : 0, engine::mapLitAtNight() ? 1 : 0);
            s_lightMood = mood;
        }
    }

    hook::InternalScope internal;
    IDirect3DSurface9* target = nullptr;
    IDirect3DSurface9* savedDepth = nullptr;
    if (FAILED(device->GetRenderTarget(0, &target)) || !target) return;
    const bool repeat = samples && g_scene.processedCount > 0;
    // The VR mod's second eye: the same target as the first, another part of it.
    const bool secondEye = g_eye.active && g_eye.viewport.X > 0 && g_scene.processedCount > 0;
    // The same target twice in a frame would be shaded twice.
    if (g_scene.processedCount > 0 && target == g_scene.processedTarget && !repeat && !secondEye) {
        target->Release();
        return;
    }
    // Only the first camera of a single-camera frame continues the temporal history (and the
    // first of the export's samples: every frame has them).
    // VR eyes: with TAA in VR each continues its own history (Pipeline::selectEye: TAA, bounce
    // light, neon, the previous camera). Without it the eyes are shaded without history, as in
    // wial663's first hand-over, which didn't flicker: with a history per eye lamps and the Rain
    // sky flickered in the headset (his test of my builds). Either way the over-time state (clock,
    // exposure, fog colour, height map, rain, splash) steps with the left eye only and the right
    // eye shows the same values (Inputs::stepWorld), so both eyes see one picture.
    const bool eyesWithHistory = g_eye.active && Config::get().settings.vrTaa;
    const bool temporal = g_eye.active ? eyesWithHistory : (g_scene.processedCount == 0 && (g_scene.lastFrameCount <= 1 || samples));
    // Photo mode, pictures and captures: the one camera of a plain frame, never a VR eye.
    const bool firstCamera = temporal && !g_eye.active;
    if (g_scene.processedCount == 1 && !g_scene.loggedMultiCamera && !repeat && !g_eye.active) {
        g_scene.loggedMultiCamera = true;
        TMVS_LOG("scene: several main cameras in one frame (camera blend) - shading each, temporal effects paused");
    }
    g_scene.processedCount++;
    g_scene.processedTarget = target;
    device->GetDepthStencilSurface(&savedDepth);
    IDirect3DTexture9* sceneDepth = depth::textureFor(savedDepth);
    if (!sceneDepth) {
        D3DSURFACE_DESC dsDesc{};
        if (savedDepth) savedDepth->GetDesc(&dsDesc);
        char why[192];
        sprintf_s(why, "the main camera's depth buffer is not readable (%ux%u format %u%s)", dsDesc.Width, dsDesc.Height,
                  static_cast<unsigned>(dsDesc.Format), savedDepth ? "" : ", none bound");
        setUnshadedWhy(why);
        target->Release();
        if (savedDepth) savedDepth->Release();
        return;
    }

    D3DSURFACE_DESC desc{};
    target->GetDesc(&desc);
    // The MediaTracker editor draws its 3D view into part of the screen, its panels around it
    // (drawn later, half transparent). Only that part is shaded: shading the whole screen
    // turned the panels' background into sky, and the effects missed the view (the camera's
    // projection belongs to its part of the screen).
    D3DVIEWPORT9 viewport{};
    if (g_eye.active) viewport = g_eye.viewport; // the VR mod's eye
    else device->GetViewport(&viewport);
    // An eye that doesn't fit the target: the VR mod gave eyes, but this camera draws into the
    // 1280x960 window (wial663's log, the race's start: every other frame, all effects made again at
    // each switch between the sizes). Left as the game drew it.
    if (g_eye.active && (viewport.X + viewport.Width > desc.Width || viewport.Y + viewport.Height > desc.Height)) {
        g_vr.outsideTarget++;
        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            TMVS_LOG("vr: an eye (%lux%lu) bigger than the camera's target (%ux%u): that camera is left as the game drew it",
                     viewport.Width, viewport.Height, desc.Width, desc.Height);
        }
        target->Release();
        if (savedDepth) savedDepth->Release();
        return;
    }
    // Real panels only: replay cameras sometimes leave a few rows out (2560x1433 at 0,3).
    const bool part = viewport.Width >= 320 && viewport.Height >= 200 && viewport.X + viewport.Width <= desc.Width &&
                      viewport.Y + viewport.Height <= desc.Height &&
                      (viewport.Width < desc.Width * 0.95f || viewport.Height < desc.Height * 0.95f);
    const RECT area = {static_cast<LONG>(viewport.X), static_cast<LONG>(viewport.Y), static_cast<LONG>(viewport.X + viewport.Width),
                       static_cast<LONG>(viewport.Y + viewport.Height)};
    // RenderScale: the camera was drawn scaled, its image is in g_hdrScene and not yet in the game's
    // target: the effects run at that size and FSR brings the result up to the target. Anything else
    // gets the scaled image stretched into the target first and is shaded as before.
    const bool scaledPath = g_rs.pending && !part && g_hdrValid;
    if (g_rs.pending && !scaledPath) fillFromScaled(device, target);
    if (part && settings.renderScale < 0.99f) g_rs.partUntil = GetTickCount() + 3000; // see endScaledCamera
    const UINT width = scaledPath ? g_rs.width : (part ? viewport.Width : desc.Width);
    const UINT height = scaledPath ? g_rs.height : (part ? viewport.Height : desc.Height);
    {
        // Each time it starts (a limited number of lines): the replay menu after every race.
        static bool s_wasPart = false;
        static int s_partLines = 0;
        if (part && !s_wasPart && s_partLines < 20) {
            s_partLines++;
            TMVS_LOG("scene: the camera draws into part of the screen (%ux%u at %u,%u): shading that part", width, height, viewport.X, viewport.Y);
        }
        s_wasPart = part;
    }
    if (firstCamera) photo::setView(part, area, desc.Width, desc.Height);
    if (!g_pipeline.ready() && (g_pipelineFailed || !g_pipeline.init(device, g_dev.shaderDir))) {
        g_pipelineFailed = true;
        setUnshadedWhy("the shaders failed to start (F9 retries)");
        target->Release();
        if (savedDepth) savedDepth->Release();
        return;
    }
    // The supersampling's sample texture can be a float one: StretchRect doesn't convert float
    // into 8 bits, the copy takes its format then (export only).
    const bool floatTarget = desc.Format == D3DFMT_A16B16G16R16F || desc.Format == D3DFMT_A32B32G32R32F;
    const D3DFORMAT copyFormat = g_exporting && floatTarget && !part ? desc.Format : D3DFMT_A8R8G8B8;
    if (g_exporting && g_frameStepped) {
        if (copyFormat != D3DFMT_A8R8G8B8) g_exportStats.floatCopies++;
        g_exportStats.targetFormat = desc.Format;
        g_exportStats.targetWidth = desc.Width;
        g_exportStats.targetHeight = desc.Height;
    }
    if (!g_sceneCopy.create(device, width, height, copyFormat) || (part && !g_partOut.create(device, width, height, D3DFMT_A8R8G8B8))) {
        setUnshadedWhy("the copy of the image could not be created (video memory?)");
        target->Release();
        if (savedDepth) savedDepth->Release();
        return;
    }

    g_pipeline.beginStateSave(device);
    // The 8-bit copy of the scene (RenderScale: GameHdr's resolve at the scaled size, from the float
    // target; the game's target doesn't have the image).
    const RECT scaledArea = {0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
    if (scaledPath) g_pipeline.resolveScene(device, g_hdrScene.texture, g_sceneCopy.surface, scaledArea);
    else device->StretchRect(target, part ? &area : nullptr, g_sceneCopy.surface, nullptr, D3DTEXF_NONE);
    device->SetDepthStencilSurface(nullptr);
    // RenderScale: the depth of the scaled camera is the depth buffer's top left corner; the stencil
    // (the materials) stays the game's buffer, read there by targets of the scaled size.
    IDirect3DTexture9* const stencil = sceneDepth;
    if (part || scaledPath) {
        if (!g_pipeline.copyDepthArea(device, sceneDepth, part ? area : scaledArea, g_partDepth)) {
            setUnshadedWhy("the depth of the camera's part of the screen could not be copied");
            device->SetRenderTarget(0, target);
            device->SetDepthStencilSurface(savedDepth);
            g_pipeline.endStateSave(device);
            target->Release();
            if (savedDepth) savedDepth->Release();
            return;
        }
        sceneDepth = g_partDepth.texture;
    }
    // Where the pipeline writes: the screen, or the part's own image (copied into place below).
    IDirect3DSurface9* shaded = part ? g_partOut.surface : target;

    Pipeline::Inputs inputs;
    inputs.color = g_sceneCopy.texture;
    // WaterClarity: the floor under the water, when it was copied in this camera (the whole target).
    if (g_waterFloorValid && !part && !scaledPath) {
        inputs.waterFloorDepth = g_waterFloorDepth.texture;
        inputs.waterFloorColour = g_waterFloorColour.texture;
    }
    if (g_hdrValid && !part && g_hdrScene.width == width && g_hdrScene.height == height) {
        inputs.hdr = g_hdrScene.texture;
        if (g_hdrAddedValid) inputs.added = g_hdrAdded.texture;
        if (g_gbufValid && g_gbuf.width == width && g_gbuf.height == height) inputs.gbuffer = g_gbuf.texture;
        if (g_gbufLightValid && g_gbufLight.width == width && g_gbufLight.height == height) inputs.gameLight = g_gbufLight.texture;
    } else if (g_hdrValid && part && g_hdrScene.width == desc.Width && g_hdrScene.height == desc.Height) {
        // A part of the screen (the replay after a race, the MediaTracker editor): the float scene
        // has the whole target's size with the camera's image at its place; that part of it, as
        // with the depth. (Not the game's normals and light: experimental, off by default.)
        const bool hdrCut = g_pipeline.copyColorArea(device, g_hdrScene.texture, area, g_partHdr);
        const bool addedCut = hdrCut && g_hdrAddedValid && g_pipeline.copyColorArea(device, g_hdrAdded.texture, area, g_partAdded);
        if (hdrCut) inputs.hdr = g_partHdr.texture;
        if (addedCut) inputs.added = g_partAdded.texture;
        // Each change (a limited number of lines): my log tells which way the replay went.
        static int s_partHdrLines = 0;
        static bool s_partHdrWas = false;
        if (hdrCut != s_partHdrWas && s_partHdrLines < 10) {
            s_partHdrLines++;
            if (hdrCut) TMVS_LOG("scene: the part of the screen is shaded from the game's float image (%ux%u, its added light %s)", width, height,
                                 addedCut ? "too" : "not");
            else TMVS_LOG("scene: the part of the screen: the float image could not be cut out, shading the 8-bit image");
        }
        s_partHdrWas = hdrCut;
    } else if (part) {
        static bool s_logged = false;
        if (!s_logged && settings.gameHdr) {
            s_logged = true;
            TMVS_LOG("scene: the part of the screen is shaded from the 8-bit image (float image valid %d, %ux%u for a %ux%u target)",
                     g_hdrValid ? 1 : 0, g_hdrScene.width, g_hdrScene.height, desc.Width, desc.Height);
        }
    }
    inputs.depth = sceneDepth;
    inputs.width = width;
    inputs.height = height;
    if (scaledPath) {
        inputs.stencil = stencil;
        inputs.outputWidth = desc.Width;
        inputs.outputHeight = desc.Height;
    }
    inputs.lensEyeShift = g_eye.active ? g_eye.lensShift : 0.0f;
    memcpy(inputs.view, g_eye.active ? g_eye.view : g_scene.view, sizeof(inputs.view));
    memcpy(inputs.projection, g_eye.active ? g_eye.projection : g_scene.projection, sizeof(inputs.projection));
    inputs.sunKnown = sunDirection(settings, inputs.sunDirection);
    inputs.sunColorKnown = g_scene.haveLight;
    inputs.moonReplaced = engine::moonReplaced();
    memcpy(inputs.sunColor, g_scene.lightColor, sizeof(inputs.sunColor));
    inputs.time = effectTime();
    // Both eyes of a frame at the left eye's time (rain, lightning, clouds in step).
    static float s_eyeTime = 0.0f;
    if (g_eye.active) {
        if (g_eye.index == 0) s_eyeTime = inputs.time;
        else inputs.time = s_eyeTime;
    }
    inputs.temporal = temporal;
    inputs.stepWorld = g_eye.active ? (g_eye.index == 0 ? 1 : 0) : -1;
    inputs.vrEye = g_eye.active;
    inputs.video = g_exporting;
    if (g_dev.waterSplashTest > 0) {
        const float cycle = fmodf(inputs.time, 8.0f);
        const float test[4] = {cycle, 24.0f, 40.0f, static_cast<float>(g_dev.waterSplashTest)};
        memcpy(inputs.splashTest, test, sizeof(test));
    }
    inputs.repeat = repeat;
    {
        float lo = 0.0f, hi = 0.0f;
        if (engine::waterHeights(lo, hi)) {
            // -1e30 = none (TMUF Island reports no sea: 0, the pipeline measures it from the
            // sea's material). Stadium: 2, its water blocks (only their height is known).
            const bool known = lo > -1e29f || hi > -1e29f;
            inputs.water[0] = lo;
            inputs.water[1] = hi;
            inputs.water[2] = !known ? 0.0f : (engine::stadium() ? 2.0f : 1.0f);
        }
    }
    // The export counts as cinematic for as long as it runs (the hooks' 500 ms ran out within
    // one of its frames: a 4K frame with supersampling lost its blur halfway through).
    const bool cinematic = engine::cinematicActive() || g_exporting;
    inputs.driving = !cinematic;
    inputs.carKnown = engine::carLocation(inputs.carPosition, inputs.carUp);
    {
        // The spray's car: its axes and tyres. Once per export the log says how often they were known.
        engine::CarPose pose;
        inputs.carPoseKnown = engine::carPose(pose);
        if (inputs.carPoseKnown) {
            memcpy(inputs.carPosePosition, pose.position, sizeof(inputs.carPosePosition));
            memcpy(inputs.carForward, pose.forward, sizeof(inputs.carForward));
            memcpy(inputs.carRight, pose.right, sizeof(inputs.carRight));
            memcpy(inputs.carPoseUp, pose.up, sizeof(inputs.carPoseUp));
            const float wheels[4] = {pose.frontAxle, pose.rearAxle, pose.halfTrack, pose.contactHeight};
            memcpy(inputs.carWheels, wheels, sizeof(inputs.carWheels));
        }
        static bool s_exporting = false, s_measured = false;
        static unsigned s_frames = 0, s_known = 0, s_onScreen = 0;
        static double s_screen[3] = {};
        if (g_exporting) {
            if (!s_exporting) {
                s_frames = s_known = s_onScreen = 0;
                memset(s_screen, 0, sizeof(s_screen));
                g_pipeline.takeSprayStats();
            }
            s_frames++;
            if (inputs.carPoseKnown) {
                s_known++;
                // Where the engine's car lands on screen (row vectors: p V P): the chase camera keeps
                // the drawn car low in the middle, a few metres ahead.
                const float* p = inputs.carPosePosition;
                const float* V = inputs.view;
                const float* P = inputs.projection;
                float v[4], c[4];
                for (int j = 0; j < 4; j++) v[j] = p[0] * V[j] + p[1] * V[4 + j] + p[2] * V[8 + j] + V[12 + j];
                for (int j = 0; j < 4; j++) c[j] = v[0] * P[j] + v[1] * P[4 + j] + v[2] * P[8 + j] + v[3] * P[12 + j];
                if (c[3] > 0.1f) {
                    const float u = c[0] / c[3] * 0.5f + 0.5f, w = 0.5f - c[1] / c[3] * 0.5f;
                    if (u > -0.5f && u < 1.5f && w > -0.5f && w < 1.5f) {
                        s_onScreen++;
                        s_screen[0] += u;
                        s_screen[1] += w;
                        s_screen[2] += v[2];
                    }
                }
            }
            if (inputs.carPoseKnown && pose.wheelsMeasured) s_measured = true;
        } else if (s_exporting) {
            TMVS_LOG("video export: the spray had the car's axes from the engine in %u of %u shaded cameras%s", s_known, s_frames,
                     s_known == 0 ? " (none: it found the car in the depth buffer, behind the screen's centre)"
                                  : (s_measured ? " (its tyres as measured standing)" : " (its tyres: the Stadium car's estimates)"));
            if (s_onScreen)
                TMVS_LOG("video export: the engine's car on screen in %u of %u cameras, on average at %.2f %.2f (0..1 across, down), %.1f m ahead",
                         s_onScreen, s_known, s_screen[0] / s_onScreen, s_screen[1] / s_onScreen, s_screen[2] / s_onScreen);
            const Pipeline::SprayStats spray = g_pipeline.takeSprayStats();
            if (spray.frames)
                TMVS_LOG("video export: spray in %u of %u frames (speed %.1f m/s on average, at most %.1f; amount at most %.2f)", spray.throwing,
                         spray.frames, spray.speedSum / spray.frames, spray.topSpeed, spray.topAmount);
            s_measured = false;
        }
        s_exporting = g_exporting;
    }
    // A clip of the map (in-game trigger) while the player drives: the trail goes on recording.
    inputs.clipInRace = !g_exporting && engine::clipInRace() && inputs.carKnown;
    {
        // Once the engine has given the car in this session, the game is one whose car the
        // engine gives: a frame without it (a map loading, the start's countdown, a pause) records
        // nothing, the depth search never comes back. With a 5 s window it did after every map
        // load (the load takes longer), recorded guesses on the car in the first seconds of the
        // map (the start camera looks at it) and joined them to the engine's first point; kept
        // as an earlier run (TrailKeepRuns) they floated as short lines through the car at the
        // start (my B13). The first time the engine gives the car, what the depth search
        // recorded before goes (those were guesses, the trail starts over).
        static DWORD s_carSeen = 0;
        if (inputs.carKnown && !s_carSeen) {
            g_pipeline.resetTrail();
            g_pipelineB.resetTrail();
        }
        if (inputs.carKnown) s_carSeen = GetTickCount() | 1;
        inputs.carFromEngine = s_carSeen != 0;
    }
    {
        // DofAutofocus Car: the engine's car; in the photo mode also the last position it gave
        // on this map (the game may stop reporting it while paused, and the car stands still).
        static float s_held[3] = {};
        static bool s_haveHeld = false;
        static int s_heldMap = -1;
        if (engine::mapLoads() != s_heldMap) {
            s_heldMap = engine::mapLoads();
            s_haveHeld = false;
        }
        if (inputs.carKnown) {
            memcpy(s_held, inputs.carPosition, sizeof(s_held));
            s_haveHeld = true;
        }
        inputs.focusCarKnown = inputs.carKnown || (s_haveHeld && photo::active());
        memcpy(inputs.focusCar, inputs.carKnown ? inputs.carPosition : s_held, sizeof(inputs.focusCar));
    }
    {
        // The log says which way the trail finds the car while it records (from the engine, the
        // engine's car lost, in the depth buffer), each change up to 30 times.
        static int s_carSource = -1, s_logged = 0;
        const int source = inputs.carKnown ? 1 : (inputs.carFromEngine ? 2 : 0);
        if ((inputs.driving || inputs.clipInRace) && source != s_carSource && s_logged < 30) {
            s_carSource = source;
            s_logged++;
            static const char* const kSource[] = {"in the depth buffer", "from the engine", "nowhere: the engine lost it (a gap in the line)"};
            TMVS_LOG("pipeline: neon trail follows the car %s", kSource[source]);
        }
        static int s_clip = 0, s_clipLogged = 0;
        if ((inputs.clipInRace ? 1 : 0) != s_clip && s_clipLogged < 30) {
            s_clip = inputs.clipInRace ? 1 : 0;
            s_clipLogged++;
            TMVS_LOG("pipeline: neon trail: %s", s_clip ? "a clip of the map plays while you drive: the trail records on"
                                                          : "the clip of the map is over");
        }
    }
    {
        // Neon trail: a new map starts it over, a restart starts a new run (the earlier ones stay
        // as TrailKeepRuns says), a respawn starts a new line.
        static int s_resets = -1, s_respawns = -1;
        const int resets = engine::raceResets(), respawns = engine::respawns();
        static int s_maps = -1;
        if (engine::mapLoads() != s_maps) {
            s_maps = engine::mapLoads();
            g_pipeline.resetSeaLevel();
            g_pipelineB.resetSeaLevel(); // the compare split's preset side (its history is its own)
            g_pipeline.resetTrail();
            g_pipelineB.resetTrail();
        }
        if (resets != s_resets) {
            if (s_resets >= 0) TMVS_LOG("engine: race reset (trail: new run)");
            s_resets = resets;
            g_pipeline.newTrailRun();
            g_pipeline.resetHeights();
            g_pipeline.resetCeilings();
            g_pipelineB.newTrailRun();
            g_pipelineB.resetHeights();
            g_pipelineB.resetCeilings();
        }
        if (respawns != s_respawns) {
            if (s_respawns >= 0) TMVS_LOG("engine: respawn");
            s_respawns = respawns;
            g_pipeline.breakTrail();
            g_pipeline.resetHeights();
            g_pipelineB.breakTrail();
            g_pipelineB.resetHeights();
        }
    }
    // VR eyes: the VR mod's projections carry no jitter (updateJitter is off with it).
    inputs.jitter[0] = g_eye.active ? 0.0f : g_jitterUV[0];
    inputs.jitter[1] = g_eye.active ? 0.0f : g_jitterUV[1];
    inputs.photo = photo::active();
    photo::focusPoint(inputs.focusPoint);
    inputs.freeze = photo::tiling();
    inputs.lut = updateLut();
    inputs.materials = materialsWanted();
    // The 2006 engine's ground materials also lose the wet sheen (u_Neon.y).
    inputs.legacyMaterials = inputs.materials && engine::legacy();
    inputs.legacy = engine::legacy();
    inputs.paintedSky = !engine::stadium();
    g_casterSunSet = false;
    if (g_castersOn) inputs.casterMap = castersSideA;
    g_frameWidth = width;
    g_frameHeight = height;

    // F12: with the material masks on, the capture is the next frame whose draws carried their
    // material ids (the mask is built from them); not of a camera into part of the screen.
    const bool idFrame = g_idFrame && inputs.materials && !part && !scaledPath;
    unsigned char idClasses[256] = {};
    if (idFrame) {
        for (size_t i = 0; i < g_idMaterials.size(); i++) {
            const void* shader = g_idMaterials[i].shader;
            idClasses[i + 1] = static_cast<unsigned char>(static_cast<unsigned>(engine::materialClass(shader)) |
                                                          (engine::selfLitDecal(shader) ? Pipeline::kSelfLitIdFlag : 0u));
        }
        inputs.materialClasses = idClasses;
    }
    if (g_idFrame && !idFrame) inputs.materials = false; // ids in the stencil, but no capture of them
    g_idFrame = false;
    // The neon strips by their material (its textures) instead of by their colour.
    inputs.neonMaterials = inputs.materials && engine::neonMaterialsKnown();
    inputs.overlayDraws = inputs.materials && !idFrame ? g_overlayDraws : 0;
    logOverlayFrame();
    // RenderScale: a capture is taken at the full size (the next camera is drawn so).
    const bool capture = g_captureRequested && (idFrame || !inputs.materials || part) && !scaledPath;
    if (capture) g_captureRequested = false;
    if (capture && !settings.enabled && !inputs.photo) writeCapture(device, inputs, false);
    if (settings.enabled || inputs.photo || (upscaleOnly && scaledPath)) {
        // Auto quality renders a reduced copy; your settings stay untouched.
        Settings effective = settings;
        applyAntiAliasing(effective);
        // The menu points at a preset: show it (it glides in like a chosen one).
        if (Config::get().previewSettings(effective)) effective.debugView = settings.debugView;
        smoothLook(effective, effectTime());
        // Photo mode and the video export: full quality, whatever the frame rate.
        if (!inputs.photo && !inputs.video) g_autoQuality.apply(effective);
        // MSAA drew this camera's edges: no SMAA over them (it only softened them further).
        if (g_msaa.resolved) effective.fxaa = false;
        // The 2006 engine (ESWC, Sunrise, Original): no material known, so the water was guessed from
        // the colour: grey road turned into mirroring water (my ESWC test, 2026-11-09; its Stadium has
        // no water at all, Sunrise's and Original's water isn't known either).
        if (engine::legacy()) {
            // 2.0: with Ground materials the sea is known by its own shader (Sunrise's SeaTransPC2_2: the
            // water class), so the water effects run on it and nowhere else: its level is measured on the
            // material, as TMUF Island's (pipeline: measureSeaLevel), and until then nothing is water. The
            // game's own sea shimmered in a moire far out and mirrored no sky at a flat angle (my
            // screen 169). Without the materials: off as before.
            if (inputs.legacyMaterials) {
                inputs.water[0] = inputs.water[1] = -1e30f;
                inputs.water[2] = 0.0f;
            } else {
                effective.waterSurfaces = 0.0f;
                effective.waterClarity = 0.0f;
            }
            // Their own sky is a photo with its clouds painted in (TMO's Snow, my screen 168): the
            // volumetric clouds drew round puffs over them, half-res and cut off against the painted
            // ones. Under the game's sky they stay off there; the mod's own skies keep them.
            if (effective.skyMode == 0) effective.volumetricClouds = 0.0f;
            // The levels of the built-in presets: wider apart there (config: applyLegacyIntensity).
            const int look = Config::get().builtInLook();
            if (look >= 0) applyLegacyIntensity(effective, static_cast<Preset>(look), Config::get().intensity);
        }
        // The dry track reflection is only a sheen (LegacyGloss) on the 2006 engine's roads and on United
        // Forever's other environments (Bay, Coast, Island, Desert, Rally, Snow): at a preset's full value
        // every road and platform mirrored the sky and the start banner (Sunrise, my screen 167, Vibrant
        // 0.65), and Bay's asphalt mirrored the bridge's pillars and lamps like a polished floor (my
        // screen 198, Reflections 0.7). The presets' mirror is tuned for Stadium's track; those roads are
        // plain asphalt. Lights still show as soft streaks in them. 1 = as before.
        if (engine::legacy() || !engine::stadium()) effective.reflections *= std::clamp(effective.legacyGloss, 0.0f, 1.0f);
        if (inputs.video) {
            effective.quality = 2;
            // The game's supersampling is the anti-aliasing. TAA would run on the first of its
            // samples in a frame only (the others repeat it), and over its sub-frames it smears.
            if (g_export.samplesPerFrame > 1 || g_export.subFrames) effective.taa = false;
        }
        // Motion blur and depth of field are for watching, not for driving (the auto focus
        // would blur the track ahead of you).
        if (effective.cinematicOnlyInReplays && !cinematic && !inputs.photo) {
            effective.motionBlur = 0.0f;
            effective.depthOfField = 0.0f;
        }
        photo::adjust(effective);
        // VR eyes: what is uncomfortable in a headset goes (Comfort), each eye costs a frame of
        // effects (Quality in VR), the drops follow their own switch, TAA its own.
        if (g_eye.active) {
            if (effective.vrComfort) {
                effective.motionBlur = 0.0f;
                effective.depthOfField = 0.0f;
                effective.vignette = 0.0f;
                effective.filmGrain = 0.0f;
                effective.lensFlare = 0.0f;
                effective.chromaticAberration = 0.0f;
            }
            AutoQuality::applyVrQuality(effective, effective.vrQuality);
            if (!effective.vrLensDrops) effective.lensDrops = false;
            effective.taa = effective.vrTaa; // the menu's Anti-aliasing has no TAA; in VR its own switch decides
        }
        // The video export's own frames: this sample into the float sum, the last one finishes the
        // frame into g_own.frame (see OwnExport).
        OwnSample own = ownSample(g_scene.processedCount - 1, part || scaledPath);
        // Several samples a frame are the anti-aliasing (FXAA or SMAA over them only softened the
        // textures: my previewer test, capture_134), and the frame stays float to the planes. A
        // single sample keeps SMAA, which needs an 8-bit frame, unless 10 bits are wanted.
        videofile::OwnFormat ownFormat;
        const bool ownFormatKnown = videofile::ownFormat(ownFormat);
        const bool ownFloat = own.count > 1 || (ownFormatKnown && ownFormat.tenBit);
        if (own.accumulate == 2 && !g_own.frame.create(device, width, height, ownFloat ? D3DFMT_A16B16G16R16F : D3DFMT_A8R8G8B8)) own = OwnSample();
        if (own.accumulate) {
            inputs.accumulate = own.accumulate;
            inputs.accumulateFirst = own.first;
            inputs.floatOutput = own.accumulate == 2 && ownFloat;
            // HDR10: P010 planes only (no 16-bit targets: SDR, the frame is cut at white anyway).
            if (ownFormatKnown && ownFormat.hdrWhite > 0.0f) {
                if (g_own.tenBitOk < 0) g_own.tenBitOk = Pipeline::tenBitPlanesSupported(device) ? 1 : 0;
                if (g_own.tenBitOk == 1) inputs.hdrPeak = ownFormat.hdrPeak / ownFormat.hdrWhite;
            }
            if (own.count > 1) effective.fxaa = false;
            inputs.lensDof = g_own.lensSamples > 0;
            effective.filmGrain *= settings.videoGrain;
            // The sub-frames are the motion blur: the screen-space one would blur it twice.
            if (g_export.subFrames) effective.motionBlur = 0.0f;
            g_own.samples++;
        }
        LARGE_INTEGER renderStart, renderEnd;
        QueryPerformanceCounter(&renderStart);
        // RenderScale: switching between the scaled and the full size (photo mode, captures) keeps
        // the height map, the neon trail and the exposure.
        g_pipeline.keepWorldOnResize(settings.renderScale < 0.99f);
        g_pipeline.selectEye(device, g_eye.active && Config::get().settings.vrTaa ? g_eye.index : -1);
        bool rendered = true;
        if (own.skip) {
            g_own.skipped++;
            showOwnFrame(device, shaded, width, height);
        } else if (own.accumulate == 2) {
            rendered = g_pipeline.render(device, inputs, effective, g_own.frame.surface);
            if (rendered) finishOwnFrame(device, shaded, width, height);
        } else {
            rendered = g_pipeline.render(device, inputs, effective, shaded);
            if (rendered && scaledPath) g_rs.pending = false;
        }
        if (!rendered) setUnshadedWhy("the effects' render targets could not be created (video memory?)");
        // A sample only summed wrote nothing: the screen keeps showing the last finished frame.
        if (own.accumulate == 1) showOwnFrame(device, shaded, width, height);
        LARGE_INTEGER captureStart, captureEnd;
        QueryPerformanceCounter(&captureStart);
        if (capture) writeCapture(device, inputs, idFrame);
        QueryPerformanceCounter(&captureEnd);
        // A preset was just saved: this frame (without HUD and menu) becomes its picture, never
        // with the compare split.
        std::string picture;
        if (firstCamera && Config::get().takePictureRequest(picture)) {
            thumbnails::savePicture(device, shaded, Config::get().presetPicture(picture));
            Config::get().pictureTaken();
        }
        // Photo mode's compare split: the game's image (copied before the pipeline) on one side,
        // or a preset's look.
        IDirect3DSurface9* otherSide = renderSideB(device, inputs, settings, effective);
        photo::applySplit(device, otherSide ? otherSide : g_sceneCopy.surface, shaded);
        if (part) {
            device->StretchRect(g_partOut.surface, nullptr, target, &area, D3DTEXF_NONE);
            fillMenuBars(device, target, desc, area, settings.shadeMenuBars);
        }
        QueryPerformanceCounter(&renderEnd);
        const double toMs = 1000.0 / static_cast<double>(g_frequency.QuadPart);
        countPipelineCpu(static_cast<double>(renderEnd.QuadPart - renderStart.QuadPart) * toMs);
        logHangs(static_cast<double>(renderEnd.QuadPart - renderStart.QuadPart) * toMs,
                 static_cast<double>(captureEnd.QuadPart - captureStart.QuadPart) * toMs,
                 inputs.driving && !inputs.photo && g_scene.projection[14] > -1.0f); // not a menu background
        g_shadedThisFrame = g_shadedThisFrame || rendered;
        if (rendered) {
            g_ownSky = Pipeline::replacesGameClouds(effective);
            g_ownSkyAge = 0;
        }
        // The shaded frame before the HUD: a photo or a hi-res tile.
        if (firstCamera) photo::afterRender(device, shaded);
        g_gameplayThisFrame = g_gameplayThisFrame || g_scene.projection[14] > -1.0f; // not a menu background
    }

    device->SetRenderTarget(0, target);
    device->SetDepthStencilSurface(savedDepth);
    g_pipeline.endStateSave(device);

    target->Release();
    if (savedDepth) savedDepth->Release();
}

// The video export: its start and end in the log, its clock (effectTime), and a clean start
// (the first frame of the video doesn't fade in from the editor's view).
void updateVideoExport() {
    engine::VideoExport v;
    // The export's file and its mixed sound: also without Best export quality.
    const bool running = engine::videoExport(v);
    if (running && v.step > 0.0) {
        videofile::steppedFrame(v.step);
    } else if (!running) {
        videofile::noExport();
        // Shown after the export: never in its frames.
        if (engine::takeExportWithoutEnd()) photo::notify("This clip has no end. Turn off Keep playing, press Play once, then export again.", 12);
    }
    const bool on = Config::get().settings.videoExportBest && running;
    ExportStats& stats = g_exportStats;
    // The frame that just ended, if it was one of the video's.
    if (g_exporting && g_frameStepped) {
        stats.samplesSeen = (std::max)(stats.samplesSeen, g_scene.processedCount);
        stats.samplesLeast = stats.samplesLeast < 0 ? g_scene.processedCount : (std::min)(stats.samplesLeast, g_scene.processedCount);
        stats.rendersSeen = (std::max)(stats.rendersSeen, g_scene.mainRenders);
        stats.othersSeen = (std::max)(stats.othersSeen, g_scene.otherRenders);
    }
    // DoShoot runs from the moment its dialog opens: the dialog's numbers are its defaults
    // (512x384, 24 fps) until OK, and the game's clock only steps once it shoots. The settings
    // are logged when the stepping starts (and again if they change).
    if (on && !g_exporting) {
        stats = ExportStats();
        g_own.framesSinceWrite = g_own.subIndex = 0;
        g_own.fresh = g_own.haveFrame = false;
        g_own.tenBitOk = -1;
        g_own.lensFocus = 0.0f;
        g_own.videoFrame = 0;
        g_own.finished = g_own.delivered = g_own.repeated = g_own.dropped = g_own.skipped = g_own.samples = g_own.lensFrames = g_own.lost = 0;
        g_own.readMs = g_own.betweenMs = 0.0;
        g_own.read.release(); // nothing left from an earlier export (it flushes at its end)
        g_own.read.lockMs = 0.0;
        g_own.read.waited = 0;
        g_own.read.pendingPeak = 0;
        TMVS_LOG("video export: started (its dialog; the settings follow when it shoots)");
    }
    const bool shooting = on && v.step > 0.0;
    if (shooting && (g_videoClock < 0.0 || v.width != g_export.width || v.height != g_export.height || v.fps != g_export.fps ||
                     v.samplesPerFrame != g_export.samplesPerFrame || v.subFrames != g_export.subFrames)) {
        if (g_videoClock < 0.0) {
            // The video's first frame: a clean start (no fade-in from the editor's view).
            stats.clockStart = effectTime();
            stats.gameStart = v.gameClock;
            g_pipeline.resetHistory();
        }
        TMVS_LOG("video export: %dx%d at %.3g fps%s, %s; game step %.3f ms. Full quality, the effects on the video's clock%s", v.width,
                 v.height, v.fps, v.writesVideo ? "" : " (a run without video output)",
                 v.samplesPerFrame > 1 ? "supersampling, every sample shaded"
                 : v.subFrames         ? "supersampling over sub-frames (the game's motion blur)"
                                       : "no supersampling",
                 v.step * 1000.0, v.samplesPerFrame > 1 || v.subFrames ? ", TAA off (the game's samples are the anti-aliasing)" : "");
        if (v.samplesPerFrame > 1 || v.subFrames)
            TMVS_LOG("video export: %d x %d samples (%d each frame, %d per video frame), stereo %d", v.hqSamples, v.hqSamples,
                     v.samplesPerFrame, v.samplesPerVideoFrame, v.stereo);
    }
    if (!on && g_exporting) {
        // The frames still on their way to the encoder (normally gone when the stepping ended).
        videofile::flushOwnFrames();
        // Expected: n x n samples a frame with the supersampling inside a frame, else one (the
        // sub-frames are frames of their own). Frames before and after the video's: its dialog,
        // and DoShoot playing the clip again in real time to record the sound (with the sound mixed
        // with the frames there is no such pass, only the few frames until it closes the file).
        TMVS_LOG("video export ended: %u frames (%u before it shot, %u on the video's clock, %u after: %s), while it shot the "
                 "effects' clock advanced %.2f s, the game's %.2f s; main cameras shaded in a frame of the video %d..%d (expected %d), "
                 "rendered at most %d, other cameras of the video's size at most %d",
                 stats.frames, stats.before, stats.stepped, stats.after,
                 stats.soundMixed ? "until the file closed, no sound pass (the sound was mixed with the frames)" : "the sound pass, if the game's sound was on",
                 stats.clockEnd - stats.clockStart, stats.gameEnd - stats.gameStart,
                 (std::max)(stats.samplesLeast, 0), stats.samplesSeen, g_export.samplesPerFrame, stats.rendersSeen, stats.othersSeen);
        TMVS_LOG("video export: %u main cameras took the engine's matrices (%u had none set within them), %u copied from a float "
                 "target; the last shaded target %ux%u format %d",
                 stats.engineMatrices, stats.noneSet, stats.floatCopies, stats.targetWidth, stats.targetHeight,
                 static_cast<int>(stats.targetFormat));
        if (g_own.finished > 0) {
            // Reading back: the game's time in handing frames over (the copies start without
            // waiting; locking them a write later, the copy into the encoder's buffer). Of it the
            // wait in the locks: a copy the GPU had not done yet.
            const unsigned handed = g_own.delivered + g_own.repeated;
            TMVS_LOG("video export: the mod's own frames: %u finished from %u samples (%u sub-frames past the shutter skipped), %u handed over, "
                     "%u handed over again, %u replaced before the game wrote them; %u with lens depth of field; %s planes; %.1f ms a frame, "
                     "reading back %.1f ms a frame (%.1f of it waiting for the copy; %u frames found it unfinished, at most %d on the way)%s",
                     g_own.finished, g_own.samples, g_own.skipped, g_own.delivered, g_own.repeated, g_own.dropped, g_own.lensFrames,
                     g_own.tenBit ? "P010" : "NV12", g_own.finished > 1 ? g_own.betweenMs / (g_own.finished - 1) : 0.0,
                     handed > 0 ? g_own.readMs / handed : 0.0, handed > 0 ? g_own.read.lockMs / handed : 0.0, g_own.read.waited,
                     g_own.read.pendingPeak, g_own.lost || g_own.read.pending() > 0
                         ? (", " + std::to_string(g_own.lost + static_cast<unsigned>(g_own.read.pending())) + " lost on the way").c_str()
                         : "");
        }
        if (g_own.lensSet) engine::setLensSamples(nullptr, 0, 0.0f);
        g_own.lensSet = false;
        g_own.lensSamples = 0;
        releaseOwnExport(true); // a 4K frame and its planes: some 100 MB of video memory
    }
    g_exporting = on;
    if (on) {
        g_export = v;
        stats.frames++;
    }
    // The frames on the video's clock ended (the sound pass or the file's close follow): the
    // game wrote its last one, the mod's frames still on their way go into the encoder now.
    if (g_frameStepped && !shooting) videofile::flushOwnFrames();
    g_frameStepped = on && v.step > 0.0;
    if (on && !g_frameStepped) (stats.stepped ? stats.after : stats.before)++;
    if (on && v.step > 0.0) {
        g_videoClock = g_videoClock < 0.0 ? static_cast<double>(effectTime()) : g_videoClock + v.step;
        stats.stepped++;
        g_own.subIndex = g_own.framesSinceWrite++;
        // dev.ini TraceVideoFrame=n: a trace of one frame of the video (written at its Present).
        if (g_dev.traceVideoFrame > 0 && stats.stepped == static_cast<unsigned>(g_dev.traceVideoFrame)) {
            TMVS_LOG("video export: tracing frame %u of the video", stats.stepped);
            tracer::arm();
        }
        stats.clockEnd = g_videoClock;
        stats.gameEnd = v.gameClock;
        stats.soundMixed = videofile::soundMixed();
    } else if (g_videoClock >= 0.0) {
        g_clockOffset = static_cast<float>(g_videoClock - static_cast<double>(seconds()));
        g_videoClock = -1.0;
    }
}

// --- Engine callbacks -------------------------------------------------------

// TAA jitter: a Halton (2, 3) sequence of 8 sub-pixel offsets, one per frame. Only while
// TAA runs: without it the image would visibly shake. Runs means the frame before was shaded:
// with the effects on in the settings but the pipeline not running (after an alt-tab during a
// replay, my test 2026-11-08) the game's own image shook.

float halton(int index, int base) {
    float f = 1.0f, r = 0.0f;
    for (int i = index; i > 0; i /= base) {
        f /= static_cast<float>(base);
        r += f * static_cast<float>(i % base);
    }
    return r;
}

void updateJitter() {
    Settings effective = Config::get().settings;
    applyAntiAliasing(effective);
    if (!photo::active() && !g_exporting) g_autoQuality.apply(effective);
    // Hi-res tiles: no jitter (each tile must line up with its neighbours to the pixel). The
    // export's supersampling: no TAA, and the game shifts its samples itself.
    const bool supersampled = g_exporting && (g_export.samplesPerFrame > 1 || g_export.subFrames);
    // The compare split: its other side (the game's image, or a preset shaded a second time) has
    // no TAA of this frame to take the jitter out again and trembled (my test, 2026-10-17).
    const bool on = effective.enabled && effective.taa && effective.taaJitter && effective.debugView == 0 && g_frameWidth > 0 &&
                    !photo::tiling() && !supersampled && !photo::splitShown() && g_lastFrameShaded &&
                    !hook::eyeProvider(); // VR: the VR mod sets its own projections
    if (!on) {
        engine::setProjectionJitter(0.0f, 0.0f);
        g_jitterUV[0] = g_jitterUV[1] = 0.0f;
        return;
    }
    static int s_index = 0;
    s_index = s_index % 8 + 1;
    const float jx = (halton(s_index, 2) - 0.5f) * 2.0f / static_cast<float>(g_frameWidth);  // NDC, +-half a pixel
    const float jy = (halton(s_index, 3) - 0.5f) * 2.0f / static_cast<float>(g_frameHeight);
    engine::setProjectionJitter(jx, jy);
    g_jitterUV[0] = jx * 0.5f;
    g_jitterUV[1] = -jy * 0.5f;
}

void onFrameBegin() {
    tracer::event("## RenderFrameBegin");
    // The game draws but our CreateDevice hook never saw its device (another mod's or Windows'
    // hook in the factory's slot when it was made): taken from the game's viewport after 60 frames
    // (a mod that hands its device over, the VR mod, does so right after creating it).
    static int s_framesWithoutDevice = 0;
    if (!hook::hasGameDevice() && !hook::handedOver() && ++s_framesWithoutDevice == 60) {
        if (void* device = engine::viewportDevice())
            hook::attachMissedDevice(static_cast<IDirect3DDevice9*>(device), "the game's viewport, 60 frames after the first");
        else
            TMVS_LOG("hook: the game draws (60 frames) without a device we know of, and its viewport holds none either");
    }
    hook::diagFrame();
    photo::beginFrame();
    {
        // The game's bloom and colour filter would work on the image the mod already graded.
        const Settings& s = Config::get().settings;
        engine::skipGameFx(s.enabled && s.disableGameFx);
        // A night sky (or the black hole) has no sun: the game's halo and flare go too.
        engine::hideSunFlare(s.enabled && Pipeline::skyReplacesSun(s));
        engine::hideGameSky(s.enabled && Pipeline::skyReplacesSun(s) && !s.gameSkyClouds);
        // The 2006 engine's ground materials (ignored elsewhere): switched live from the menu.
        engine::legacyMaterials(s.enabled && s.legacyMaterials);
        engine::legacyWetDirtRoads(s.legacyWetDirtRoads);
        // Real night stays midnight: when the weather's clock moved away (logged), it jumps back
        // before this frame is drawn. Only in gameplay (the weather of a map left may be gone).
        if (g_gameplayLastFrame && s.enabled) engine::keepNight(true);
    }
    updateVideoExport();
    {
        // The game's clouds go only while the mod really draws its own sky or clouds: as the last shaded frame
        // did (auto quality may have taken the clouds out, the menu may show another preset). Where no frame is
        // shaded they come back, after 30 frames: a VR mod's frames in between must not make them blink. The video
        // export draws your settings from its first frame on.
        const Settings& s = Config::get().settings;
        if (g_ownSkyAge <= 30) g_ownSkyAge++;
        engine::hideGameClouds(s.enabled && (g_exporting ? Pipeline::replacesGameClouds(s) : g_ownSky && g_ownSkyAge <= 30));
    }
    ghostFrame();
    {
        // View distance: off for the video export (photo mode turns it off in the engine itself).
        static const float kMetres[] = {0.0f, 1500.0f, 1000.0f, 700.0f, 500.0f};
        const int step = Config::get().settings.viewDistance;
        engine::viewDistanceLimit(g_exporting || step < 1 || step > 4 ? 0.0f : kMetres[step]);
    }
    // Block detail: the game's mesh distance scale (each frame: the game sets it again with its display settings).
    engine::blockDetail(Config::get().settings.blockDetail);
    // Grass reach: the grass mips' far distances (each mip changed when it is next drawn).
    engine::grassReach(Config::get().settings.grassReach);
    updateLens();
    updateJitter();
    g_cameraIndex = 0;
    g_scene.lastFrameCount = g_scene.processedCount;
    g_scene.processedCount = 0;
    g_scene.mainRenders = 0;
    g_scene.otherRenders = 0;
}

void onCameraBegin(void* camera) {
    if (!g_device) return;
    IDirect3DSurface9* rt = nullptr;
    g_device->GetRenderTarget(0, &rt);
    g_scene.inMainCamera = isMainTarget(g_device, rt);
    g_cameraThisFrame = true;
    if (g_scene.inMainCamera) g_waterFloorValid = g_waterFloorTried = false;
    if (g_scene.inMainCamera) {
        perflog::mark(g_device, perflog::Mark::GameBegin);
        g_scene.haveView = false;
        g_scene.haveProjection = false;
        // The scene's perspective projection (as onSetTransform takes it), not an orthographic one.
        g_scene.haveEngine = engine::cameraMatrices(g_scene.engineView, g_scene.engineProjection) && g_scene.engineProjection[11] == 1.0f &&
                             g_scene.engineProjection[14] != 0.0f;
        g_scene.mainRenders++;
        engine::setMainCamera(camera);
        {
            // The step of its depth buffer (OverlapFix): 2^-16 for 16 bits, else 2^-24 (D24, INTZ becomes D24S8).
            IDirect3DSurface9* ds = nullptr;
            D3DSURFACE_DESC dsDesc{};
            if (SUCCEEDED(g_device->GetDepthStencilSurface(&ds)) && ds) ds->GetDesc(&dsDesc);
            if (ds) ds->Release();
            g_depthUlp = dsDesc.Format == D3DFMT_D16 || dsDesc.Format == D3DFMT_D15S1 ? 1.0f / 65536.0f : 1.0f / 16777216.0f;
        }
        // Material masks: nothing left from the last frame where nothing is drawn (the sky).
        if (materialsWanted()) g_device->Clear(0, nullptr, D3DCLEAR_STENCIL, 0, 1.0f, 0);
        g_overlayDraws = 0;
        g_idFrame = g_captureRequested && materialsWanted();
        if (g_idFrame) {
            g_carFrameLines = 0;
            g_carCopiesThisFrame = 0;
            g_carSeenThisFrame = false;
            g_frameDrawIndex = 0;
            g_carAfterLines = 0;
        }
        if (g_idFrame) g_idMaterials.clear();
        beginHdr(g_device, rt);
    } else if (rt) {
        // Where the game's other cameras go, for the perf log (perflog::otherCamera).
        {
            D3DSURFACE_DESC d{};
            rt->GetDesc(&d);
            IDirect3DCubeTexture9* cube = nullptr;
            perflog::CameraKind kind = perflog::CameraKind::Other;
            if (SUCCEEDED(rt->GetContainer(IID_IDirect3DCubeTexture9, reinterpret_cast<void**>(&cube))) && cube) {
                cube->Release();
                kind = perflog::CameraKind::Cube;
            } else if (d.Width == d.Height) {
                kind = perflog::CameraKind::Square;
            }
            perflog::otherCamera(g_device, true, kind);
        }
        if (g_exporting) {
            D3DSURFACE_DESC exportDesc{};
            rt->GetDesc(&exportDesc);
            if (static_cast<int>(exportDesc.Width) == g_export.width && static_cast<int>(exportDesc.Height) == g_export.height) g_scene.otherRenders++;
        }
        // A screen-sized camera that isn't shaded: say why (a player's shaders stayed off in
        // races while they worked in the editor, and the log showed nothing). Each kind once.
        static std::vector<std::array<UINT, 5>> s_logged;
        D3DSURFACE_DESC rtDesc{}, dsDesc{};
        rt->GetDesc(&rtDesc);
        IDirect3DSurface9* ds = nullptr;
        g_device->GetDepthStencilSurface(&ds);
        if (ds) ds->GetDesc(&dsDesc);
        const bool readable = depth::textureFor(ds) != nullptr;
        if (ds) ds->Release();
        const std::array<UINT, 5> kind = {rtDesc.Width, rtDesc.Height, dsDesc.Width, dsDesc.Height, static_cast<UINT>(dsDesc.Format)};
        if (rtDesc.Width >= 640 && rtDesc.Height >= 400 && !g_unshadedWhy[0]) {
            char why[192];
            sprintf_s(why, "a camera into %ux%u is not the screen (depth %ux%u format %u, %s)", rtDesc.Width, rtDesc.Height, dsDesc.Width,
                      dsDesc.Height, static_cast<unsigned>(dsDesc.Format),
                      !ds ? "no depth buffer" : (readable ? "size differs from the depth" : "depth not readable"));
            setUnshadedWhy(why);
        }
        if (rtDesc.Width >= 640 && rtDesc.Height >= 400 && s_logged.size() < 8 &&
            std::find(s_logged.begin(), s_logged.end(), kind) == s_logged.end()) {
            s_logged.push_back(kind);
            TMVS_LOG("scene: camera into %ux%u not shaded (depth %ux%u format %u, %s)", rtDesc.Width, rtDesc.Height, dsDesc.Width,
                     dsDesc.Height, static_cast<unsigned>(dsDesc.Format),
                     !ds ? "no depth buffer" : (readable ? "size differs from the depth" : "depth not readable"));
        }
    }
    if (tracer::tracing()) {
        IDirect3DSurface9* ds = nullptr;
        g_device->GetDepthStencilSurface(&ds);
        tracer::event("## RenderCameraBegin camera=%p main=%d rt=%s ds=%s", camera, g_scene.inMainCamera, tracer::describe(rt),
                      tracer::describe(ds));
        if (ds) ds->Release();
    }
    if (rt) rt->Release();
}

// WaterClarity in the game's draws: what lies under its water, and its sheet under the water.
// (1) The game draws its water after the floor and the walls of a pool: just before its first water
// draw of the main camera the depth and the image hold the floor. Both are copied then (once a frame
// with water on screen: a copy of the image and one pass for the depth), and PS_ClearWater sees the
// real floor (how much water lies in front of it, its colour) instead of guessing the depth from the
// edges.
// (2) Under the water the game draws one grey sheet over the whole screen at the near plane, with
// depth writes (my capture 322: depth 0.2 m everywhere, one draw with the fake Identity1D texture):
// the effects saw a wall right in front of the camera and nothing of the pool. With the camera below
// the water's level that draw is left out (no colour, no depth); PS_Underwater draws the water.
bool g_waterSheetOff = false;   // this draw is the sheet, its states put back in waterAfterDraw
DWORD g_waterSheetSaved[2] = {};

bool waterHooksWanted() {
    return false; // only clear water used them (WaterLook Clear and Reflective, gone in 2.0)
}

// The game's sheet under the water: a material whose only texture is the engine's fake Identity1D.
bool isUnderwaterSheet(const void* shader) {
    static std::unordered_map<const void*, bool> s_known;
    static int s_map = -1;
    if (s_map != engine::mapLoads()) {
        s_map = engine::mapLoads();
        s_known.clear();
    }
    const auto found = s_known.find(shader);
    if (found != s_known.end()) return found->second;
    wchar_t files[2048] = {};
    const bool sheet = shader && engine::materialClass(shader) == engine::Material::Other && engine::materialTextures(shader, files, 2048) &&
                       wcsstr(files, L"Identity1D") && !wcschr(files, L';');
    s_known[shader] = sheet;
    return sheet;
}

bool copyWaterFloor(IDirect3DDevice9* device) {
    IDirect3DSurface9* rt = nullptr;
    IDirect3DSurface9* ds = nullptr;
    device->GetRenderTarget(0, &rt);
    device->GetDepthStencilSurface(&ds);
    IDirect3DTexture9* readable = depth::textureFor(g_msaa.active ? g_msaa.depth : ds);
    bool ok = false;
    D3DSURFACE_DESC rtDesc{}, depthDesc{};
    if (rt) rt->GetDesc(&rtDesc);
    if (readable) readable->GetLevelDesc(0, &depthDesc);
    if (rt && readable && rtDesc.Width == depthDesc.Width && rtDesc.Height == depthDesc.Height &&
        g_waterFloorColour.create(device, rtDesc.Width, rtDesc.Height, rtDesc.Format)) {
        hook::InternalScope internal;
        g_pipeline.beginStateSave(device);
        IDirect3DSurface9* rt1 = nullptr;
        device->GetRenderTarget(1, &rt1);
        ok = SUCCEEDED(device->StretchRect(rt, nullptr, g_waterFloorColour.surface, nullptr, D3DTEXF_NONE));
        device->SetDepthStencilSurface(nullptr);
        if (rt1) device->SetRenderTarget(1, nullptr);
        const RECT all = {0, 0, static_cast<LONG>(depthDesc.Width), static_cast<LONG>(depthDesc.Height)};
        ok = ok && g_pipeline.copyDepthArea(device, readable, all, g_waterFloorDepth);
        device->SetRenderTarget(0, rt);
        if (rt1) {
            device->SetRenderTarget(1, rt1);
            rt1->Release();
        }
        device->SetDepthStencilSurface(ds);
        g_pipeline.endStateSave(device);
    }
    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        TMVS_LOG("water: the floor under the water %s (%ux%u, format %u%s)", ok ? "copied before the game's water" : "not copied", rtDesc.Width,
                 rtDesc.Height, static_cast<unsigned>(rtDesc.Format), g_msaa.active ? ", MSAA" : "");
    }
    if (rt) rt->Release();
    if (ds) ds->Release();
    return ok;
}

void waterBeforeDraw(IDirect3DDevice9* device) {
    g_waterSheetOff = false;
    if (!g_scene.inMainCamera || !g_scene.haveView || hook::foreignDrawCaller() || g_rs.sceneScaled || !waterHooksWanted()) return;
    float lo = 0.0f, hi = 0.0f;
    if (!engine::waterHeights(lo, hi) || (lo < -1e29f && hi < -1e29f)) return;
    DWORD zwrite = FALSE;
    device->GetRenderState(D3DRS_ZWRITEENABLE, &zwrite);
    if (!zwrite) return;
    if (engine::currentMaterial() == engine::Material::Water) {
        if (!g_waterFloorTried) {
            g_waterFloorTried = true;
            g_waterFloorValid = copyWaterFloor(device);
        }
        return;
    }
    const float* V = g_scene.view;
    const float camY = -(V[12] * V[4] + V[13] * V[5] + V[14] * V[6]);
    const float level = camY < lo ? lo : hi;
    if (camY > level - 0.02f || level - camY > 30.0f || !isUnderwaterSheet(engine::currentShader())) return;
    device->GetRenderState(D3DRS_COLORWRITEENABLE, &g_waterSheetSaved[0]);
    g_waterSheetSaved[1] = zwrite;
    device->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
    device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    g_waterSheetOff = true;
    static int s_map = -1;
    if (s_map != engine::mapLoads()) {
        s_map = engine::mapLoads();
        TMVS_LOG("water: under the water (camera %.2f m, water %.2f m): the game's grey sheet left out", camY, level);
    }
}

void waterAfterDraw(IDirect3DDevice9* device) {
    if (!g_waterSheetOff) return;
    device->SetRenderState(D3DRS_COLORWRITEENABLE, g_waterSheetSaved[0]);
    device->SetRenderState(D3DRS_ZWRITEENABLE, g_waterSheetSaved[1]);
    g_waterSheetOff = false;
}

// The game's materials: every draw of the main camera writes the class of its material
// (engine::currentMaterial: light, car, glass, grass) into the stencil buffer, and the
// pipeline turns that into a mask (lamps glow for real, white walls don't). Draws that don't
// write depth (glows, headlight cones, decals, particles over whole blocks) leave what is
// behind them: they marked whole blocks as lamps. If the game uses the stencil itself (shadow
// volumes) the masks stay off.
bool g_stencilTagged = false;
bool stencilTagged() { return g_stencilTagged; }
bool g_gameStencil = false;

bool materialsWanted() {
    const Settings& s = Config::get().settings;
    // The 2006 engine: its own setting (LegacyMaterials), and only once its draw hooks are in; grass, dirt,
    // sand, snow and rock are told by their textures, everything else stays Other (as without it).
    if (engine::legacy()) return s.enabled && s.legacyMaterials && !g_gameStencil && engine::legacyMaterialsActive();
    return s.enabled && s.gameMaterials && !g_gameStencil;
}

// The stencil states the tagging changes, as the game had them (given back when it stops).
constexpr D3DRENDERSTATETYPE kTagStates[] = {D3DRS_STENCILENABLE, D3DRS_TWOSIDEDSTENCILMODE, D3DRS_STENCILFUNC, D3DRS_STENCILPASS,
                                             D3DRS_STENCILFAIL, D3DRS_STENCILZFAIL, D3DRS_STENCILWRITEMASK, D3DRS_STENCILREF,
                                             D3DRS_STENCILMASK};
DWORD g_savedStencil[sizeof(kTagStates) / sizeof(kTagStates[0])] = {};

void untagStencil(IDirect3DDevice9* device) {
    if (!g_stencilTagged) return;
    for (size_t i = 0; i < sizeof(kTagStates) / sizeof(kTagStates[0]); i++) device->SetRenderState(kTagStates[i], g_savedStencil[i]);
    g_stencilTagged = false;
}

void tagStencil(IDirect3DDevice9* device, DWORD value, DWORD mask) {
    if (!g_stencilTagged) {
        for (size_t i = 0; i < sizeof(kTagStates) / sizeof(kTagStates[0]); i++) device->GetRenderState(kTagStates[i], &g_savedStencil[i]);
    }
    device->SetRenderState(D3DRS_STENCILENABLE, TRUE);
    device->SetRenderState(D3DRS_TWOSIDEDSTENCILMODE, FALSE);
    device->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_ALWAYS);
    device->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE);
    device->SetRenderState(D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP);
    device->SetRenderState(D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
    device->SetRenderState(D3DRS_STENCILWRITEMASK, mask);
    device->SetRenderState(D3DRS_STENCILREF, value);
    g_stencilTagged = true;
}

// Something see-through drawn over the game's water without depth writes (the glass roofs of the
// stands, my capture 339): where the class is water it becomes glass, so the water effects leave the
// game's image there (they drew the pool over the roof, seen from above it). Stencil test equal to the
// water class (5), bits 1 and 2 inverted: 5 -> 3 (glass); every other class stays.
void tagOverWater(IDirect3DDevice9* device) {
    tagStencil(device, static_cast<DWORD>(engine::Material::Water), 0x06);
    device->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_EQUAL);
    device->SetRenderState(D3DRS_STENCILMASK, 0x07);
    device->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_INVERT);
}

// F12's frame: the id of a material (1..254; 255 = the 255th and every one after it).
DWORD materialId(const void* shader, bool depthWrite, bool additive) {
    for (size_t i = 0; i < g_idMaterials.size(); i++) {
        IdMaterial& m = g_idMaterials[i];
        if (m.shader == shader) {
            m.draws++;
            m.depthWrite = m.depthWrite || depthWrite;
            m.additive = m.additive || additive;
            return static_cast<DWORD>(i + 1);
        }
    }
    if (g_idMaterials.size() >= 255) return 255;
    g_idMaterials.push_back({shader, 1, depthWrite, additive});
    return static_cast<DWORD>(g_idMaterials.size());
}

// Every draw call (all four kinds: a draw without its own tag must not write the tag of the
// draw before it, the stencil state stays set).
// The see-through car (captures 276, 279-281, 295): the readable depth lacks the body although its draws are
// copied with depth writes on ("msaa car: ... copied: z 1 write 1"). Per second, the opaque car draws of the
// main camera: matched as your car (depth writes on / off) and car draws not matched (another item: a ghost,
// a car at the start block, or your car under an item we don't know). Logged when the counts change, 40
// lines at most. With F11 each car draw gets a line in the trace after its draw line (with the Clear and
// SetDepthStencilSurface calls around it, the order shows what overwrites the body's depth).
struct CarCounts {
    unsigned mine = 0, mineNoWrite = 0, other = 0;
} g_carCounts, g_carCountsLogged;
DWORD g_carCountsSince = 0;
// F12's frame: each car draw of the main camera, its states and what the depth copy did with it (one line each,
// 64 a capture). Capture 295 showed the body shell (side pods, nose, wing) missing from the readable depth while
// the fenders of the same skin shader were there, and the once-per-state lines never named the shell's draw.

void countCarDraw(IDirect3DDevice9* device) {
    g_carFrameLine[0] = 0;
    if (!g_scene.inMainCamera) {
        // F12's frame: a draw into the MSAA depth outside what we take for the main camera is never copied.
        if (g_idFrame && g_msaa.active && g_carFrameLines < 400) {
            IDirect3DSurface9* ds = nullptr;
            device->GetDepthStencilSurface(&ds);
            if (ds) ds->Release();
            DWORD z = 0, zwrite = 0;
            device->GetRenderState(D3DRS_ZENABLE, &z);
            device->GetRenderState(D3DRS_ZWRITEENABLE, &zwrite);
            if (ds && ds == msaa::targets().depth && z && zwrite) {
                g_carFrameLines++;
                wchar_t file[512] = {};
                if (!engine::materialFile(engine::currentShader(), file, 512)) wcscpy_s(file, L"(no shader file)");
                TMVS_LOG("capture: a draw into the MSAA depth outside the main camera (not copied): %ls", file);
            }
        }
        return;
    }
    const bool foreign = hook::foreignDrawCaller() != nullptr;
    DWORD blend = 0, zwrite = 0;
    const uintptr_t player = engine::playerCarItem();
    const bool mine = !foreign && player && engine::currentItem() == player;
    // Your car's item under a shader outside Vehicles\ counts too (a skin of its own).
    const bool car = !foreign && (engine::isVehicleDraw() || mine);
    // Capture 302: a Details draw of your car wrote 7x more pixels into the readable depth than it drew into
    // the game's target (137848 samples, 56798 pixels): something before it put depth into the MSAA buffer
    // that the readable one never got, and it was no car draw. On F12's frame every draw of the main camera
    // after the first car draw gets its line too (400 lines a capture).
    if (car && g_idFrame) g_carSeenThisFrame = true;
    // Every draw of the main camera is measured; the ones not of a car are logged only when the copy didn't match
    // the game's draw (onDrawDone).
    const bool frameLine = g_idFrame && g_carFrameLines < 400;
    g_carFrameIsCar = car;
    if (!car && !frameLine) return;
    device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    device->GetRenderState(D3DRS_ZWRITEENABLE, &zwrite);
    if (car && tracer::tracing()) {
        wchar_t file[512] = {};
        if (!engine::materialFile(engine::currentShader(), file, 512)) wcscpy_s(file, L"(no shader file)");
        const wchar_t* name = wcsrchr(file, L'\\');
        char narrowName[256] = {};
        WideCharToMultiByte(CP_UTF8, 0, name ? name + 1 : file, -1, narrowName, sizeof(narrowName), nullptr, nullptr);
        tracer::event("  car draw (the next one): %s, item %p (yours %p), blend %lu, z write %lu, MSAA %d", narrowName,
                      reinterpret_cast<void*>(engine::currentItem()), reinterpret_cast<void*>(player), blend, zwrite, g_msaa.active ? 1 : 0);
    }
    g_carFrameLine[0] = 0;
    if (frameLine) {
        DWORD z = 0, func = 0, cw = 0, src = 0, dst = 0, alphaTest = 0, ref = 0, stencil = 0, sfunc = 0, smask = 0, cull = 0;
        device->GetRenderState(D3DRS_ZENABLE, &z);
        device->GetRenderState(D3DRS_ZFUNC, &func);
        device->GetRenderState(D3DRS_COLORWRITEENABLE, &cw);
        device->GetRenderState(D3DRS_SRCBLEND, &src);
        device->GetRenderState(D3DRS_DESTBLEND, &dst);
        device->GetRenderState(D3DRS_ALPHATESTENABLE, &alphaTest);
        device->GetRenderState(D3DRS_ALPHAREF, &ref);
        device->GetRenderState(D3DRS_STENCILENABLE, &stencil);
        device->GetRenderState(D3DRS_STENCILFUNC, &sfunc);
        device->GetRenderState(D3DRS_STENCILWRITEMASK, &smask);
        device->GetRenderState(D3DRS_CULLMODE, &cull);
        IDirect3DSurface9* ds = nullptr;
        device->GetDepthStencilSurface(&ds);
        if (ds) ds->Release();
        const char* depthName = !ds ? "none" : ds == msaa::targets().depth ? "msaa" : ds == g_msaa.depth ? "readable" : "other";
        wchar_t file[512] = {};
        if (!engine::materialFile(engine::currentShader(), file, 512)) wcscpy_s(file, L"(no shader file)");
        const wchar_t* name = wcsrchr(file, L'\\');
        char narrowName[160] = {};
        WideCharToMultiByte(CP_UTF8, 0, name ? name + 1 : file, -1, narrowName, sizeof(narrowName), nullptr, nullptr);
        sprintf_s(g_carFrameLine, "capture %s: %s %s, z %lu write %lu func %lu, blend %lu (%lu/%lu), colour writes 0x%lx, alpha test %lu ref %lu, "
                  "stencil %lu func %lu mask 0x%lx, cull %lu, depth buffer %s",
                  car ? "car draw" : "draw (not a car)", narrowName, foreign ? "another mod's" : mine ? "yours" : "not yours", z, zwrite, func, blend,
                  src, dst, cw, alphaTest, ref & 0xff, stencil, sfunc, smask & 0xff, cull, depthName);
        g_copyResult = "not drawn again";
        g_carFrameZWrite = z && zwrite;
        describeDepthState(device, g_carFrameReal, sizeof(g_carFrameReal));
        g_carFrameCopy[0] = 0;
        snapState(device, g_carFrameEntry);
        strcpy_s(g_carFrameLate, "copied after the call");
        carQueryBegin(device, 0);
    }
    if (!car || blend) return;
    if (!mine) g_carCounts.other++;
    else if (zwrite) g_carCounts.mine++;
    else g_carCounts.mineNoWrite++;
    const DWORD now = GetTickCount();
    if (!g_carCountsSince) g_carCountsSince = now;
    if (now - g_carCountsSince < 1000) return;
    static int s_lines = 0;
    const bool changed = (g_carCounts.mineNoWrite > 0) != (g_carCountsLogged.mineNoWrite > 0) ||
                         (g_carCounts.other > 0) != (g_carCountsLogged.other > 0) || (g_carCounts.mine > 0) != (g_carCountsLogged.mine > 0);
    if (changed && s_lines < 40) {
        s_lines++;
        TMVS_LOG("car draws (last second, opaque, main camera): yours %u with depth writes, %u without; %u of a car not yours",
                 g_carCounts.mine, g_carCounts.mineNoWrite, g_carCounts.other);
        g_carCountsLogged = g_carCounts;
    }
    g_carCounts = CarCounts();
    g_carCountsSince = now;
}

void onDraw(IDirect3DDevice9* device) {
    countCarDraw(device);
    onDrawGBuffer(device); // first: an additive draw unbinds it before onDrawAdded switches the target
    onDrawAdded(device);
    onDrawScaled(device);
    msaaBeforeDraw(device); // after onDrawAdded: an additive draw is blended, no alpha to coverage
    ghostBeforeDraw(device);
    anisoBeforeDraw(device);
    gameShadowBeforeDraw(device);
    hdrClampBeforeDraw(device);
    sheenBeforeDraw(device);
    waterCalmBeforeDraw(device);
    waterMirrorBeforeDraw(device);
    padDrawWritesDepth(device);
    waterBeforeDraw(device);
    g_msaaCopyDone = false;
    if (!g_scene.inMainCamera || !materialsWanted()) {
        untagStencil(device);
        return;
    }
    // Another mod's draw: only the overlay bit, the class of what lies below stays.
    if (hook::foreignDrawCaller() && !g_idFrame) {
        noteOverlayDraw(hook::foreignDrawCaller());
        tagStencil(device, Pipeline::kOverlayBit, Pipeline::kOverlayBit);
        return;
    }
    DWORD stencil = FALSE;
    device->GetRenderState(D3DRS_STENCILENABLE, &stencil);
    if (stencil && !g_stencilTagged) {
        g_gameStencil = true;
        TMVS_LOG("materials: the game uses the stencil buffer itself, material masks off");
        return;
    }
    // Only draws with the depth test on: with it off the stencil is still written wherever
    // they draw (the stencil test passes always), and a screen-wide draw without depth (the
    // sky, effects at the end of the camera) wiped every class to "other".
    DWORD zwrite = TRUE, ztest = TRUE;
    device->GetRenderState(D3DRS_ZWRITEENABLE, &zwrite);
    device->GetRenderState(D3DRS_ZENABLE, &ztest);
    if (!ztest) {
        untagStencil(device);
        return;
    }
    DWORD blend = FALSE, dest = D3DBLEND_ZERO;
    device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    device->GetRenderState(D3DRS_DESTBLEND, &dest);
    // A booster pad's decal (engine::selfLitDecal): drawn over the road without depth writes, it would
    // keep the road's class; the effects then shaded it as the road (the floodlight mast's shadow over
    // the glowing pad, the pad greyed by the night: my captures 392/393). One-one draws stay added light.
    const bool selfLit = !(blend && dest == D3DBLEND_ONE) && engine::currentSelfLit();
    if (selfLit) padDrawAlphaTest(device);
    if (g_idFrame) {
        const DWORD id = materialId(engine::currentShader(), zwrite != FALSE, blend && dest == D3DBLEND_ONE);
        // A pad's decal overwrites the road's id with its own: F12's material table then names the pad's shader
        // (and its class) for those pixels. Debug only: the shading reads the class bits, not this id.
        if (zwrite || selfLit) tagStencil(device, id, 0xFF);
        else untagStencil(device);
        return;
    }
    if (zwrite) {
        // Its class, in the low bits; clears the "added light" and booster pad bits of what it covers.
        tagStencil(device, static_cast<DWORD>(engine::currentMaterial()) | (selfLit ? Pipeline::kSelfLitBit : 0), 0xFF);
        return;
    }
    // Light the game adds on top of a surface (headlight pools, glows: one-one blending,
    // no depth writes) only sets bit 3 and keeps the class of the surface below.
    if (blend && dest == D3DBLEND_ONE) tagStencil(device, Pipeline::kAddedLightBit, Pipeline::kAddedLightBit);
    // A booster pad's decal only sets its bit, the class of the road below stays (no reflections or
    // water on it either way: the shaders leave its colour as the game drew it).
    else if (selfLit) tagStencil(device, Pipeline::kSelfLitBit, Pipeline::kSelfLitBit);
    // tagOverWater is off: its stencil test EQUAL also decided whether the game's own see-through
    // draw was drawn at all, so glass and the sky vanished everywhere but over water (my test of
    // 2026-11-30). The roof tag needs a separate pass with colour writes off.
    else untagStencil(device);
}

// OverlapFix: TMUnlimiter maps put blocks inside each other, and two blocks with a face in the
// same plane z-fight (stripes that flicker with the camera). blockorder gives each block draw a
// rank among the blocks overlapping at its spot (1..7, placed later = higher); that draw gets a
// small depth bias toward the camera, rank times one step, so the block placed last wins.
//
// Where: every depth-tested draw of a ranked block in the main camera, its passes that only test
// depth (blended or not) included, so they meet their own first pass's biased depth. Not the shadow
// and reflection cameras (not the main camera, the shadows of a block come from its geometry
// anyway), not the mod's passes (hook::InternalScope: casters.cpp, the light passes, ImGui never
// reach these callbacks).
//
// The bias is in depth units (0..1) added to the depth the draw writes, so the step is a number
// of depth buffer steps (ULP) at every distance. Two coplanar faces differ by about 1 to 2 ULP
// (each rasterises the plane from its own vertices); one rank step is 4 ULP: 2.4e-7 on a 24 bit
// buffer. In metres that is z^2 * (far - near) / (far * near) * ULP: with near 0.5 m, 0.12 mm per
// step at 10 m, 1.2 cm at 100 m, 12 cm at 1 km, which is where the buffer itself resolves 12 cm
// anyway. The seven steps together (28 ULP) stay below 1 mm at 10 m and 8 cm at 100 m: well
// under a road's decals and the car's gap above the road, and further away the buffer cannot
// tell such gaps apart either. The slope term (0.25 of the depth change over a pixel, per rank)
// covers the interpolation error of tilted faces, which grows with the slope; at most 1.75
// pixels' worth of depth, far less than a block's thickness. LESS and LESSEQUAL both work.
// Sign: negative = toward the camera. The previous values are put back after the draw.
bool g_overlapBiasActive = false;
DWORD g_overlapSavedBias = 0, g_overlapSavedSlope = 0;

constexpr float kOverlapUlpPerRank = 4.0f;
constexpr float kOverlapSlopePerRank = 0.25f;

DWORD floatBits(float v) {
    DWORD bits;
    memcpy(&bits, &v, sizeof(bits));
    return bits;
}

float bitsFloat(DWORD bits) {
    float v;
    memcpy(&v, &bits, sizeof(v));
    return v;
}

bool overlapBiasSupported(IDirect3DDevice9* device) {
    static int s_state = -1; // -1 not asked yet, 0 no, 1 yes
    if (s_state < 0) {
        D3DCAPS9 caps{};
        const bool ok = SUCCEEDED(device->GetDeviceCaps(&caps)) && (caps.RasterCaps & D3DPRASTERCAPS_DEPTHBIAS) &&
                        (caps.RasterCaps & D3DPRASTERCAPS_SLOPESCALEDEPTHBIAS);
        s_state = ok ? 1 : 0;
        if (!ok) TMVS_LOG("overlap fix: the graphics card has no depth bias, OverlapFix stays off");
    }
    return s_state == 1;
}

int overlapRank(IDirect3DDevice9* device) {
    if (!g_dev.fakeBlockRank) return blockorder::currentDrawRank();
    IDirect3DVertexBuffer9* vb = nullptr;
    UINT offset = 0, stride = 0;
    device->GetStreamSource(0, &vb, &offset, &stride);
    if (!vb) return 0;
    const int rank = static_cast<int>((reinterpret_cast<uintptr_t>(vb) >> 4) & 7);
    vb->Release();
    return rank;
}

void overlapBiasBegin(IDirect3DDevice9* device) {
    const Settings& s = Config::get().settings;
    // Not tied to Settings::enabled: the flicker is the game's own, so the fix also works with the
    // shaders off (F7). Everything it reads runs then too: engine hooks (blockorder, onCameraBegin
    // with inMainCamera and the depth step) are unconditional, and the readable game depth that
    // isMainTarget needs depends on readableGameDepth alone.
    if (!g_scene.inMainCamera || !s.overlapFix) return;
    const int rank = overlapRank(device);
    if (rank <= 0) return;
    if (!overlapBiasSupported(device)) return;
    // Every depth-tested draw of the block, its later passes too: a pass that only tests (depth writes
    // off, LESSEQUAL or EQUAL against the first pass's depth, often blended: lightmap, detail, glow)
    // without the bias lands r * 4 ULP behind its own first pass and fails in some pixels and not in
    // others, so the block's look flickered where it overlaps (capture 240, TMUF Sonar). With the
    // same bias on all its passes they meet their own depth again; the other block stays behind.
    DWORD z = FALSE;
    device->GetRenderState(D3DRS_ZENABLE, &z);
    if (!z) return;
    device->GetRenderState(D3DRS_DEPTHBIAS, &g_overlapSavedBias);
    device->GetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, &g_overlapSavedSlope);
    const int r = rank > 7 ? 7 : rank;
    // On top of what the game set itself (its decals may use a bias of their own).
    hook::InternalScope internal;
    device->SetRenderState(D3DRS_DEPTHBIAS, floatBits(bitsFloat(g_overlapSavedBias) - r * kOverlapUlpPerRank * g_depthUlp));
    device->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, floatBits(bitsFloat(g_overlapSavedSlope) - r * kOverlapSlopePerRank));
    g_overlapBiasActive = true;
}

void overlapBiasDone(IDirect3DDevice9* device) {
    if (!g_overlapBiasActive) return;
    g_overlapBiasActive = false;
    hook::InternalScope internal;
    device->SetRenderState(D3DRS_DEPTHBIAS, g_overlapSavedBias);
    device->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, g_overlapSavedSlope);
}

// CasterShadows: the main camera's opaque draws of static materials go to casters.cpp (which
// keeps the meshes that stay put). Not the car (it moves), glass or water (light passes).
// Hide car, the passes under other shaders: a car's own colour draws (a Vehicles shader, engine::carDrawNow)
// are left out here and their vertex buffer, offset, base and index range remembered; any other draw of the
// same mesh (its shadow in the game's shadow map, a depth pass) matches and is left out too. The log says
// under which shader the first of those came. Forgotten with the map.
bool g_hideCarDiag = false; // the 1.5 s listing of the draws is running

bool onSkipDraw(IDirect3DDevice9* device, INT base, UINT start, UINT count) {
    if (!engine::hidingCars()) {
        g_hideCarDiag = false;
        return false;
    }
    static std::set<std::tuple<uintptr_t, UINT, UINT, INT, UINT, UINT>> s_meshes;
    static int s_map = -1;
    if (s_map != engine::mapLoads()) {
        s_map = engine::mapLoads();
        s_meshes.clear();
    }
    const bool own = engine::carDrawNow();
    // The first 1.5 s of each Hide car: every distinct shader file with its render target's size, so the log
    // names a draw that is the car's shadow (60 lines at most).
    {
        static DWORD s_since = 0;
        static int s_lines = 0;
        static std::set<std::pair<std::wstring, unsigned>> s_seen;
        if (!g_hideCarDiag) {
            g_hideCarDiag = true;
            s_since = GetTickCount();
            s_seen.clear();
        }
        if (s_lines < 60 && GetTickCount() - s_since < 1500) {
            wchar_t file[512] = {};
            if (!engine::materialFile(engine::currentShader(), file, 512)) wcscpy_s(file, L"(no shader file)");
            unsigned size = 0;
            {
                hook::InternalScope internal;
                IDirect3DSurface9* target = nullptr;
                if (SUCCEEDED(device->GetRenderTarget(0, &target)) && target) {
                    D3DSURFACE_DESC desc{};
                    target->GetDesc(&desc);
                    size = desc.Width << 16 | desc.Height;
                    target->Release();
                }
            }
            if (s_seen.insert({file, size}).second) {
                s_lines++;
                TMVS_LOG("engine: hide car: draw under %ls into %ux%u (%u primitives%s)", file, size >> 16, size & 0xffff, count, own ? ", the car's own" : "");
            }
        }
    }
    if (!own && s_meshes.empty()) return false;
    IDirect3DVertexBuffer9* vb = nullptr;
    UINT offset = 0, stride = 0;
    {
        hook::InternalScope internal;
        if (FAILED(device->GetStreamSource(0, &vb, &offset, &stride)) || !vb) return own;
    }
    vb->Release();
    const auto key = std::make_tuple(reinterpret_cast<uintptr_t>(vb), offset, stride, base, start, count);
    if (own) {
        if (s_meshes.size() < 4096) s_meshes.insert(key);
        return true;
    }
    if (s_meshes.count(key) == 0) return false;
    static int s_logged = 0;
    if (s_logged < 6) {
        s_logged++;
        wchar_t file[512] = {};
        if (!engine::materialFile(engine::currentShader(), file, 512)) wcscpy_s(file, L"(no shader file)");
        TMVS_LOG("engine: hide car: a draw of a car's mesh under %ls left out (%u meshes known)", file, static_cast<unsigned>(s_meshes.size()));
    }
    return true;
}

void onDrawIndexed(IDirect3DDevice9* device, D3DPRIMITIVETYPE type, INT base, UINT minIndex, UINT vertices, UINT start, UINT count) {
    overlapBiasBegin(device); // blocks are indexed draws; restored in onDrawDone
    // The Misc page's minimap takes the map's blocks for its picture from above (queued, drawn at Present).
    if (misc::kAvailable && g_scene.inMainCamera && g_scene.haveView && g_scene.haveProjection) {
        misc::sceneDraw(device, type, base, minIndex, vertices, start, count, g_scene.view, g_scene.projection);
    }
    if (!g_castersOn || !g_scene.inMainCamera || !g_scene.haveView || !g_scene.haveProjection) return;
    if (!casters::takeTurn()) return; // most draws of a big map wait for a later frame
    DWORD z = FALSE, zwrite = FALSE, blend = FALSE, alphaTest = FALSE, colorWrite = 0;
    device->GetRenderState(D3DRS_ZENABLE, &z);
    device->GetRenderState(D3DRS_ZWRITEENABLE, &zwrite);
    device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    device->GetRenderState(D3DRS_ALPHATESTENABLE, &alphaTest);
    device->GetRenderState(D3DRS_COLORWRITEENABLE, &colorWrite);
    if (!z || !zwrite || blend || !colorWrite) return;
    // Alpha-tested meshes (fences, grids, leaves): with CasterAlphaTest drawn into the maps with
    // the game's alpha test (their holes let the light through), else left out (a solid shadow).
    if (alphaTest && !g_casterAlphaTest) return;
    const engine::Material material = engine::currentMaterial();
    if (material == engine::Material::Car || material == engine::Material::Glass || material == engine::Material::Water) return;
    // Stadium's detail grass (alpha-tested Grass: blades a hand high, only around the camera): in the
    // near map it shaded the grass under it in a dark, speckled patch; the flat ground is kept.
    // The 2006 engine's (ESWC's StadiumGrassFence, by the table's Grass class) the same: kept as a caster,
    // its blades darkened the grass round the car down to a quarter (my ESWC capture 436).
    if (alphaTest && material == engine::Material::Grass && (!engine::legacy() || engine::legacyGrassDraw())) return;
    // The 2006 engine's car by its material (LegacyMaterials: its stencil class stays Other, the Car class
    // comes from the table); the 4 m around the car (castersTick) stays for cars the table doesn't know.
    if (engine::legacy() && engine::legacyCarDraw()) return;
    const bool coverage = coverageHide(device); // the casters keep the game's texture: shadows as before
    casters::recordDraw(device, type, base, minIndex, vertices, start, count, g_scene.view, g_scene.projection, alphaTest != FALSE);
    if (coverage) coverageShow(device);
}

// Once a frame: the kept meshes belong to the map that is open (the game's buffers are held
// while they are kept), and only while the setting is on.
void castersTick() {
    const Settings& s = Config::get().settings;
    // Not with the effects (F7): switched off to compare, the meshes stay (the recording pauses
    // below, nothing uses the maps) and the shadows are back at once, not rebuilt over seconds.
    const bool on = s.casterShadows && engine::active();
    // The 2006 engine: no draw's material is known, so the car is told by its place (a car standing
    // at the start or in a pause would be kept as a static mesh).
    if (engine::legacy()) {
        float car[3];
        if (engine::legacyCarPosition(car)) casters::excludeAround(car, 4.0f);
        else casters::excludeAround(nullptr, 0.0f);
    }
    // The 2006 engine's maps sit in kilometres of backdrop: kept, it stretched the whole-track map over
    // 10 x 3.7 km (Sunrise, 2.4 m a texel). 1500 m from the camera covers a map of 32 x 32 blocks of
    // 32 m from any point of it (corner to corner 1448 m); Forever keeps every static mesh (its confirmed state).
    casters::setFarLimit(engine::legacy() ? 1500.0f : 0.0f);
    casters::setPhoto(photo::active());
    static int s_loads = -1, s_closes = -1, s_removed = -1;
    if (engine::mapLoads() != s_loads || engine::mapCloses() != s_closes) {
        s_loads = engine::mapLoads();
        s_closes = engine::mapCloses();
        casters::reset("map changed");
    }
    // The editor took blocks out: their shadows go (what is still there comes back once seen).
    if (engine::blocksRemoved() != s_removed) {
        static DWORD s_logged = 0;
        const bool log = GetTickCount() - s_logged > 60000;
        if (log) s_logged = GetTickCount();
        if (s_removed >= 0) casters::reset("blocks removed in the editor", log);
        s_removed = engine::blocksRemoved();
    }
    if (g_castersOn && !on) casters::reset("CasterShadows off");
    g_castersOn = on;
    // CasterAlphaTest off: the alpha-tested meshes kept go (all of them, the rest comes back
    // within seconds). On: they are kept from now on.
    if (g_casterAlphaTest && !s.casterAlphaTest && casters::keptAlphaMeshes() > 0) casters::reset("CasterAlphaTest off");
    g_casterAlphaTest = s.casterAlphaTest;
    // The draws are checked only while a pipeline uses the maps (or did in the last 3 s: auto
    // quality turns the effects off for moments, a preset glides in).
    static DWORD s_wantedAt = 0;
    const bool wanted = g_pipeline.consumeCastersWanted() | g_pipelineB.consumeCastersWanted();
    if (wanted) s_wantedAt = GetTickCount();
    casters::pauseRecording(!wanted && GetTickCount() - s_wantedAt > 3000);
    casters::frameDone();
    // Once per map: nothing kept after 1800 frames of a map (TrackMania Original 2026-11-22 had no
    // "casters" line at all). Says whether the setting was on and a pipeline wanted the maps (long
    // shadows or volumetric light with a known sun); casters.cpp's own line then says what the draws were.
    static int s_frames = 0, s_wantedFrames = 0, s_map = -1;
    static bool s_told = false;
    if (engine::mapLoads() != s_map) {
        s_map = engine::mapLoads();
        s_frames = s_wantedFrames = 0;
        s_told = false;
    }
    s_frames++;
    if (wanted) s_wantedFrames++;
    if (!s_told && s_frames >= 1800 && engine::mapLoads() > 0) {
        s_told = true;
        if (casters::keptMeshes() == 0)
            TMVS_LOG("casters: nothing kept on this map after %d frames: CasterShadows %s, the maps wanted in %d of them (long shadows or "
                     "volumetric light with a known sun)",
                     s_frames, on ? "on" : "off (or no engine hooks)", s_wantedFrames);
    }
}

void onCameraEnd(void* camera, const engine::CameraInfo&) {
    if (g_device) untagStencil(g_device);
    if (tracer::tracing()) {
        tracer::event("## RenderCameraEnd camera=%p main=%d", camera, g_scene.inMainCamera);
        if (g_scene.inMainCamera) {
            traceMatrix("scene view", g_scene.view);
            traceMatrix("scene proj", g_scene.projection);
        }
    }
    if (!g_scene.inMainCamera && g_device) perflog::otherCamera(g_device, false, perflog::CameraKind::Other);
    if (g_scene.inMainCamera && g_device) {
        perflog::mark(g_device, perflog::Mark::GameEnd);
        endGBuffer(g_device);
        endHdr(g_device);
        processScene(g_device);
        // RenderScale: a scaled camera processScene didn't shade still fills the screen.
        if (g_rs.pending) {
            IDirect3DSurface9* target = nullptr;
            g_device->GetRenderTarget(0, &target);
            fillFromScaled(g_device, target);
            if (target) target->Release();
        }
        // Clips "Without HUD": the shaded scene, before the game draws its HUD over it.
        if (clips::wantsScene()) {
            IDirect3DSurface9* target = nullptr;
            g_device->GetRenderTarget(0, &target);
            clips::sceneDone(g_device, target);
            if (target) target->Release();
        }
        perflog::mark(g_device, perflog::Mark::ModEnd);
    }
    g_scene.inMainCamera = false;
}

void onOverlayBegin() {
    tracer::event("## RenderOverlayZones begin");
}

void onOverlayEnd() {
    tracer::event("## RenderOverlayZones end");
}

// The F12 capture's screen_NNN.bmp: the final frame (effects + HUD) read back now, written by the
// capture's writer after the capture's own files.
void writeScreenshot(IDirect3DDevice9* device, IDirect3DSurface9* backBuffer) {
    LARGE_INTEGER start, end;
    QueryPerformanceCounter(&start);
    auto pixels = std::make_shared<capture::Pixels>();
    bool read = false;
    try {
        read = capture::readSurface(device, backBuffer, *pixels);
    } catch (const std::bad_alloc&) {
        TMVS_LOG("capture: not enough memory for the screenshot");
    }
    QueryPerformanceCounter(&end);
    // The replay editor: only the 3D view (between its panels), as the capture's own images are.
    RECT view{};
    if (read && pixels->pitch == pixels->width * 4 && photo::viewArea(pixels->width, pixels->height, view)) {
        const size_t w = static_cast<size_t>(view.right - view.left) * 4;
        std::vector<unsigned char> cut(w * (view.bottom - view.top));
        for (LONG y = view.top; y < view.bottom; y++)
            memcpy(&cut[w * (y - view.top)], &pixels->bytes[pixels->pitch * y + static_cast<size_t>(view.left) * 4], w);
        pixels->bytes.swap(cut);
        pixels->width = static_cast<UINT>(view.right - view.left);
        pixels->height = static_cast<UINT>(view.bottom - view.top);
        pixels->pitch = static_cast<UINT>(w);
    }
    if (read) {
        wchar_t name[64];
        swprintf(name, 64, L"screen_%03d.bmp", g_screenshotNumber);
        const std::wstring file = name;
        const double readMs = static_cast<double>(end.QuadPart - start.QuadPart) * 1000.0 / static_cast<double>(g_frequency.QuadPart);
        capwriter::post([pixels, file, readMs] {
            LARGE_INTEGER writeStart, writeEnd;
            QueryPerformanceCounter(&writeStart);
            const bool ok = capwriter::writeVia(log::dataDir() + L"\\" + file,
                                                [&pixels](const std::wstring& path) { return capture::writeBmp(*pixels, path); });
            QueryPerformanceCounter(&writeEnd);
            TMVS_LOG("capture: %s %ls in %.0f ms on the writer thread (read back in %.0f ms on the game's thread)", ok ? "wrote" : "could not write",
                     file.c_str(), static_cast<double>(writeEnd.QuadPart - writeStart.QuadPart) * 1000.0 / static_cast<double>(g_frequency.QuadPart),
                     readMs);
        });
    }
}

// The game's frame is finished (HUD included) and about to be presented through its viewport. What
// reads the whole back buffer reads it here: another mod's Present hook in front of ours (Horizon
// Host's menu and bar) has drawn nothing yet, nor has our own menu.
bool g_frameEndThisFrame = false; // this frame's back buffer was read here (until the next Present)

// The game's own video frames (its AVI with the codec dialog, the MP4 from its image when the mod's frames are off or not
// ready): Horizon's widgets composited into the image the game writes, after it read the frame back. What the game reads
// (TMNF 0x009a44ac..0x009a4531, RenderFrameEnd of a flagged frame): its viewport's colour buffer 0 (+0x9fc, +0x10), through
// its resolve surface (+0x160c) when multisampled, by GetRenderTargetData into +0x1608, then bottom-up BGR into the image
// VideoStreamWrite gets. Drawing into that surface at the frame end would also put the widgets on screen (the frame is
// presented, and Horizon draws its own widgets over it: twice, the window's opacity twice), so the frame stays as it is: the
// host draws the widgets into a clear layer of the image's size, read back and blended into the image here. With the
// game's motion blur (sub-frames) only the last sub-frame's write gets here, with the finished average in it: the widgets
// go in once, at full strength, never averaged.
struct WidgetLayer {
    IDirect3DSurface9* target = nullptr;   // A8R8G8B8 render target, the image's size (default pool)
    IDirect3DSurface9* readback = nullptr; // system memory
    UINT width = 0, height = 0;
    bool failedLogged = false;
} g_widgetLayer;

void releaseWidgetLayer() {
    if (g_widgetLayer.target) g_widgetLayer.target->Release();
    if (g_widgetLayer.readback) g_widgetLayer.readback->Release();
    g_widgetLayer.target = g_widgetLayer.readback = nullptr;
    g_widgetLayer.width = g_widgetLayer.height = 0;
}

void horizonWidgetsIntoGameImage(void* pixels, int width, int height, int bpp, int top, int count) {
    if (!g_exporting || !g_device || !pixels || width < 16 || height < 16 || (bpp != 3 && bpp != 4) || count < 16 || top < 0 || top + count > height) return;
    if (g_device->TestCooperativeLevel() != D3D_OK) return;
    hook::InternalScope internal; // the host's device calls and ours are not the game's
    WidgetLayer& l = g_widgetLayer;
    if (l.width != static_cast<UINT>(width) || l.height != static_cast<UINT>(height) || !l.target || !l.readback) {
        releaseWidgetLayer();
        if (FAILED(g_device->CreateRenderTarget(width, height, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &l.target, nullptr)) ||
            FAILED(g_device->CreateOffscreenPlainSurface(width, height, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &l.readback, nullptr))) {
            releaseWidgetLayer();
            if (!l.failedLogged) TMVS_LOG("horizon: no widgets in the game's video frames: no %dx%d layer", width, height);
            l.failedLogged = true;
            return;
        }
        l.width = static_cast<UINT>(width);
        l.height = static_cast<UINT>(height);
    }
    if (FAILED(g_device->ColorFill(l.target, nullptr, D3DCOLOR_ARGB(0, 0, 0, 0)))) return;
    // the rows the video shows (the MP4's crop: the middle rows), at the video's clock
    const double clock = g_videoClock >= 0.0 ? g_videoClock - g_exportStats.clockStart : -1.0;
    const int drawn = horizon::drawWidgets(g_device, l.target, 0, top, width, count, horizon::kVideoFrame,
                                           clock >= 0.0 ? static_cast<int>(clock * 1000.0 + 0.5) : -1);
    if (drawn <= 0) return; // none chosen, or the host could not: the image as the game read it
    D3DLOCKED_RECT locked{};
    if (FAILED(g_device->GetRenderTargetData(l.target, l.readback)) || FAILED(l.readback->LockRect(&locked, nullptr, D3DLOCK_READONLY))) return;
    // the layer: colour premultiplied (ImGui's blend over a clear target), alpha its coverage; the image bottom-up
    const size_t stride = static_cast<size_t>(width) * bpp;
    for (int row = top; row < top + count; row++) {
        const uint8_t* src = static_cast<const uint8_t*>(locked.pBits) + static_cast<size_t>(row) * locked.Pitch;
        uint8_t* dst = static_cast<uint8_t*>(pixels) + static_cast<size_t>(height - 1 - row) * stride;
        for (int px = 0; px < width; px++, src += 4, dst += bpp) {
            const unsigned a = src[3];
            if (a == 0 && src[0] == 0 && src[1] == 0 && src[2] == 0) continue;
            const unsigned keep = 255u - a;
            for (int c = 0; c < 3; c++) {
                const unsigned v = src[c] + (dst[c] * keep + 127u) / 255u; // B, G, R in both
                dst[c] = static_cast<uint8_t>(v > 255u ? 255u : v);
            }
        }
    }
    l.readback->UnlockRect();
}

void onFrameEnd() {
    tracer::event("## RenderFrameEnd");
    // The VR mod draws into its own targets: its frames stay with the Present.
    if (!g_device || hook::handedOver() || g_device->TestCooperativeLevel() != D3D_OK) return;
    g_frameEndThisFrame = true;
    clips::frameEnd(g_device);
    if (g_screenshotNumber >= 0) {
        hook::InternalScope internal;
        IDirect3DSurface9* backBuffer = nullptr;
        if (SUCCEEDED(g_device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer)) && backBuffer) {
            writeScreenshot(g_device, backBuffer);
            backBuffer->Release();
        }
        g_screenshotNumber = -1;
    }
}

// --- Device callbacks -------------------------------------------------------

void onAdjustPresentParams(D3DPRESENT_PARAMETERS* params) {
    // The game rebuilds its present parameters from the bound depth buffer, which is our
    // INTZ texture. A back buffer can't have an INTZ auto depth-stencil: Reset would fail
    // (fullscreen <-> window, Alt+Enter, alt-tab) and the game would wait forever.
    if (params->EnableAutoDepthStencil && params->AutoDepthStencilFormat == depth::kINTZ) {
        TMVS_LOG("present: auto depth-stencil INTZ -> D24S8");
        params->AutoDepthStencilFormat = D3DFMT_D24S8;
    }
    if (Config::get().settings.disableGameMSAA && params->MultiSampleType != D3DMULTISAMPLE_NONE) {
        TMVS_LOG("present: disabling game MSAA x%d (depth effects need a single-sample depth buffer)",
                 static_cast<int>(params->MultiSampleType));
        params->MultiSampleType = D3DMULTISAMPLE_NONE;
        params->MultiSampleQuality = 0;
    }
}

void onDeviceCreated(IDirect3DDevice9* device) {
    g_device = device;
    if (!hook::observeOnly()) depth::onDeviceReady(device); // watch-only: the VR mod's depth buffer stays as it is
}

void onPreReset() {
    releaseWidgetLayer(); // its target is in the default pool
    g_mirror.ours = nullptr; // the game's keeper releases it now (SharpWaterMirror)
    g_mirror.previous = nullptr;
    releaseMirrorMs();       // ... and its multisampled camera target (ours)
    g_mirror.slots.clear();
    g_mirror.swaps = 0;
    g_refraction.ours = nullptr;
    g_refraction.previous = nullptr;
    g_refraction.slots.clear();
    g_refraction.swaps = 0;
    releaseFresnelCopy();
    releaseCubeCopy();
    releaseCalmCopies();
    releaseWhiteTexture();
    releaseClampedShaders();
    if (g_device) coverageAfterDraw(g_device);
    coverageRelease(); // video memory: made again after the Reset
    releaseCarQueries();
    {
        // Who wanted the reset: a lost device (alt-tab, another window in front, a mode switch)
        // or the game on its own with the device fine. And how long since our last hotkey, so a
        // reset after F7 / F8 shows in the log.
        const HRESULT coop = g_device ? g_device->TestCooperativeLevel() : D3D_OK;
        const DWORD key = keys::lastPressAt();
        char since[48] = "no hotkey yet";
        if (key) snprintf(since, sizeof(since), "last hotkey %lu ms ago", GetTickCount() - key);
        TMVS_LOG("device: reset by the game, %s; %s", coop == D3DERR_DEVICENOTRESET ? "the device was lost (focus or mode change)"
                                                     : coop == D3D_OK ? "the device was fine (not lost)" : "the device is still lost",
                 since);
    }
    perflog::release();
    g_hdrStatsRead.release();
    g_pipeline.setProfiling(true, false); // perflog's bracket is gone until the next Present
    g_pipeline.releaseForReset(); // the shaders stay (they live through the reset)
    releaseOwnExport(false);
    releaseSideB();
    g_sceneCopy.destroy();
    g_partDepth.destroy();
    g_partOut.destroy();
    g_waterFloorDepth.destroy();
    g_waterFloorColour.destroy();
    g_waterFloorValid = false;
    g_partHdr.destroy();
    g_partAdded.destroy();
    if (g_hdrGame) g_hdrGame->Release();
    g_hdrGame = nullptr;
    g_hdrLastGame = nullptr;
    g_hdrValid = false;
    g_hdrScene.destroy();
    g_hdrAddedActive = g_hdrAddedBound = g_hdrAddedValid = false;
    g_hdrAdded.destroy();
    unbindGBuffer(g_device);
    g_gbufActive = g_gbufValid = false;
    g_gbuf.destroy();
    g_gbufLightActive = g_gbufLightValid = false;
    g_gbufLight.destroy();
    // MSAA's targets (D3DPOOL_DEFAULT surfaces, not gfx::Targets: tools/check_reset_release.py checks this call).
    msaaAbandon(g_device); // a camera left open: its multisampled depth unbound first
    msaa::releaseDevice();
    {
        const bool gameMrt = g_msaa.gameMrt;
        g_msaa = MsaaCamera();
        g_msaa.gameMrt = gameMrt;
    }
    g_rs.active = g_rs.pending = g_rs.sceneScaled = false;
    g_rs.depth = nullptr;
    gfx::release(g_screenSaved.decl);
    g_screenSaved.active = false;
    releaseScreenLayouts(); // made again when needed (the shader from the compile cache)
    casters::releaseDevice();
    misc::releaseDevice(); // the minimap's picture from above (default pool)
    depth::onPreReset();
    clips::preReset();
    overlay::preReset();
}

DWORD g_resetAt = 0; // a device reset, until the first shaded frame after it (the log)

void onPostReset(IDirect3DDevice9* device) {
    g_resetAt = GetTickCount();
    g_mainSizes.reset(); // the screen may have another size now
    if (!hook::observeOnly()) depth::onDeviceReady(device); // watch-only: the VR mod's depth buffer stays as it is
    overlay::postReset();
}

bool onCreateDepthStencil(IDirect3DDevice9* device, UINT w, UINT h, D3DFORMAT format, D3DMULTISAMPLE_TYPE ms,
                          IDirect3DSurface9** out, HRESULT* hr) {
    return Config::get().settings.readableGameDepth && depth::createReadable(device, w, h, format, ms, out, hr);
}

IDirect3DSurface9* onSetDepthStencil(IDirect3DSurface9* surface) {
    if (IDirect3DSurface9* mirror = mirrorMsDepth(surface)) return mirror; // SharpWaterMirror (mirrorMsResolve)
    IDirect3DSurface9* const s = depth::substitute(surface);
    // MSAA: the camera's depth follows render target 0 (msaaMatchDepth). The multisampled one handed
    // back after the camera (the game asked for the depth during it) is the readable one again.
    const msaa::Targets& t = msaa::targets();
    if (!s || !t.depth || (s != t.depth && (!g_msaa.active || s != g_msaa.depth))) return s;
    if (!g_msaa.active) return g_msaa.depth ? g_msaa.depth : depth::surface();
    IDirect3DSurface9* rt = nullptr;
    {
        hook::InternalScope internal;
        g_device->GetRenderTarget(0, &rt);
    }
    if (rt) rt->Release();
    return multisampledTarget(rt) ? t.depth : g_msaa.depth;
}

void onSetTransform(D3DTRANSFORMSTATETYPE type, const D3DMATRIX* m) {
    if (!g_scene.inMainCamera) return;
    if (type == D3DTS_VIEW) {
        memcpy(g_scene.view, m, sizeof(g_scene.view));
        g_scene.haveView = true;
    } else if (type == D3DTS_PROJECTION && m->_34 == 1.0f && m->_43 != 0.0f && !g_scene.haveProjection) {
        // The scene projection (perspective with a near plane). The sky is drawn with
        // a variant whose _43 is 0 (pushed to the far plane); ignore that one.
        memcpy(g_scene.projection, m, sizeof(g_scene.projection));
        g_scene.haveProjection = true;
    }
}

// Notes which game clears of this frame reached the top or bottom row of their target (the
// viewport, or the rects inside it). Only for fillBars: those rows are the game's own then.
void onClear(IDirect3DDevice9* device, DWORD count, const D3DRECT* rects, DWORD flags, D3DCOLOR color) {
    if (g_idFrame && g_carCopiesThisFrame && g_carAfterLines < 24 && (flags & D3DCLEAR_ZBUFFER)) {
        g_carAfterLines++;
        IDirect3DSurface9* ds = nullptr;
        device->GetDepthStencilSurface(&ds);
        if (ds) ds->Release();
        D3DVIEWPORT9 vp{};
        device->GetViewport(&vp);
        TMVS_LOG("capture after the car: Clear flags %lx, %lu rects, viewport %lu,%lu %lux%lu, depth buffer %s, main camera %d", flags, count, vp.X, vp.Y,
                 vp.Width, vp.Height, !ds ? "none" : ds == msaa::targets().depth ? "msaa" : ds == g_msaa.depth ? "readable" : "other",
                 g_scene.inMainCamera ? 1 : 0);
    }
    unbindGBuffer(device); // a Clear would wipe the normals too
    if (!(flags & D3DCLEAR_TARGET)) return;
    IDirect3DSurface9* target = nullptr;
    if (FAILED(device->GetRenderTarget(0, &target)) || !target) return;
    D3DSURFACE_DESC desc{};
    target->GetDesc(&desc);
    target->Release(); // only the pointer is kept, to compare
    D3DVIEWPORT9 viewport{};
    device->GetViewport(&viewport);
    LONG top = static_cast<LONG>(viewport.Y), bottom = static_cast<LONG>(viewport.Y + viewport.Height);
    if (count > 0 && rects) {
        LONG lo = bottom, hi = top;
        for (DWORD i = 0; i < count; i++) {
            lo = rects[i].y1 < lo ? rects[i].y1 : lo;
            hi = rects[i].y2 > hi ? rects[i].y2 : hi;
        }
        top = lo > top ? lo : top;
        bottom = hi < bottom ? hi : bottom;
    }
    // A D3D9 Clear keeps to the scissor rect while the scissor test is on: a clear with the whole
    // screen as its viewport but the camera's band as its scissor rect leaves the rows above and
    // below as they were (it counted as the game's own black bars, the leftovers stayed).
    DWORD scissorTest = FALSE;
    device->GetRenderState(D3DRS_SCISSORTESTENABLE, &scissorTest);
    if (scissorTest) {
        RECT scissor{};
        device->GetScissorRect(&scissor);
        top = scissor.top > top ? scissor.top : top;
        bottom = scissor.bottom < bottom ? scissor.bottom : bottom;
    }
    if (bottom <= top) return;
    const ClearedRows cleared = {target, g_frame, top, bottom, color, count, scissorTest != FALSE};
    if (top <= 0) g_clearedTop = cleared;
    if (bottom >= static_cast<LONG>(desc.Height)) g_clearedBottom = cleared;
}

void onCreatePixelShader(IDirect3DPixelShader9* shader, const DWORD* code) {
    gameshaders::notePixelShader(shader, code);
}

// The directional lights the game sets, by index (the sun is one of them). Logged once per index and
// direction (rounded), so a log tells whether a game sets more than one: the 2006 engine's draws may
// set several, and "the last one set is the sun" would then jump between them from frame to frame
// (the sky whitening and the haze coming and going on TMO, a guess to be settled by this log).
struct DirectionalLight {
    bool set = false;
    float direction[3] = {};
    float color[3] = {};
};
constexpr DWORD kTrackedLights = 8;
DirectionalLight g_directional[kTrackedLights];

void logDirectionalLight(DWORD index, const D3DLIGHT9* light) {
    static int s_lines = 0;
    static std::set<std::tuple<DWORD, int, int, int>> s_seen;
    if (s_lines >= 40) return;
    const auto key = std::make_tuple(index, static_cast<int>(lroundf(light->Direction.x * 20.0f)), static_cast<int>(lroundf(light->Direction.y * 20.0f)),
                                     static_cast<int>(lroundf(light->Direction.z * 20.0f)));
    if (!s_seen.insert(key).second) return;
    s_lines++;
    TMVS_LOG("light: directional light %lu, direction %.2f %.2f %.2f, colour %.2f %.2f %.2f%s", index, light->Direction.x, light->Direction.y,
             light->Direction.z, light->Diffuse.r, light->Diffuse.g, light->Diffuse.b, s_lines == 40 ? " (no more of these lines)" : "");
}

void onSetLight(DWORD index, const D3DLIGHT9* light) {
    if (light->Type != D3DLIGHT_DIRECTIONAL) return;
    logDirectionalLight(index, light);
    // Lights of the menu or the last map don't count on a new map.
    static int s_map = -1;
    if (engine::mapLoads() != s_map) {
        s_map = engine::mapLoads();
        for (DirectionalLight& d : g_directional) d.set = false;
    }
    if (index < kTrackedLights) {
        DirectionalLight& d = g_directional[index];
        d.set = true;
        d.direction[0] = light->Direction.x, d.direction[1] = light->Direction.y, d.direction[2] = light->Direction.z;
        d.color[0] = light->Diffuse.r, d.color[1] = light->Diffuse.g, d.color[2] = light->Diffuse.b;
        // The 2006 engine: the sun is the lowest index the game set a directional light at, whatever it
        // set last; with one light (index 0) the same as before. Forever keeps "the last one set"
        // (its confirmed state).
        if (engine::legacy()) {
            for (DWORD i = 0; i < index; i++) {
                if (g_directional[i].set) return; // a lower index holds the sun
            }
        }
    }
    g_scene.lightDirection[0] = light->Direction.x;
    g_scene.lightDirection[1] = light->Direction.y;
    g_scene.lightDirection[2] = light->Direction.z;
    g_scene.lightColor[0] = light->Diffuse.r;
    g_scene.lightColor[1] = light->Diffuse.g;
    g_scene.lightColor[2] = light->Diffuse.b;
    g_scene.haveLight = true;
}

void relightOnSwitch(const Settings& s);

// The device was lost (the game resets it later, reloading everything: seconds): which program
// had the front then (the exe name and window class only, no titles), and our last hotkey.
void logDeviceLost(HRESULT coop) {
    static int s_lines = 0;
    if (s_lines >= 50) return;
    s_lines++;
    const HWND front = GetForegroundWindow();
    DWORD pid = 0;
    if (front) GetWindowThreadProcessId(front, &pid);
    wchar_t program[MAX_PATH] = L"nothing";
    if (pid == GetCurrentProcessId()) {
        wcscpy_s(program, L"the game");
    } else if (pid) {
        wcscpy_s(program, L"?");
        if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
            wchar_t path[MAX_PATH] = {};
            DWORD size = MAX_PATH;
            if (QueryFullProcessImageNameW(process, 0, path, &size)) {
                const wchar_t* slash = wcsrchr(path, L'\\');
                wcscpy_s(program, slash ? slash + 1 : path);
            }
            CloseHandle(process);
        }
    }
    wchar_t windowClass[64] = L"";
    if (front) GetClassNameW(front, windowClass, 64);
    const DWORD key = keys::lastPressAt();
    char since[48] = "no hotkey yet";
    if (key) snprintf(since, sizeof(since), "last hotkey %lu ms ago", GetTickCount() - key);
    TMVS_LOG("device: lost (0x%08lx); in front: %ls (window class %ls); %s", static_cast<unsigned long>(coop), program, windowClass, since);
}

void onPresent(IDirect3DDevice9* device) {
    g_device = device;
    g_frame++;
    // No camera of the game spans a Present. One whose end never came (a map load breaking off a
    // frame) left inMainCamera set, and every later draw counted as the main camera's: the material
    // tagging, the casters and the overlap bias took the loading screen and the host's interface in.
    if (g_scene.inMainCamera) {
        static int s_lines = 0;
        if (s_lines < 5) {
            s_lines++;
            TMVS_LOG("scene: the main camera was still open at the Present (its end never came): closed");
        }
        untagStencil(device);
        msaaAbandon(device);
        g_scene.inMainCamera = false;
    }
    // This frame's back buffer was read at the frame end (else everything reads it here, after
    // Horizon Host drew its interface on it).
    const bool frameEndRead = g_frameEndThisFrame;
    g_frameEndThisFrame = false;
    horizon::tick(GetTickCount());
    // CenterSpeed's menu key is F8 too (keys::centerSpeed). The ModLoader has loaded it by the first
    // frame; once more some seconds later, should it come late.
    if (g_frame == 1 || g_frame == 600) keys::centerSpeed(GetModuleHandleW(L"CenterSpeed.dll") != nullptr);
    // Device lost (alt-tab, mode switch): nothing can be drawn until the game resets it.
    static bool s_lost = false;
    const HRESULT coop = device->TestCooperativeLevel();
    if (coop != D3D_OK) {
        if (!s_lost) logDeviceLost(coop);
        s_lost = true;
        return;
    }
    if (s_lost) TMVS_LOG("device: usable again");
    s_lost = false;
    // Not tied to Settings::enabled, like the overlap fix: the bright floors are the game's own.
    blocklight::frame(device, Config::get().settings.evenBlockLight);
    if (g_resetAt && g_shadedThisFrame) {
        // The game's own reload and ours (the passes, the render targets) until the effects run again.
        const DWORD after = GetTickCount() - g_resetAt;
        if (after < 30000) TMVS_LOG("device: first shaded frame %lu ms after the reset", after); // else the effects were off
        g_resetAt = 0;
    }

    // Fallback when the engine hooks are unavailable: process at Present (HUD included).
    if (!engine::active() && g_scene.haveView) processScene(device);

    // GPU timing per pass: auto quality, the overlay and the perf log line use it (a few
    // timestamp queries a frame, never waited for).
    const Settings& settings = Config::get().settings;
    // A VR mod draws the eyes: every pass of both eyes would carry two timestamp queries, which cost
    // frame time there (the layer under the game's D3D9 turns each into GPU work). Off unless asked.
    const bool vrNoStamps = hook::eyeProvider() && !g_dev.vrProfiling;
    static bool s_vrStampsLogged = false;
    if (vrNoStamps && !s_vrStampsLogged) {
        s_vrStampsLogged = true;
        TMVS_LOG("perf: GPU timestamp queries off with a VR mod (dev VrProfiling=1 turns them on); the log keeps the frame rate");
    }
    perflog::setGpuTimestamps(!vrNoStamps);
    perflog::frame(device, g_pipeline, g_shadedThisFrame, casters::cpuMs());
    // Inside perflog's frame-wide disjoint query (open from here to the next Present) the
    // pipeline opens none of its own: only one at a time.
    g_pipeline.setProfiling(!vrNoStamps, perflog::bracketOpen());
    // Paused in photo mode: full quality there must not count as slow gameplay (the gap in
    // frame times when it ends starts a quiet period).
    // The video export likewise: its frames are slow on purpose.
    // Gameplay frames only: the menus' 3D backgrounds are shaded too, but their frame rate says
    // nothing about a race (it cut effects in the main menu before a map was loaded).
    if (!photo::active() && !g_exporting) g_autoQuality.onFrame(seconds(), g_gameplayThisFrame, g_pipeline, settings);
    D3DDEVICE_CREATION_PARAMETERS cp{};
    device->GetCreationParameters(&cp);
    // The weather sound follows the effects' clock, so its thunder follows the flashes on screen
    // (the real clock drifted from them by the export's offset). In the export's sound pass the
    // game replays the clip in real time from 0 for its recording: the video's clock at the clip
    // time it plays, so the thunder in the video's sound comes after the flashes in its frames.
    // During an export the rain is not faded out when the game is in the background (the export
    // runs on, and so does its sound pass).
    {
        double passed = 0.0;
        const bool pass = g_exporting && soundcapture::passClock(passed);
        const float soundTime = pass ? static_cast<float>(g_exportStats.clockStart + passed - g_export.clipStart) : effectTime();
        audio::setAlwaysInFront(g_exporting);
        // The sound pass shades no gameplay frames: counted as a race only by those, the rain
        // faded out at its start (a short hiss at the video's start, my test) and the thunder
        // stayed silent. The whole export counts, so nothing fades between frames and pass.
        audio::update(settings, soundTime, g_gameplayThisFrame || g_exporting, cp.hFocusWindow);
    }
    {
        static float s_waterMin = 1e30f, s_waterMax = 1e30f;
        float lo = 0.0f, hi = 0.0f;
        const bool known = engine::waterHeights(lo, hi);
        if (!known) lo = hi = -1e30f;
        if (fabsf(lo - s_waterMin) > 0.01f || fabsf(hi - s_waterMax) > 0.01f) {
            s_waterMin = lo;
            s_waterMax = hi;
            if (known) TMVS_LOG("engine: water heights %.2f .. %.2f", lo, hi);
        }
    }
    // Replay / intro / video export detection, logged when it changes.
    static int s_cinematic = -1;
    const int cinematic = engine::cinematicActive() ? 1 : 0;
    if (cinematic != s_cinematic) {
        s_cinematic = cinematic;
        // The game's lens flares since the last switch (the sun came back in end-of-race replays).
        unsigned other = 0, sun = 0, hidden = 0;
        engine::flareCounts(other, sun, hidden);
        TMVS_LOG("engine: cinematic %s (sources %u); lens flares since: %u of the sun (%u hidden), %u of other lights", cinematic ? "on" : "off",
                 engine::cinematicSources(), sun, hidden, other);
    }
    relightOnSwitch(settings);
    castersTick();
    collectHdrStats();
    unbindGBuffer(device);
    gameshaders::tick();
    trackUnshaded(settings);
    g_shadedThisFrame = false;
    g_gameplayLastFrame = g_gameplayThisFrame;
    g_gameplayThisFrame = false;

    // Clips: the picture as the player sees it, before the menu and the mod's windows are drawn
    // (taken at the frame end when there is one, clips::frameEnd).
    clips::setPaused(g_exporting || photo::tiling()); // the export's frames, a hi-res photo's tiles
    // Hosted by Horizon (TMVS 2.0 modules) this runs before Horizon draws: its interface is never on it.
    clips::setPresentCovered(!modules::hosted() && horizon::uiState() != 0);
    if (clips::wantsCheckpoints()) {
        // Checkpoint clips: the race's checkpoint times, read as the Misc page's split times read them.
        engine::RaceTimes race;
        if (engine::raceTimes(race)) {
            clips::raceProgress(race.race, race.passed, race.finished,
                                race.passed > 0 && race.passed <= race.count ? race.times[race.passed - 1] : -1);
        } else {
            clips::raceProgress(nullptr, 0, false, -1);
        }
    }
    clips::present(device);

    overlay::Status status;
    status.pipeline = &g_pipeline;
    status.autoQuality = &g_autoQuality;
    status.menuBackdrop = [](IDirect3DDevice9* d) { return g_pipeline.menuBackdrop(d); };
    // Watch only under a VR mod hands the game its depth buffer back on purpose (depth::restoreGameDepth):
    // that isn't the missing depth of an MSAA game (jiink's first start showed "restart with MSAA disabled").
    status.depthAvailable = depth::texture() != nullptr || hook::observeOnly();
    status.engineHooks = engine::active();
    status.sunKnown = sunDirection(Config::get().settings, status.sunDirection);
    status.shaderError = g_pipeline.lastError().empty() ? nullptr : g_pipeline.lastError().c_str();
    // The F12 screenshot reads the back buffer after the overlay: the Misc page's windows stay out of it.
    status.hideTools = g_exporting || g_captureRequested || g_screenshotNumber >= 0;
    overlay::setStatus(status);
    // The VR mod draws the menu into its own targets (TMVS_DrawOverlay, before this Present). A frame
    // it leaves out (its own menu open, the headset not ready): no menu, but the hotkeys still work.
    if (overlay::takeExternalFrame()) {
    } else if (overlay::externalActive()) {
        overlay::pollHotkeys();
    } else {
        overlay::draw(device);
    }
    // overlay::draw polled the hotkeys (keys::poll, once a frame).
    const bool reload = overlay::consumeReloadRequest() | keys::take(keys::Action::Reload);
    if (reload) {
        g_pipelineFailed = false;
        g_pipeline.reloadShaders(device);
        releaseSideB(); // starts again from the reloaded shaders
    }

    if (tracer::tracing() || g_screenshotNumber >= 0) {
        // Screenshot of the final frame (effects + HUD), for checking results in game. Taken at the
        // frame end when there is one (onFrameEnd); here only without it.
        hook::InternalScope internal;
        IDirect3DSurface9* backBuffer = nullptr;
        if (SUCCEEDED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer)) && backBuffer) {
            if (g_screenshotNumber >= 0) {
                writeScreenshot(device, backBuffer);
            } else {
                capture::saveSurface(device, backBuffer, log::dataDir() + L"\\present.bmp");
            }
            backBuffer->Release();
        }
        g_screenshotNumber = -1;
    }
    runDevAutomation(device);
    {
        // Back in the menu: an Author's Shader ends with its map, your own look is back (else
        // it stayed until the next map). Only when no map is open any more: switching maps
        // lets go of the old one too, and the next map's load decides then. The same map open
        // again without a new load (its decoration kept) gets its look back.
        static int s_closes = 0, s_loadsAtClose = -1;
        if (engine::mapCloses() != s_closes) {
            s_closes = engine::mapCloses();
            if (!engine::mapOpen() && s_loadsAtClose < 0) {
                TMVS_LOG("engine: map closed");
                s_loadsAtClose = engine::mapLoads();
                Config::get().onMapOpen(std::string());
                Config::get().onMapComments(std::string());
            }
        }
        if (s_loadsAtClose >= 0 && engine::mapOpen()) {
            if (engine::mapLoads() == s_loadsAtClose) {
                TMVS_LOG("engine: the same map open again");
                Config::get().onMapOpen(engine::currentMapUid());
                Config::get().onMapComments(engine::mapComments());
            }
            s_loadsAtClose = -1;
        }
    }
    Config::get().tick();
    if (keys::take(keys::Action::Trace)) tracer::arm();
    if (keys::take(keys::Action::Capture) && modules::on(modules::kCapture)) {
        // Photo mode: a photo without the HUD (Shift: hi-res) instead of a .tmcap capture.
        if (photo::active()) photo::request(keys::shiftHeld());
        else g_capturePending = true;
    }
    // One capture in flight (its copies are 100-200 MB): the next is taken once the writer has
    // the last one on disk. Pressed again meanwhile: still one more.
    if (g_capturePending) {
        static bool s_waitLogged = false;
        if (!capwriter::busy()) {
            g_capturePending = false;
            g_captureRequested = true;
            s_waitLogged = false;
        } else if (!s_waitLogged) {
            s_waitLogged = true;
            TMVS_LOG("capture: F12 waits until the last capture is written");
        }
    }
    // Horizon Host: a capture that will read the back buffer at the Present (no frame end here: the
    // game without engine hooks, the VR mod) would find Horizon's interface on it. The host is asked to
    // draw nothing from the request on, every frame until it is done. Photos and the F12 screenshot
    // with the frame end, the clips and the video export never need it (read before Horizon draws).
    const bool presentCapture = g_captureRequested || g_screenshotNumber >= 0 || photo::pending() || photo::tiling();
    // Hosted by Horizon (TMVS 2.0 modules): every capture reads before Horizon draws, so its interface is
    // never in one. Its capture flag still goes on for photo mode and the video export: its bar and the
    // windows set to "Hide in photos and videos" leave the screen while a photo or video is made.
    // Our own menu open (standalone next to the host, or the hosted F8): Horizon draws its widgets after us and they
    // covered the menu (its Records widget). The host is asked to hide them while it is open: the photo flag
    // (host 0.3.4 / module ABI 1.10) and, for an older host next to us, the capture flag (it then draws nothing).
    // Not while Horizon's own menu is open: ours gives way to it then, and it must stay visible.
    const bool menuOpen = (modules::hosted() ? overlay::hostedMenuOpen() : Config::get().showOverlay) && !horizon::menuOpen();
    if (modules::hosted()) horizon::capture(presentCapture || photo::active() || g_exporting);
    else horizon::capture((!frameEndRead && presentCapture) || menuOpen);
    // Photo mode and the video export: every Horizon widget, panel and toast leaves the screen (the game's HUD is off
    // too), hosted or next to the host; the menu still opens. Captures read before Horizon draws, so this is what the
    // player sees, not what is recorded.
    // TMVS's own full menu inside Horizon (the hosted F8): Horizon draws its widgets after us, so they covered the
    // menu (its Records widget at the edge). While it is open they leave the screen the way they do for photo mode.
    horizon::photoMode(photo::active() || g_exporting || menuOpen);
}

} // namespace

void setModule(HMODULE module) {
    g_module = module;
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(module, path, MAX_PATH);
    g_moduleDir = path;
    size_t slash = g_moduleDir.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        g_moduleIsD3d9 = _wcsicmp(g_moduleDir.c_str() + slash + 1, L"d3d9.dll") == 0;
        g_moduleDir.resize(slash);
    }
}

const std::wstring& moduleDir() {
    return g_moduleDir;
}

namespace {

bool g_passive = false;
hook::DeviceCallbacks g_deviceCallbacks;

DWORD WINAPI retryHooks(LPVOID) {
    for (int attempt = 2; attempt <= 20; attempt++) {
        Sleep(1000);
        if (hook::install(g_deviceCallbacks)) return 0;
    }
    TMVS_LOG("hook: failed to hook Direct3D 9");
    return 0;
}

// 30 s after the start without the game's device: the menu and the effects can't start, and the log
// said nothing (jiink's report, issue #14: Competition Patch from the mod loader, no menu, no effects,
// no error). Names the other mods loaded in the game, the likely cause.
DWORD WINAPI watchForDevice(LPVOID) {
    Sleep(30000);
    if (g_device) return 0;
    wchar_t windows[MAX_PATH] = {};
    const UINT windowsLength = GetWindowsDirectoryW(windows, MAX_PATH);
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&watchForDevice), &self);
    HMODULE modules[512];
    DWORD bytes = 0;
    std::string others;
    if (K32EnumProcessModules(GetCurrentProcess(), modules, sizeof(modules), &bytes)) {
        const DWORD count = (std::min)(bytes / static_cast<DWORD>(sizeof(HMODULE)), static_cast<DWORD>(512));
        for (DWORD i = 1; i < count; i++) { // 0 is the game's exe
            if (modules[i] == self) continue;
            wchar_t path[MAX_PATH] = {};
            if (!GetModuleFileNameW(modules[i], path, MAX_PATH)) continue;
            if (windowsLength && _wcsnicmp(path, windows, windowsLength) == 0) continue; // Windows' own
            const wchar_t* name = wcsrchr(path, L'\\');
            char narrow[MAX_PATH] = {};
            WideCharToMultiByte(CP_UTF8, 0, name ? name + 1 : path, -1, narrow, MAX_PATH, nullptr, nullptr);
            if (!others.empty()) others += ", ";
            others += narrow;
        }
    }
    TMVS_LOG("hook: no game device 30 s after the start: the menu and the effects can't start. Another mod probably creates or "
             "wraps the game's Direct3D device before this one sees it; other DLLs in the game: %s. Try turning the other mods "
             "off one by one in the mod loader.", others.empty() ? "none found" : others.c_str());
    return 0;
}

// Map load: light a day or sunset map at midnight when its look will have a night sky (the
// sky replaces the sun anyway; the game's own night has no baked sun to take out).
// The map's mood comes from the same time of day (see processScene), so the look decided here
// is the one the map gets.
bool nightFor(float dayTime, bool log) {
    const Config& config = Config::get();
    const Mood mood = moodOfDayTime(dayTime);
    if (mood == Mood::Night) return false; // a night map already
    const bool night = Pipeline::skyReplacesSun(config.lookForMood(mood));
    if (!night && log) TMVS_LOG("config: real night: the %s look has no night sky", moodName(mood));
    return night;
}

bool nightAtLoad(float dayTime) {
    // The map being loaded, before its look is decided: a preset picked on another map ends here.
    const std::string uid = engine::loadingMapUid();
    if (!uid.empty()) Config::get().onMapOpen(uid);
    const Settings& s = Config::get().settings;
    if (!s.enabled || !s.gameNight) {
        TMVS_LOG("config: real night off (setting)");
        return false;
    }
    return nightFor(dayTime, true);
}

// Resource packs, at map load (the load screen, then the decoration): the environment mod the
// menu chose for this environment and mood. A map with its own mod keeps it unless "Also
// replace a map's own mod" is on (also for None). Works with the effects off too: it is the
// game's own texture swap.
engine::ModPackAnswer modPackAnswer(const engine::ModPackAsk& ask) {
    engine::ModPackAnswer answer;
    if (!modules::on(modules::kPacks)) return answer; // TMVS 2.0 modules: Packs off or not loaded, the maps' own mods
    const Config& config = Config::get();
    const std::string choice = modpack::choiceFor(config, ask.environment, ask.decoration, answer.note);
    if (choice.empty()) return answer;
    if (ask.mapMod && !config.packReplaceMapMod) {
        answer.note = (answer.note.empty() ? "" : answer.note + ", ") + "kept: \"Also replace a map's own mod\" is off";
        return answer;
    }
    if (choice == modpack::kNone) {
        answer.kind = engine::ModPackAnswer::None;
        return answer;
    }
    answer.kind = engine::ModPackAnswer::Pack;
    const int n = MultiByteToWideChar(CP_UTF8, 0, choice.c_str(), static_cast<int>(choice.size()), nullptr, 0);
    answer.file.assign(n > 0 ? n : 0, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, choice.c_str(), static_cast<int>(choice.size()), &answer.file[0], n);
    return answer;
}

// EngineMoon, at map load: on a night map (its own night or lit at midnight) whose look has the
// black hole, the game's own moon (its baked light and shadows, glints, the car) shines from the
// black hole instead of from the side, or is off. Decided with the look of the map's mood, as
// real night is; an Author's Shader read later doesn't change it.
bool moonAtLoad(float dayTime, bool litAtNight, engine::MoonLight& moon) {
    const Settings& s = Config::get().settings;
    if (!s.enabled || s.engineMoon == 0 || dayTime < 0.0f) return false;
    const Mood mood = moodOfDayTime(dayTime);
    if (!litAtNight && mood != Mood::Night) return false; // the game's sun lights this map
    const Settings look = Config::get().lookForMood(mood);
    if (!Pipeline::blackHoleLights(look)) {
        TMVS_LOG("config: engine moon: the %s look has no black hole, the game's moon stays", moodName(mood));
        return false;
    }
    moon.mode = s.engineMoon;
    Pipeline::blackHoleDirection(look, moon.toward);
    // Not from below the horizon (BlackHoleElevation goes down to -10): the ground would shade
    // everything and light the undersides. At least 3 degrees up.
    const float minUp = 0.0523f;
    if (moon.toward[1] < minUp) {
        const float flat = sqrtf(moon.toward[0] * moon.toward[0] + moon.toward[2] * moon.toward[2]);
        const float k = flat > 1e-4f ? sqrtf(1.0f - minUp * minUp) / flat : 0.0f;
        moon.toward[0] *= k;
        moon.toward[2] *= k;
        moon.toward[1] = flat > 1e-4f ? minUp : 1.0f;
    }
    return true;
}

// Real night switched in the menu, or a look picked with or without a night sky while a map
// runs: the map is relit now, not at the next one. It follows the look that is on (also an
// Author's Shader, read after the map's light was set up), once that has held for 1.5 s
// (transitions glide). The menu's hover preview never relights: it only changes the look drawn
// (processScene's `effective`), not Config::settings (a relight is too costly to follow a
// pointer, and the lightmap baked at load stays anyway). Only in gameplay (the
// weather of a map that was left may be gone); F7 (shaders off to compare) doesn't relight.
void relightOnSwitch(const Settings& s) {
    static double s_since = -1.0;
    static bool s_failed = false;
    const float dayTime = engine::mapDayTime();
    if (!g_gameplayThisFrame || dayTime < 0.0f) {
        s_since = -1.0;
        return;
    }
    const bool want = s.gameNight && moodOfDayTime(dayTime) != Mood::Night && Pipeline::skyReplacesSun(s);
    if (want == engine::mapLitAtNight()) {
        s_since = -1.0;
        s_failed = false;
        return;
    }
    if (s_failed) return;
    if (s_since < 0.0) s_since = seconds();
    if (seconds() - s_since < 1.5) return;
    s_since = -1.0;
    // Why the map changes its light now (the engine's line says to which time of day).
    TMVS_LOG("config: real night %s: the look on now (%s) has %s", want ? "on" : "off", Config::get().preset.c_str(),
             want ? "a night sky" : (s.gameNight ? "no night sky" : "real night off"));
    if (!engine::relightNight(want)) {
        s_failed = true;
        TMVS_LOG("config: real night: this map can't be relit now (next map)");
    }
}

void bootOnce() {
    QueryPerformanceFrequency(&g_frequency);
    QueryPerformanceCounter(&g_startTime);
    // The older games (TrackMania Nations ESWC, Sunrise, Original): each its own log, so a TMNF start
    // doesn't move it to *.prev.log (the settings and presets in the same folder are shared).
    if (const wchar_t* name = engine::legacyLogName()) log::setFileName(name);
    TMVS_LOG("TM Vibrant Shaders %s starting (%s)", TM_SHADERS_VERSION_A, ownKind());
    TMVS_LOG("exclusive: this copy runs (%s); another copy of TM Vibrant Shaders in this game (the Horizon modules or the "
             "standalone DLL) stays passive", ownKind());
    loadDevOptions();
    Config::get().load();
    misc::boot();
    lut::writeBuiltInLooks();
    gameshaders::install();

    engine::Callbacks engineCallbacks;
    engineCallbacks.frameBegin = onFrameBegin;
    engineCallbacks.cameraBegin = onCameraBegin;
    engineCallbacks.cameraEnd = onCameraEnd;
    engineCallbacks.overlayBegin = onOverlayBegin;
    engineCallbacks.overlayEnd = onOverlayEnd;
    engineCallbacks.frameEnd = onFrameEnd;
    engine::install(engineCallbacks);
    // One of the older games, but not its supported exe: nothing is hooked, Direct3D is only passed
    // on (src/proxy.cpp), the game runs as without the mod.
    const char* refusal = nullptr;
    if (engine::exeRefused(&refusal)) {
        proxy::systemD3D9(); // decides what is passed on to
        TMVS_LOG("passive: %s; Direct3D is passed on to %s", refusal, proxy::d3d9Source()[0] ? proxy::d3d9Source() : "the system's d3d9.dll");
        return;
    }
    engine::setNightAtLoad(nightAtLoad);
    videofile::install();
    videofile::FrameSource frames;
    frames.deliver = ownDeliver;
    frames.written = ownWritten;
    frames.ready = ownReady;
    frames.flush = ownFlushAll;
    frames.gameImage = horizonWidgetsIntoGameImage;
    videofile::setFrameSource(frames);
    engine::setMoonAtLoad(moonAtLoad);
    engine::setModPackChooser(modPackAnswer);

    hook::DeviceCallbacks deviceCallbacks;
    deviceCallbacks.adjustPresentParams = onAdjustPresentParams;
    deviceCallbacks.deviceCreated = onDeviceCreated;
    deviceCallbacks.present = onPresent;
    deviceCallbacks.preReset = onPreReset;
    deviceCallbacks.postReset = onPostReset;
    deviceCallbacks.setDepthStencil = onSetDepthStencil;
    deviceCallbacks.setRenderTarget = onSetRenderTarget;
    deviceCallbacks.createDepthStencil = onCreateDepthStencil;
    deviceCallbacks.setTransform = onSetTransform;
    deviceCallbacks.setLight = onSetLight;
    deviceCallbacks.clear = onClear;
    deviceCallbacks.createPixelShader = onCreatePixelShader;
    deviceCallbacks.draw = onDraw;
    deviceCallbacks.drawDone = onDrawDone;
    deviceCallbacks.redrawBegin = onRedrawBegin;
    deviceCallbacks.redrawEnd = onRedrawEnd;
    deviceCallbacks.drawIndexed = onDrawIndexed;
    deviceCallbacks.skipDraw = onSkipDraw;
    deviceCallbacks.setViewport = onSetViewport;
    deviceCallbacks.getViewport = onGetViewport;
    deviceCallbacks.setScissorRect = onSetScissorRect;
    deviceCallbacks.getScissorRect = onGetScissorRect;
    deviceCallbacks.clearRects = onClearRects;
    deviceCallbacks.lateDraw = onLateDraw;
    deviceCallbacks.stretchRects = onStretchRects;
    deviceCallbacks.otherModRenderTarget = onOtherModRenderTarget;
    g_deviceCallbacks = deviceCallbacks;
    if (modules::hosted()) {
        // TMVS 2.0 as Horizon modules: Horizon Host's Direct3D hook hands over the device, its Present and
        // Reset (src/modules/hostbridge.cpp). The clips start with the Capture module (startClips).
        hook::installHosted(deviceCallbacks);
        if (HANDLE watch = CreateThread(nullptr, 0, watchForDevice, nullptr, 0, nullptr)) CloseHandle(watch);
        return;
    }
    // Never block the caller (possibly the game's main thread) on retries.
    if (!hook::install(deviceCallbacks)) {
        HANDLE thread = CreateThread(nullptr, 0, retryHooks, nullptr, 0, nullptr);
        if (thread) CloseHandle(thread);
    }
    if (HANDLE watch = CreateThread(nullptr, 0, watchForDevice, nullptr, 0, nullptr)) CloseHandle(watch);
    TMVS_LOG("d3d9: the mod creates its Direct3D 9 with %s", proxy::d3d9Source()[0] ? proxy::d3d9Source() : "nothing yet");
    // Clips after the device hook: its settings file and the folder scan took 20-30 ms that the
    // device hook waited for (1.4.3 had none of it before the hook).
    clips::boot(clips::Host::Tmvs);
    clips::setInternalCalls(hook::beginInternal, hook::endInternal);
    clips::setGpuMarks(perflog::clipsSpan);
}

} // namespace

bool claimInstance() {
    wchar_t name[64];
    swprintf(name, 64, L"Local\\TMVibrantShaders_%lu", GetCurrentProcessId());
    HANDLE mutex = CreateMutexW(nullptr, FALSE, name); // kept open for the life of the process
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);
        g_passive = true;
    }
    // Which copy won, for the other one's log (TMVS 2.0: the Horizon modules' tmvs-core.dll and the
    // standalone DLL are both TM Vibrant Shaders; only one may run): a small named mapping with its kind.
    if (!g_passive) {
        swprintf(name, 64, L"Local\\TMVibrantShaders_Owner_%lu", GetCurrentProcessId());
        if (HANDLE owner = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 64, name)) { // kept open
            if (char* text = static_cast<char*>(MapViewOfFile(owner, FILE_MAP_WRITE, 0, 0, 64))) {
                strncpy_s(text, 64, ownKind(), _TRUNCATE);
                UnmapViewOfFile(text);
            }
        }
    }
    return !g_passive;
}

std::string activeOwner() {
    wchar_t name[64];
    swprintf(name, 64, L"Local\\TMVibrantShaders_Owner_%lu", GetCurrentProcessId());
    std::string kind;
    if (HANDLE owner = OpenFileMappingW(FILE_MAP_READ, FALSE, name)) {
        if (const char* text = static_cast<const char*>(MapViewOfFile(owner, FILE_MAP_READ, 0, 0, 64))) {
            kind.assign(text, strnlen(text, 63));
            UnmapViewOfFile(text);
        }
        CloseHandle(owner);
    }
    return kind.empty() ? std::string("another copy of TM Vibrant Shaders (1.5 or older)") : kind;
}

void startClips() {
    static bool s_started = false;
    if (s_started || g_passive) return;
    s_started = true;
    clips::boot(clips::Host::Tmvs);
    clips::setInternalCalls(hook::beginInternal, hook::endInternal);
    clips::setGpuMarks(perflog::clipsSpan);
}

bool active() {
    return !g_passive;
}

namespace {
volatile LONG g_bootState = 0; // 0 not started, 1 booting, 2 done
} // namespace

bool booted() {
    return g_bootState == 2;
}

void ensureBooted() {
    volatile LONG& state = g_bootState;
    static DWORD bootThread = 0;
    if (g_passive || state == 2) return;
    if (InterlockedCompareExchange(&state, 1, 0) == 0) {
        bootThread = GetCurrentThreadId();
        bootOnce();
        InterlockedExchange(&state, 2);
        return;
    }
    if (bootThread == GetCurrentThreadId()) return; // re-entered: the boot itself creates Direct3D
    for (int waited = 0; state != 2 && waited < 5000; waited++) Sleep(1);
}

void boot() {
    ensureBooted();
    // The HLSL compiled while the mod runs, compiled here ahead (this thread is the plugin's own;
    // the game is not waiting for it): the first shaded frame took 1.4 s, most of it compiling
    // the trail's and the height map's vertex shaders, and every device reset compiled them again.
    if (g_passive) return;
    LARGE_INTEGER t0, t1, f;
    QueryPerformanceCounter(&t0);
    std::vector<gfx::ShaderSource> shaders;
    Pipeline::runtimeShaders(shaders);
    casters::runtimeShaders(shaders);
    gfx::precompile(shaders);
    QueryPerformanceCounter(&t1);
    QueryPerformanceFrequency(&f);
    TMVS_LOG("boot: %u shaders compiled ahead in %.0f ms", static_cast<unsigned>(shaders.size()),
             static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart));
}

void shutdown() {
    horizon::release();
    clips::shutdown();
    capwriter::shutdown();
    overlay::shutdown();
    audio::shutdown();
    engine::restoreBlockDetail();
    engine::restoreGrassReach();
    hook::remove();
}

} // namespace plugin
} // namespace tmshaders
