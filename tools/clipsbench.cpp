// Clips bench: what Instant replay costs the game's frame rate, outside the game. A hidden window's
// Direct3D 9 device draws a GPU-bound "game" frame (full-screen blended quads at 2560x1369, about as
// long as my night map's frame, plus 3 ms of CPU work a frame) and presents without vsync, at most
// three frames ahead of the card as a game's driver allows; the clips take it as TM Vibrant Shaders
// does (the frame end's copy inside the scene, the grab at Present), paced to the clips' frame rate.
// Each mode runs for a while and prints the frame rate, the card's time a frame (timestamps from the
// frame's start to its end) and the clips' own GPU spans (Grabber::setGpuMarks).
//
//   tmvs_clipsbench [--load <quads>] [--cpu <ms>] [--queue <frames>] [--seconds <s>] [--fps <clips fps>]
//                   [--modes off,grab,full,enc,direct] [--colours]
//
// Modes: off (no clips); grab (copy, NV12 passes and read-back, frames thrown away); full (grab and the
// recorder's encoder: the read-back path as in game); enc (the recorder fed from the CPU only: the
// encoder's own cost, without any Direct3D 9 work); direct (NVENC on the device, Grabber::openDirect:
// the NVIDIA path as in game). --colours: solid colours through the direct encoder into
// clipsbench_colours.h264, for ffmpeg to compare with BT.709.
//
// My numbers (GTX 1080 Ti, defaults: 420 quads, 3 ms CPU, three frames ahead, 2016x1080 at 60 fps):
// off 79-80 FPS (card 12.3-12.5 ms a frame); full 56-59 FPS (card 13.3-14.1 ms: the read-back
// 1.6-1.8 ms, and the card idles 3.5 ms a frame); direct 78 FPS (card 12.7 ms, the copy 0.03 ms).
// A run without the CPU work (off 91 FPS): grab alone 66, enc alone 91, full 63, direct 90.
#include "clips/grabber.h"
#include "clips/recorder.h"
#include "nvenc.h"
#include <windows.h>
#include <d3d9.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace tmshaders;
using namespace tmshaders::clips;

namespace {

struct Vertex {
    float x, y, z, rhw;
    DWORD colour;
};

void drawLoad(IDirect3DDevice9* device, int quads, int w, int h, int frame) {
    device->SetRenderState(D3DRS_ZENABLE, FALSE);
    device->SetRenderState(D3DRS_LIGHTING, FALSE);
    device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    device->SetTexture(0, nullptr);
    device->SetPixelShader(nullptr);
    device->SetVertexShader(nullptr);
    device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    for (int q = 0; q < quads; q++) {
        const DWORD c = D3DCOLOR_ARGB(40, (frame * 3 + q * 7) & 255, (q * 13) & 255, (frame + q * 29) & 255);
        const float fw = static_cast<float>(w), fh = static_cast<float>(h);
        Vertex v[4] = {{-0.5f, -0.5f, 0, 1, c}, {fw - 0.5f, -0.5f, 0, 1, c}, {-0.5f, fh - 0.5f, 0, 1, c}, {fw - 0.5f, fh - 0.5f, 0, 1, c}};
        device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vertex));
    }
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
}

// GPU timestamps a frame: the frame's begin and end, and the clips' spans (Grabber::setGpuMarks).
struct Stamps {
    IDirect3DQuery9* disjoint = nullptr;
    IDirect3DQuery9* frequency = nullptr;
    IDirect3DQuery9* begin = nullptr;
    IDirect3DQuery9* end = nullptr;
    IDirect3DQuery9* clips[8] = {};
    int spans = 0;
    bool open = false, pending = false;
};
constexpr int kStampSets = 8;
Stamps g_stamps[kStampSets];
Stamps* g_currentStamps = nullptr;
double g_gpuFrameMs = 0.0, g_gpuClipsMs = 0.0;
int g_gpuFrames = 0;

