#include "perflog.h"
#include "engine.h"
#include "perfcpu.h"
#include "gfx.h"
#include "log.h"
#include "pipeline.h"
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace tmshaders {
namespace perflog {
namespace {

constexpr int kSets = 4;            // frames in flight (the game lets the GPU run up to 3 behind)
constexpr unsigned kWindow = 2000;  // shaded frames per log line
constexpr int kStamps = static_cast<int>(Mark::Count) + 1; // the marks, then Present
constexpr int kPresent = static_cast<int>(Mark::Count);
constexpr int kTopPasses = 8;
constexpr int kClipSpans = 4;       // the clips' GPU work a frame (the frame end's copy, the grab at Present)
constexpr int kCameraSpans = 24;    // the game's other cameras a frame (6 cube faces, reflections, ...)
constexpr int kCameraKinds = static_cast<int>(CameraKind::Count);

struct QuerySet {
    IDirect3DQuery9* disjoint = nullptr;
    IDirect3DQuery9* frequency = nullptr;
    IDirect3DQuery9* stamps[kStamps] = {};
    bool issued[kStamps] = {};
    // The clips' spans (clipsSpan), each a begin and an end; `inside`: within the mod's span (the
    // scene's copy of "Without HUD"), not taken off the rest again.
    IDirect3DQuery9* clipStamps[kClipSpans * 2] = {};
    bool clipInside[kClipSpans] = {};
    int clipSpans = 0;
    bool clipOpen = false;
    // MSAA's resolve (msaaSpan): before and after.
    IDirect3DQuery9* msaaStamps[2] = {};
    bool msaaIssued[2] = {};
    // The game's other cameras (otherCamera), each a begin and an end, and their kind.
    IDirect3DQuery9* cameraStamps[kCameraSpans * 2] = {};
    int cameraKind[kCameraSpans] = {};
    int cameraSpans = 0;
    bool cameraOpen = false;
    bool pending = false;
    unsigned frame = 0;
};

QuerySet g_sets[kSets];
int g_current = -1;       // the set this frame's marks go to, -1 none
int g_next = 0;
// Every Present counts (also the frames left unmeasured while the GPU was too far behind): only two
// sets of consecutive frames make a Present-to-Present span. Counting only the measured frames made
// one span of several frames whenever sets were skipped (the "rest" of the GPU frame came out longer
// than the whole frame, e.g. 17 ms at 153 FPS while recording clips).
unsigned g_frame = 0;
bool g_failed = false;     // no timestamp queries on this device
bool g_gpuStamps = true;   // setGpuTimestamps
UINT64 g_lastPresent = 0;  // the last resolved frame's Present stamp
unsigned g_lastPresentFrame = 0;
bool g_havePresent = false;

struct Window {
    unsigned shaded = 0;
    double frameMs = 0.0;            // CPU: Present to Present, shaded frames
    double gameMs = 0.0, modMs = 0.0, gpuFrameMs = 0.0;
    unsigned game = 0, mod = 0, gpuFrames = 0;
    double clipsMs = 0.0, clipsOutsideMs = 0.0; // the clips' GPU spans, summed over the resolved frames
    unsigned clipFrames = 0;                     // resolved frames (with or without clips' work)
    double cpuMs = 0.0;              // the pipeline's render calls
    double castersFrom = -1.0;       // casters::cpuMs at the window's start
    double pipelineMs = 0.0;
    double gameCpuMs = 0.0;          // the main camera on the CPU (frames that have it)
    unsigned gameCpu = 0;
    unsigned scaledFrames = 0;       // RenderScale below 1 in the main camera
    double scaleSum = 0.0;
    unsigned msaaFrames = 0;         // MSAA in the main camera
    int msaaSamples = 0;
    double msaaCopies = 0.0, msaaDraws = 0.0, msaaCpuMs = 0.0, msaaMb = 0.0;
    double msaaResolveMs = 0.0;
    unsigned msaaResolves = 0;
    // The game besides its main camera: its other cameras (GPU over the resolved frames, CPU and count
    // over the shaded ones), the GPU from the last Present to the main camera and from the shaded image
    // to Present.
    double cameraGpuMs[kCameraKinds] = {}, cameraCpuMs[kCameraKinds] = {}, cameraCount[kCameraKinds] = {};
    double beforeMs = 0.0, afterMs = 0.0;
    unsigned beforeFrames = 0, afterFrames = 0;
    std::vector<double> passes;
} g_window;
LARGE_INTEGER g_lastFrame{};
double g_toMs = 0.0;
double g_frameCpu = 0.0; // this frame's addCpu
// This frame's main camera on the CPU: from GameBegin to GameEnd (the first camera only).
LARGE_INTEGER g_gameCpuBegin{};
bool g_gameCpuOpen = false, g_gameCpuDone = false;
double g_frameGameCpu = -1.0; // ms, -1 none
float g_frameScale = 0.0f;    // RenderScale of this frame's main camera, 0 full size
struct MsaaFrame {
    int samples = 0; // 0: no MSAA this frame
    unsigned copies = 0, draws = 0;
    double cpuMs = 0.0, mb = 0.0;
} g_frameMsaa;
// This frame's other cameras on the CPU (otherCamera).
double g_frameCameraCpu[kCameraKinds] = {};
unsigned g_frameCameras[kCameraKinds] = {};
LARGE_INTEGER g_cameraCpuBegin{};
int g_cameraCpuKind = -1;
int g_cameraNesting = 0;

double qpcToMs() {
    if (g_toMs == 0.0) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        g_toMs = 1000.0 / static_cast<double>(f.QuadPart);
    }
    return g_toMs;
}

void releaseSet(QuerySet& s) {
    gfx::release(s.disjoint);
    gfx::release(s.frequency);
    for (auto& q : s.stamps) gfx::release(q);
    for (auto& q : s.clipStamps) gfx::release(q);
    for (auto& q : s.msaaStamps) gfx::release(q);
    for (auto& q : s.cameraStamps) gfx::release(q);
    s.cameraSpans = 0;
    s.cameraOpen = false;
    s.clipSpans = 0;
    s.clipOpen = false;
    s.pending = false;
}

bool ensureSet(IDirect3DDevice9* device, QuerySet& s) {
    if (s.disjoint) return true;
    bool ok = SUCCEEDED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMPDISJOINT, &s.disjoint)) &&
              SUCCEEDED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ, &s.frequency));
    for (auto& q : s.stamps) ok = ok && SUCCEEDED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &q));
    for (auto& q : s.clipStamps) ok = ok && SUCCEEDED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &q));
    for (auto& q : s.msaaStamps) ok = ok && SUCCEEDED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &q));
    for (auto& q : s.cameraStamps) ok = ok && SUCCEEDED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &q));
    if (!ok) releaseSet(s);
    return ok;
}