void markClips(IDirect3DDevice9*, bool begin) {
    Stamps* s = g_currentStamps;
    if (!s) return;
    if (begin && !s->open && s->spans < 4) {
        s->clips[s->spans * 2]->Issue(D3DISSUE_END);
        s->open = true;
    } else if (!begin && s->open) {
        s->clips[s->spans * 2 + 1]->Issue(D3DISSUE_END);
        s->open = false;
        s->spans++;
    }
}

void resolveStamps(bool count) {
    for (Stamps& s : g_stamps) {
        if (!s.pending) continue;
        BOOL disjoint = TRUE;
        UINT64 f = 0, b = 0, e = 0, c[8] = {};
        if (s.disjoint->GetData(&disjoint, sizeof(disjoint), 0) != S_OK || s.frequency->GetData(&f, sizeof(f), 0) != S_OK ||
            s.begin->GetData(&b, sizeof(b), 0) != S_OK || s.end->GetData(&e, sizeof(e), 0) != S_OK)
            continue;
        bool ok = true;
        for (int i = 0; i < s.spans * 2; i++) ok = ok && s.clips[i]->GetData(&c[i], sizeof(UINT64), 0) == S_OK;
        if (!ok) continue;
        s.pending = false;
        if (disjoint || !f || !count) continue;
        const double toMs = 1000.0 / static_cast<double>(f);
        g_gpuFrameMs += static_cast<double>(e - b) * toMs;
        for (int i = 0; i < s.spans; i++) g_gpuClipsMs += static_cast<double>(c[i * 2 + 1] - c[i * 2]) * toMs;
        g_gpuFrames++;
    }
}

// The next free set, opened (null: all on their way, this frame isn't measured).
Stamps* openStamps(IDirect3DDevice9* device) {
    for (Stamps& s : g_stamps) {
        if (s.pending) continue;
        if (!s.disjoint) {
            device->CreateQuery(D3DQUERYTYPE_TIMESTAMPDISJOINT, &s.disjoint);
            device->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ, &s.frequency);
            device->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &s.begin);
            device->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &s.end);
            for (auto& q : s.clips) device->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &q);
        }
        s.spans = 0;
        s.open = false;
        s.disjoint->Issue(D3DISSUE_BEGIN);
        s.begin->Issue(D3DISSUE_END);
        return &s;
    }
    return nullptr;
}

void closeStamps(Stamps* s) {
    if (!s) return;
    if (s->open) s->open = false;
    s->end->Issue(D3DISSUE_END);
    s->disjoint->Issue(D3DISSUE_END);
    s->frequency->Issue(D3DISSUE_END);
    s->pending = true;
}

bool waitRunning(Recorder& rec) {
    for (int i = 0; i < 800 && rec.state() == Recorder::State::Starting; i++) Sleep(10);
    return rec.state() == Recorder::State::Running;
}