// The set's results if they are there (never waits).
void resolve(QuerySet& s) {
    if (!s.pending) return;
    BOOL disjoint = TRUE;
    UINT64 frequency = 0;
    UINT64 t[kStamps] = {};
    if (s.disjoint->GetData(&disjoint, sizeof(disjoint), 0) != S_OK) return;
    if (s.frequency->GetData(&frequency, sizeof(frequency), 0) != S_OK) return;
    for (int i = 0; i < kStamps; i++) {
        if (s.issued[i] && s.stamps[i]->GetData(&t[i], sizeof(UINT64), 0) != S_OK) return;
    }
    UINT64 c[kClipSpans * 2] = {};
    for (int i = 0; i < s.clipSpans * 2; i++) {
        if (s.clipStamps[i]->GetData(&c[i], sizeof(UINT64), 0) != S_OK) return;
    }
    UINT64 m[2] = {};
    const bool msaa = s.msaaIssued[0] && s.msaaIssued[1];
    for (int i = 0; msaa && i < 2; i++) {
        if (s.msaaStamps[i]->GetData(&m[i], sizeof(UINT64), 0) != S_OK) return;
    }
    UINT64 cam[kCameraSpans * 2] = {};
    for (int i = 0; i < s.cameraSpans * 2; i++) {
        if (s.cameraStamps[i]->GetData(&cam[i], sizeof(UINT64), 0) != S_OK) return;
    }
    s.pending = false;
    if (disjoint || frequency == 0) {
        g_havePresent = false;
        return;
    }
    const double toMs = 1000.0 / static_cast<double>(frequency);
    g_window.clipFrames++;
    for (int i = 0; i < s.clipSpans; i++) {
        if (c[i * 2 + 1] < c[i * 2]) continue;
        const double ms = static_cast<double>(c[i * 2 + 1] - c[i * 2]) * toMs;
        g_window.clipsMs += ms;
        if (!s.clipInside[i]) g_window.clipsOutsideMs += ms;
    }
    if (msaa && m[1] >= m[0]) {
        g_window.msaaResolveMs += static_cast<double>(m[1] - m[0]) * toMs;
        g_window.msaaResolves++;
    }
    for (int i = 0; i < s.cameraSpans; i++) {
        if (cam[i * 2 + 1] >= cam[i * 2]) g_window.cameraGpuMs[s.cameraKind[i]] += static_cast<double>(cam[i * 2 + 1] - cam[i * 2]) * toMs;
    }
    const int begin = static_cast<int>(Mark::GameBegin), gameEnd = static_cast<int>(Mark::GameEnd), modEnd = static_cast<int>(Mark::ModEnd);
    if (s.issued[begin] && s.issued[gameEnd] && t[gameEnd] >= t[begin]) {
        g_window.gameMs += static_cast<double>(t[gameEnd] - t[begin]) * toMs;
        g_window.game++;
    }
    if (s.issued[gameEnd] && s.issued[modEnd] && t[modEnd] >= t[gameEnd]) {
        g_window.modMs += static_cast<double>(t[modEnd] - t[gameEnd]) * toMs;
        g_window.mod++;
    }
    if (s.issued[kPresent]) {
        if (g_havePresent && s.frame == g_lastPresentFrame + 1 && t[kPresent] > g_lastPresent && s.issued[begin]) {
            g_window.gpuFrameMs += static_cast<double>(t[kPresent] - g_lastPresent) * toMs;
            g_window.gpuFrames++;
            if (t[begin] >= g_lastPresent) {
                g_window.beforeMs += static_cast<double>(t[begin] - g_lastPresent) * toMs;
                g_window.beforeFrames++;
            }
        }
        if (s.issued[modEnd] && t[kPresent] >= t[modEnd]) {
            g_window.afterMs += static_cast<double>(t[kPresent] - t[modEnd]) * toMs;
            g_window.afterFrames++;
        }
        g_lastPresent = t[kPresent];
        g_lastPresentFrame = s.frame;
        g_havePresent = true;
    }
}

// The game's Cpu/Gpu synchro, logged when it is first known and when it changes: with "Immediate"
// (the default) the CPU waits after every frame until the GPU has finished it, so every millisecond
// of GPU work (the mod's passes too) lands on the frame time.
void checkGpuSync() {
    static std::string s_logged;
    const engine::GpuSync sync = engine::gpuSync();
    if (!sync.known) return;
    const std::string name = engine::gpuSyncName(sync);
    if (name == s_logged) return;
    s_logged = name;
    if (sync.none) {
        TMVS_LOG("perf: the game's Cpu/Gpu synchro is None: the CPU never waits for the GPU (the driver lets it run up to 3 frames ahead)");
    } else if (sync.frames == 0 && !sync.half) {
        TMVS_LOG("perf: the game's Cpu/Gpu synchro is Immediate: after every frame the CPU waits until the GPU has finished it, so the GPU's "
                 "time (the mod's passes too) adds to the frame time; \"1 Frame\" (the game's launcher, Advanced) lets the next frame start "
                 "meanwhile (docs/performance.md, \"Cpu/Gpu synchro\")");
    } else {
        TMVS_LOG("perf: the game's Cpu/Gpu synchro is %s: the CPU runs at most %d%s frame%s ahead of the GPU", name.c_str(), sync.frames,
                 sync.half ? " and a half" : "", sync.frames == 1 && !sync.half ? "" : "s");
    }
}