int colours(IDirect3DDevice9* device, int w, int h, int fps) {
    venc::nvenc::D3D9Session session;
    std::string error;
    if (!session.open(device, w, h, fps, 12e6, 1.0, 4, error)) {
        printf("no encoder on the device: %s\n", error.c_str());
        return 1;
    }
    FILE* out = nullptr;
    fopen_s(&out, "clipsbench_colours.h264", "wb");
    if (!out) return 1;
    const DWORD list[4] = {D3DCOLOR_XRGB(200, 100, 50), D3DCOLOR_XRGB(16, 16, 16), D3DCOLOR_XRGB(255, 255, 255), D3DCOLOR_XRGB(0, 0, 255)};
    int64_t n = 0;
    for (DWORD c : list) {
        for (int k = 0; k < 10; k++) {
            void* target = nullptr;
            const int slot = session.surface(&target);
            if (slot < 0) break;
            device->ColorFill(static_cast<IDirect3DSurface9*>(target), nullptr, c);
            if (!session.encode(slot, n, n == 0, error)) printf("encode: %s\n", error.c_str());
            n++;
            session.collect(1000, [&](const venc::nvenc::Packet& p) {
                fwrite(p.data, 1, p.size, out);
                return true;
            }, error);
        }
    }
    fclose(out);
    session.close();
    printf("clipsbench_colours.h264: %lld frames, 10 each of RGB 200 100 50, 16 16 16, 255 255 255, 0 0 255 (BT.709 studio range: "
           "Y U V 117 96 174, 30 128 128, 235 128 128, 32 240 118)\n", static_cast<long long>(n));
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    int quads = 420, seconds = 8, fps = 60, queueDepth = 3;
    double cpuMs = 3.0;
    bool colourTest = false;
    std::string modes = "off,full,direct,off";
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--load") && i + 1 < argc) quads = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--fps") && i + 1 < argc) fps = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--modes") && i + 1 < argc) modes = argv[++i];
        else if (!strcmp(argv[i], "--colours")) colourTest = true;
        else if (!strcmp(argv[i], "--queue") && i + 1 < argc) queueDepth = std::clamp(atoi(argv[++i]), 1, 8);
        else if (!strcmp(argv[i], "--cpu") && i + 1 < argc) cpuMs = atof(argv[++i]);
    }
    const int W = 2560, H = 1369, VW = 2016, VH = 1080;
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"TMClipsBench";
    RegisterClassW(&wc);
    HWND window = CreateWindowW(wc.lpszClassName, L"clipsbench", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, nullptr, nullptr, wc.hInstance, nullptr);
    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = window;
    pp.BackBufferWidth = W;
    pp.BackBufferHeight = H;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    pp.EnableAutoDepthStencil = TRUE;
    pp.AutoDepthStencilFormat = D3DFMT_D24S8;
    IDirect3DDevice9* device = nullptr;
    if (!d3d || FAILED(d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window, D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp,
                                         &device))) {
        printf("no Direct3D 9 device\n");
        return 1;
    }
    if (colourTest) return colours(device, VW, VH, fps);
    Grabber::setGpuMarks(markClips);
    printf("clipsbench: %dx%d game frame (%d blended quads, %.1f ms CPU, %d frames ahead at most), clips %dx%d at %d fps, %d s a mode\n", W, H, quads,
           cpuMs, queueDepth, VW, VH, fps, seconds);
    size_t from = 0;
    while (from < modes.size()) {
        size_t comma = modes.find(',', from);
        if (comma == std::string::npos) comma = modes.size();
        const std::string mode = modes.substr(from, comma - from);
        from = comma + 1;
        const bool direct = mode == "direct";
        const bool grab = mode == "grab" || mode == "full" || direct;
        const bool encode = mode == "full" || mode == "enc" || direct;
        Grabber g;
        if (direct) {
            std::string why;
            const int64_t o0 = now100ns();
            if (!g.openDirect(device, VW, VH, fps, 12e6, why)) {
                printf("  direct: no encoder on the device: %s\n", why.c_str());
                continue;
            }
            printf("  direct: opened in %.0f ms\n", (now100ns() - o0) / 1e4);
        }
        Recorder rec;
        if (encode) {
            RecorderSetup setup;
            setup.width = VW;
            setup.height = VH;
            setup.fps = fps;
            setup.bitrate = 12e6;
            setup.seconds = 30;
            setup.sound = false;
            if (direct) setup.external = "NVENC on the device";
            rec.start(setup);
            if (!waitRunning(rec)) {
                printf("  %s: the recorder did not start: %s\n", mode.c_str(), rec.failure().c_str());
                g.releaseDevice();
                continue;
            }
        }
        std::vector<uint8_t> synthetic(static_cast<size_t>(VW) * VH * 3 / 2, 128);
        IDirect3DQuery9* frameDone[8] = {};
        const double period = 1.0 / fps;
        double nextDue = 0.0, clipsCpu = 0.0;
        int taken = 0, refused = 0, measuredFrames = 0;
        const int64_t start = now100ns();
        int64_t measureFrom = 0;
        for (int frame = 0;; frame++) {
            // As a game's driver: at most `queueDepth` frames queued ahead of the card (a hidden
            // window's Present doesn't hold the CPU back: it ran 30 frames, a third of a second, ahead).
            if (frame >= queueDepth && frameDone[frame % queueDepth]) {
                while (frameDone[frame % queueDepth]->GetData(nullptr, 0, D3DGETDATA_FLUSH) == S_FALSE) SwitchToThread();
            }
            // The game's own CPU work (its 3D drawing calls were 2.5 to 3 ms a frame in my log).
            for (const int64_t until = now100ns() + static_cast<int64_t>(cpuMs * 1e4); now100ns() < until;) {
            }
            const int64_t t = now100ns();
            const double now = static_cast<double>(t - start) / 1e7;
            if (now > seconds + 1.0) break;
            if (!measureFrom && now >= 1.0) {
                measureFrom = t;
                measuredFrames = taken = refused = 0;
                clipsCpu = 0.0;
                g_gpuFrameMs = g_gpuClipsMs = 0.0;
                g_gpuFrames = 0;
            }
            resolveStamps(measureFrom != 0);
            g_currentStamps = openStamps(device);
            const bool due = now + period * 0.25 >= nextDue;
            device->BeginScene();
            drawLoad(device, quads, W, H, frame);
            IDirect3DSurface9* back = nullptr;
            device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back);
            const int64_t c0 = now100ns();
            bool copied = false;
            if (grab && due) copied = g.copy(device, back, VW, VH); // the frame end, inside the scene
            device->EndScene();
            if (direct) {
                g.pump(device, [&](const uint8_t* data, size_t size, bool key, int64_t time) { rec.putPicture(data, size, key, time); });
            } else if (grab) {
                g.collect([&](const PlaneReadback::Frame& f, int64_t time) {
                    if (!encode) return;
                    uint8_t* dst = rec.acquire();
                    if (!dst) return;
                    PlaneReadback::pack(f, dst);
                    rec.submit(time);
                });
            }
            if (grab && due && copied) {
                nextDue += period;
                if (nextDue < now - period) nextDue = now;
                if (g.grab(device, nullptr, VW, VH, t)) taken++;
                else refused++;
            } else if (!grab && encode && due) {
                nextDue += period;
                if (nextDue < now - period) nextDue = now;
                if (uint8_t* dst = rec.acquire()) {
                    memcpy(dst, synthetic.data(), synthetic.size());
                    rec.submit(t);
                    taken++;
                }
            }
            clipsCpu += static_cast<double>(now100ns() - c0) / 1e4;
            if (back) back->Release();
            closeStamps(g_currentStamps);
            g_currentStamps = nullptr;
            device->Present(nullptr, nullptr, nullptr, nullptr);
            if (!frameDone[frame % queueDepth]) device->CreateQuery(D3DQUERYTYPE_EVENT, &frameDone[frame % queueDepth]);
            if (frameDone[frame % queueDepth]) frameDone[frame % queueDepth]->Issue(D3DISSUE_END);
            if (measureFrom) measuredFrames++;
        }
        const double span = static_cast<double>(now100ns() - measureFrom) / 1e7;
        Sleep(200);
        const RecorderStats st = encode ? rec.stats() : RecorderStats();
        printf("  %-6s %6.1f FPS (%.2f ms a frame); card %.2f ms a frame, clips on the card %.3f ms; %d frames taken (%.1f a s), %d left out; "
               "clips CPU %.2f ms a frame",
               mode.c_str(), measuredFrames / span, span * 1000.0 / std::max(1, measuredFrames), g_gpuFrameMs / std::max(1, g_gpuFrames),
               g_gpuClipsMs / std::max(1, g_gpuFrames), taken, taken / span, refused, clipsCpu / std::max(1, measuredFrames));
        if (encode) printf("; %d pictures in the buffer, %d dropped", st.framesEncoded, st.framesDropped);
        printf("\n");
        for (auto& q : frameDone) {
            if (q) q->Release();
        }
        g.releaseDevice();
        rec.stop();
        Sleep(500);
    }
    device->Release();
    d3d->Release();
    return 0;
}