// The CPU side of the line (perfcpu.h): the game's thread from frame to frame.
std::string cpuSplit(double pipelineMs, double recordingMs) {
    const perfcpu::Totals& t = perfcpu::tracker().totals();
    if (t.cycles == 0) return std::string();
    const double c = static_cast<double>(t.cycles);
    const auto phase = [&](perfcpu::Phase p) { return t.phase[static_cast<int>(p)] / c; };
    const auto mod = [&](perfcpu::Phase p) { return t.mod[static_cast<int>(p)] / c; };
    using perfcpu::Phase;
    const double tmvs = t.modTotal() / c + recordingMs;
    const double blocked = t.blocked / c;
    char out[512];
    if (!t.marks) {
        // No engine hooks: Present to Present, the mod's scopes and the rest.
        snprintf(out, sizeof(out), "CPU ms a frame: game and the rest %.2f, TMVS %.2f (pipeline %.2f, caster recording %.2f; blocked %.2f)",
                 std::max(0.0, phase(Phase::Logic) - mod(Phase::Logic) - recordingMs), tmvs, pipelineMs, recordingMs, blocked);
        return out;
    }
    char present[96];
    if (t.presentCalls > 0) snprintf(present, sizeof(present), "Present %.2f, the rest the game's wait for the GPU", t.presentCall / t.presentCalls);
    else snprintf(present, sizeof(present), "Present, Horizon Host and the game's wait for the GPU");
    snprintf(out, sizeof(out),
             "CPU ms a frame: game logic %.2f, game rendering %.2f, TMVS %.2f (pipeline %.2f, caster recording %.2f, at the frame end %.2f; "
             "blocked %.2f), frame end %.2f (%s), frame start %.2f",
             std::max(0.0, phase(Phase::Logic) - mod(Phase::Logic)), std::max(0.0, phase(Phase::Render) - mod(Phase::Render) - recordingMs), tmvs,
             pipelineMs, recordingMs, mod(Phase::End), blocked, std::max(0.0, phase(Phase::End) - mod(Phase::End)), present,
             std::max(0.0, phase(Phase::Begin) - mod(Phase::Begin)));
    return out;
}

void logWindow(const Pipeline& pipeline, double castersCpuMs) {
    Window& w = g_window;
    const double n = w.shaded ? static_cast<double>(w.shaded) : 1.0;
    const double frameMs = w.frameMs / n;
    std::string top;
    std::vector<int> order;
    for (int p = 0; p < static_cast<int>(w.passes.size()); p++) {
        if (strcmp(Pipeline::passName(p), "Casters") != 0) order.push_back(p);
    }
    std::sort(order.begin(), order.end(), [&](int a, int b) { return w.passes[a] > w.passes[b]; });
    char item[64];
    for (int i = 0; i < kTopPasses && i < static_cast<int>(order.size()) && w.passes[order[i]] / n >= 0.005; i++) {
        snprintf(item, sizeof(item), "%s%s %.2f", top.empty() ? "" : ", ", Pipeline::passName(order[i]), w.passes[order[i]] / n);
        top += item;
    }
    double casters = 0.0;
    for (int p = 0; p < static_cast<int>(w.passes.size()); p++) {
        if (!strcmp(Pipeline::passName(p), "Casters")) casters = w.passes[p] / n;
    }
    const double game = w.game ? w.gameMs / w.game : 0.0, mod = w.mod ? w.modMs / w.mod : 0.0;
    const double gpuFrame = w.gpuFrames ? w.gpuFrameMs / w.gpuFrames : 0.0;
    const double clips = w.clipFrames ? w.clipsMs / w.clipFrames : 0.0, clipsOutside = w.clipFrames ? w.clipsOutsideMs / w.clipFrames : 0.0;
    char clipsText[48] = "";
    if (w.clipsMs > 0.0) snprintf(clipsText, sizeof(clipsText), ", Instant replay %.2f", clips);
    const double recording = w.castersFrom >= 0.0 ? (castersCpuMs - w.castersFrom) / n : 0.0;
    checkGpuSync();
    const engine::GpuSync sync = engine::gpuSync();
    char syncText[64] = "";
    if (sync.known) snprintf(syncText, sizeof(syncText), ", Cpu/Gpu synchro %s", engine::gpuSyncName(sync));
    std::string cpu = cpuSplit(w.cpuMs / n, recording);
    if (cpu.empty()) {
        char fallback[160];
        snprintf(fallback, sizeof(fallback), "CPU ms a frame: mod %.2f, caster recording %.2f", w.cpuMs / n, recording);
        cpu = fallback;
    }
    // The game's main camera on the CPU, and the frames drawn with a render scale (only then).
    char extra[400];
    int used = snprintf(extra, sizeof(extra), "; game 3D drawing calls %.2f", w.gameCpu ? w.gameCpuMs / w.gameCpu : 0.0);
    if (w.scaledFrames > 0 && used > 0 && used < static_cast<int>(sizeof(extra))) {
        used += snprintf(extra + used, sizeof(extra) - used, "; render scale %.2f on %u of %u frames", w.scaleSum / w.scaledFrames,
                         w.scaledFrames, w.shaded);
    }
    // MSAA: what it costs besides the game's 3D span growing (compare that with Anti-aliasing Off).
    if (w.msaaFrames > 0 && used > 0 && used < static_cast<int>(sizeof(extra))) {
        const double f = static_cast<double>(w.msaaFrames);
        snprintf(extra + used, sizeof(extra) - used,
                 "; MSAA %dx on %u of %u frames: resolve %.2f ms GPU, %.0f of %.0f draws a frame drawn again into the readable depth (their "
                 "GPU time is in game 3D, CPU %.2f ms), %.0f MB video memory",
                 w.msaaSamples, w.msaaFrames, w.shaded, w.msaaResolves ? w.msaaResolveMs / w.msaaResolves : 0.0, w.msaaCopies / f, w.msaaDraws / f,
                 w.msaaCpuMs / f, w.msaaMb);
    }
    if (w.game == 0 && w.mod == 0) {
        TMVS_LOG("perf: %.0f FPS (%.2f ms a frame) over %u shaded frames%s; %s; no GPU timestamps%s", frameMs > 0.0 ? 1000.0 / frameMs : 0.0,
                 frameMs, w.shaded, syncText, cpu.c_str(), extra);
        return;
    }
    TMVS_LOG("perf: %.0f FPS (%.2f ms a frame) over %u shaded frames%s; %s; GPU ms a frame: game 3D %.2f, mod %.2f (passes %.2f: %s; "
             "caster maps %.2f)%s, rest of the GPU frame %.2f%s",
             frameMs > 0.0 ? 1000.0 / frameMs : 0.0, frameMs, w.shaded, syncText, cpu.c_str(), game, mod, w.pipelineMs / n, top.c_str(), casters,
             clipsText, gpuFrame > 0.0 ? std::max(0.0, gpuFrame - game - mod - clipsOutside) : 0.0, extra);
    // The rest, split: before the main camera (the game's other cameras, its shadow maps, the wait for
    // the CPU) and after the shaded image (the HUD, the menus, the mod's overlay). GPU spans include idle.
    const double resolved = w.clipFrames ? static_cast<double>(w.clipFrames) : 1.0;
    static const char* kKinds[kCameraKinds] = {"into cube maps", "into square targets", "into other targets"};
    std::string cameras;
    for (int k = 0; k < kCameraKinds; k++) {
        if (w.cameraCount[k] <= 0.0) continue;
        char part[160];
        snprintf(part, sizeof(part), "%s%.1f a frame %s: GPU %.2f, CPU %.2f", cameras.empty() ? "" : "; ", w.cameraCount[k] / n, kKinds[k],
                 w.cameraGpuMs[k] / resolved, w.cameraCpuMs[k] / n);
        cameras += part;
    }
    TMVS_LOG("perf: the game besides its 3D scene, ms a frame: GPU before its main camera %.2f, after the shaded image (HUD, menus) %.2f; "
             "its other cameras: %s",
             w.beforeFrames ? w.beforeMs / w.beforeFrames : 0.0, w.afterFrames ? w.afterMs / w.afterFrames : 0.0,
             cameras.empty() ? "none" : cameras.c_str());
}

} // namespace

void mark(IDirect3DDevice9*, Mark which) {
    // On the CPU: the frame's first main camera (also while the GPU timestamps skip a frame).
    if (which == Mark::GameBegin && !g_gameCpuOpen && !g_gameCpuDone) {
        QueryPerformanceCounter(&g_gameCpuBegin);
        g_gameCpuOpen = true;
    } else if (which == Mark::GameEnd && g_gameCpuOpen) {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        g_frameGameCpu = static_cast<double>(now.QuadPart - g_gameCpuBegin.QuadPart) * qpcToMs();
        g_gameCpuOpen = false;
        g_gameCpuDone = true;
    }
    if (g_current < 0) return;
    QuerySet& s = g_sets[g_current];
    const int i = static_cast<int>(which);
    if (s.issued[i]) return; // the first main camera of the frame only
    // Marks out of order (a second camera) don't count.
    if (which == Mark::GameEnd && !s.issued[static_cast<int>(Mark::GameBegin)]) return;
    if (which == Mark::ModEnd && !s.issued[static_cast<int>(Mark::GameEnd)]) return;
    s.stamps[i]->Issue(D3DISSUE_END);
    s.issued[i] = true;
}

void clipsSpan(IDirect3DDevice9*, bool begin) {
    if (g_current < 0) return;
    QuerySet& s = g_sets[g_current];
    if (begin) {
        if (s.clipOpen || s.clipSpans >= kClipSpans) return;
        s.clipStamps[s.clipSpans * 2]->Issue(D3DISSUE_END);
        // Between the main camera's end and the shaded image: inside the mod's span already.
        s.clipInside[s.clipSpans] = s.issued[static_cast<int>(Mark::GameEnd)] && !s.issued[static_cast<int>(Mark::ModEnd)];
        s.clipOpen = true;
    } else if (s.clipOpen) {
        s.clipStamps[s.clipSpans * 2 + 1]->Issue(D3DISSUE_END);
        s.clipOpen = false;
        s.clipSpans++;
    }
}

void msaaSpan(IDirect3DDevice9*, bool begin) {
    if (g_current < 0) return;
    QuerySet& s = g_sets[g_current];
    const int i = begin ? 0 : 1;
    if (s.msaaIssued[i] || (!begin && !s.msaaIssued[0])) return; // the first camera's only
    s.msaaStamps[i]->Issue(D3DISSUE_END);
    s.msaaIssued[i] = true;
}

void msaaCamera(int samples, unsigned copies, unsigned draws, double copyCpuMs, double megabytes) {
    if (g_frameMsaa.samples > 0) return; // the first main camera of the frame
    g_frameMsaa.samples = samples;
    g_frameMsaa.copies = copies;
    g_frameMsaa.draws = draws;
    g_frameMsaa.cpuMs = copyCpuMs;
    g_frameMsaa.mb = megabytes;
}

void otherCamera(IDirect3DDevice9*, bool begin, CameraKind kind) {
    const int k = static_cast<int>(kind);
    if (k < 0 || k >= kCameraKinds) return;
    if (begin) {
        if (g_cameraNesting++ > 0) return; // nested: the outer one counts
        g_cameraCpuKind = k;
        QueryPerformanceCounter(&g_cameraCpuBegin);
        g_frameCameras[k]++;
    } else if (g_cameraNesting > 0 && --g_cameraNesting > 0) {
        return;
    } else if (g_cameraCpuKind >= 0) {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        g_frameCameraCpu[g_cameraCpuKind] += static_cast<double>(now.QuadPart - g_cameraCpuBegin.QuadPart) * qpcToMs();
        g_cameraCpuKind = -1;
    } else {
        return;
    }
    if (g_current < 0) return;
    QuerySet& s = g_sets[g_current];
    if (begin) {
        if (s.cameraOpen || s.cameraSpans >= kCameraSpans) return;
        s.cameraStamps[s.cameraSpans * 2]->Issue(D3DISSUE_END);
        s.cameraKind[s.cameraSpans] = k;
        s.cameraOpen = true;
    } else if (s.cameraOpen) {
        s.cameraStamps[s.cameraSpans * 2 + 1]->Issue(D3DISSUE_END);
        s.cameraOpen = false;
        s.cameraSpans++;
    }
}

void addCpu(double ms) {
    g_frameCpu += ms;
}

void renderScaled(float scale) {
    g_frameScale = scale;
}

void frame(IDirect3DDevice9* device, const Pipeline& pipeline, bool shaded, double castersCpuMs) {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    const double frameMs = g_lastFrame.QuadPart ? static_cast<double>(now.QuadPart - g_lastFrame.QuadPart) * qpcToMs() : 0.0;
    g_lastFrame = now;
    g_frame++;
    perfcpu::tracker().present(now.QuadPart, shaded && frameMs > 0.0 && frameMs < 250.0);
    static unsigned s_syncCheck = 0;
    if (++s_syncCheck % 600 == 1) checkGpuSync();

    // This frame's set: Present closes it.
    if (g_current >= 0) {
        QuerySet& s = g_sets[g_current];
        if (s.clipOpen) { // never closed (a grab that returned early): left out
            s.clipOpen = false;
        }
        s.cameraOpen = false; // a camera still open at Present: left out
        s.stamps[kPresent]->Issue(D3DISSUE_END);
        s.issued[kPresent] = true;
        s.disjoint->Issue(D3DISSUE_END);
        s.frequency->Issue(D3DISSUE_END);
        s.pending = true;
        g_current = -1;
    }
    for (int k = 0; k < kSets; k++) resolve(g_sets[(g_next + k) % kSets]);

    // A shaded frame (loading screens and long stalls left out) counts towards the window.
    if (shaded && frameMs > 0.0 && frameMs < 250.0) {
        Window& w = g_window;
        if (w.castersFrom < 0.0) w.castersFrom = castersCpuMs;
        w.shaded++;
        w.frameMs += frameMs;
        w.cpuMs += g_frameCpu;
        w.pipelineMs += pipeline.totalTime();
        w.passes.resize(static_cast<size_t>(pipeline.passCount()), 0.0);
        for (int p = 0; p < pipeline.passCount(); p++) w.passes[p] += pipeline.passTime(p);
        if (g_frameGameCpu >= 0.0) {
            w.gameCpuMs += g_frameGameCpu;
            w.gameCpu++;
        }
        if (g_frameScale > 0.0f) {
            w.scaledFrames++;
            w.scaleSum += g_frameScale;
        }
        for (int k = 0; k < kCameraKinds; k++) {
            w.cameraCpuMs[k] += g_frameCameraCpu[k];
            w.cameraCount[k] += g_frameCameras[k];
        }
        if (g_frameMsaa.samples > 0) {
            w.msaaFrames++;
            w.msaaSamples = g_frameMsaa.samples;
            w.msaaCopies += g_frameMsaa.copies;
            w.msaaDraws += g_frameMsaa.draws;
            w.msaaCpuMs += g_frameMsaa.cpuMs;
            w.msaaMb = g_frameMsaa.mb;
        }
        if (w.shaded >= kWindow) {
            logWindow(pipeline, castersCpuMs);
            g_window = Window();
            perfcpu::tracker().resetTotals();
        }
    }
    g_frameCpu = 0.0;
    g_frameGameCpu = -1.0;
    g_gameCpuOpen = g_gameCpuDone = false;
    g_frameScale = 0.0f;
    g_frameMsaa = MsaaFrame();
    for (int k = 0; k < kCameraKinds; k++) {
        g_frameCameraCpu[k] = 0.0;
        g_frameCameras[k] = 0;
    }
    g_cameraCpuKind = -1;
    g_cameraNesting = 0;

    // The next frame's set, unless the GPU is that far behind (then this frame isn't measured).
    if (g_failed || !g_gpuStamps) return;
    QuerySet& next = g_sets[g_next];
    if (next.pending) return;
    if (!ensureSet(device, next)) {
        g_failed = true;
        TMVS_LOG("perf: no GPU timestamp queries, the log's GPU times stay empty");
        return;
    }
    memset(next.issued, 0, sizeof(next.issued));
    memset(next.msaaIssued, 0, sizeof(next.msaaIssued));
    next.clipSpans = 0;
    next.clipOpen = false;
    next.cameraSpans = 0;
    next.cameraOpen = false;
    next.frame = g_frame;
    next.disjoint->Issue(D3DISSUE_BEGIN);
    g_current = g_next;
    g_next = (g_next + 1) % kSets;
}

void setGpuTimestamps(bool on) {
    g_gpuStamps = on;
}

void release() {
    for (auto& s : g_sets) releaseSet(s);
    g_current = -1;
    g_havePresent = false;
    g_failed = false; // a new device may have the queries (CreateQuery failed during a reset)
}

bool bracketOpen() {
    return g_current >= 0;
}

} // namespace perflog
} // namespace tmshaders
