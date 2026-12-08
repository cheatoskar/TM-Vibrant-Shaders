#pragma once
#include "planeread.h"
#include "gfx.h"
#include <d3d9.h>
#include <cstdint>
#include <deque>
#include <vector>
#include <functional>
#include <memory>
#include <string>

namespace tmshaders {
namespace venc {
namespace nvenc {
class D3D9Session;
}
} // namespace venc
} // namespace tmshaders

// The clips' frames on the graphics card: the picture (the back buffer, or with "Without HUD" the
// scene TM Vibrant Shaders shaded before the HUD) scaled to the video's size with StretchRect.
//  - Direct (NVIDIA, openDirect): into a surface of NVENC's own pool on the game's device, encoded
//    there once the card has done the copy; the pictures come back to the CPU (a few KB each), the
//    frame never does. My measurement (tools/clipsbench, GTX 1080 Ti, a GPU-bound 2560x1369 frame
//    of 12.5 ms into 2016x1080 at 60 fps): 78 FPS against 79-80 without clips; the card's frame
//    0.2-0.3 ms longer (the copy 0.03 ms, the rest NVENC's own colour conversion).
//  - Read back (AMD, Intel, or when the direct encoder can't open): to NV12 by two small passes
//    (shaders/clips.hlsl), read back a frame or two later without waiting (PlaneReadback, the video
//    export's), to the recorder's encoder. The same measurement: 56-59 FPS. The read-back copies
//    take 1.5-1.8 ms of the card's frame and the card then idles about 3.5 ms a frame
//    (GetRenderTargetData into system memory holds it up); the encoder on its own device, fed
//    from the CPU alone, costs nothing measurable.
// Everything on the device's thread; the device's state is put back as it was (a state block, the
// render target and depth buffer).
namespace tmshaders {
namespace clips {

class Grabber {
public:
    Grabber();
    ~Grabber(); // no device calls (releaseDevice first)
    Grabber(const Grabber&) = delete;
    Grabber& operator=(const Grabber&) = delete;

    // Calls bracketing the grabber's own device calls (TM Vibrant Shaders: hook::beginInternal /
    // endInternal, so its device hooks leave them alone). Null: none.
    static void setInternalCalls(void (*begin)(), void (*end)());
    // Around the grabber's GPU work (TM Vibrant Shaders: perflog::clipsSpan, the perf line's
    // "Instant replay" time). Null: none.
    static void setGpuMarks(void (*mark)(IDirect3DDevice9* device, bool begin));

    // The scene before the HUD into the scaled copy now (StretchRect only); the next grab() uses it.
    bool copy(IDirect3DDevice9* device, IDirect3DSurface9* source, int width, int height);
    // A frame: from `source` (null: the copy made since the last grab) to NV12, queued for read-back
    // (direct: queued for the encoder).
    bool grab(IDirect3DDevice9* device, IDirect3DSurface9* source, int width, int height, int64_t time);
    bool fresh() const { return m_direct ? m_freshSlot >= 0 : m_fresh; }
    // Draws onto the copy made last (copy(), not grabbed yet; a render target at the video's size): draw(user, surface)
    // inside the internal calls above (Horizon's widgets, chosen for videos). Direct: the copy's done-query is issued
    // again after it, so the encoder takes the copy with the drawing. Returns draw's result, -1 without a copy.
    int drawOnCopy(IDirect3DDevice9* device, int (*draw)(void* user, IDirect3DSurface9* surface), void* user);

    // Direct: NVENC on `device` at this size, rate and bitrate (kept when already open with them:
    // a new recording then starts with a key frame). Takes a moment (150 to 450 ms in my test) on
    // the device's thread. False: not here (`why`), the read-back path stays.
    bool openDirect(IDirect3DDevice9* device, int width, int height, double fps, double bitrate, std::string& why);
    bool direct() const { return m_direct; }
    // The read-back path for the next recording (direct is closed, if it was open).
    void readbackOnly() {
        releaseDirect(true);
        m_direct = false;
    }
    bool directOpen() const;
    // A new recording on the open encoder: the frames on their way are dropped, the next is a key frame.
    void restartDirect();
    // Direct: the copies the card has done go to the encoder, the finished pictures to `use`
    // (oldest first; never waits). Each Present.
    void pump(IDirect3DDevice9* device, const std::function<void(const uint8_t* data, size_t size, bool key, int64_t time)>& use);
    std::string directSummary() const; // "VBR 12.0 Mbit/s, peak 18.0, P4, ..."
    // Frames whose read-back finished, oldest first (`all`: also those still on their way, waited for).
    void collect(const std::function<void(const PlaneReadback::Frame&, int64_t)>& use, bool all = false);
    // Before a reset or when recording stops (direct: the encoder is closed too; openDirect again).
    void releaseDevice();
    // Another device took over (the old one may be destroyed): everything is forgotten unreleased.
    void abandonDevice();
    void releaseQueries();

    unsigned readbackWaited() const { return m_readback.waited; }
    double readbackLockMs() const { return m_readback.lockMs; }

    double lastGrabMs = 0.0; // the game's thread in the last grab()
    std::string lastError;

private:
    bool ensure(IDirect3DDevice9* device, int width, int height, D3DFORMAT format);
    bool scale(IDirect3DDevice9* device, IDirect3DSurface9* source);

    gfx::Target m_scaled, m_luma, m_chroma;
    IDirect3DSurface9* m_resolve = nullptr; // a multisampled back buffer at its own size first
    UINT m_resolveW = 0, m_resolveH = 0;
    D3DFORMAT m_resolveFormat = D3DFMT_UNKNOWN;
    IDirect3DPixelShader9* m_psLuma = nullptr;
    IDirect3DPixelShader9* m_psChroma = nullptr;
    gfx::Quad m_quad;
    PlaneReadback m_readback;
    IDirect3DStateBlock9* m_state = nullptr; // the device's state, captured again each grab
    std::deque<int64_t> m_times; // of the frames queued for read-back, in order
    bool m_fresh = false;
    bool m_failedOnce = false;
    int64_t m_retryAt = 0;       // ensure() failed: not again before this (100 ns)

    // Direct.
    bool scaleInto(IDirect3DDevice9* device, IDirect3DSurface9* source, IDirect3DSurface9* target);
    int copyDirect(IDirect3DDevice9* device, IDirect3DSurface9* source); // the slot, -1 none
    void releaseDirect(bool close);
    bool m_direct = false;
    std::unique_ptr<venc::nvenc::D3D9Session> m_session;
    int m_directW = 0, m_directH = 0;
    double m_directFps = 0.0, m_directBitrate = 0.0;
    int m_freshSlot = -1;                       // copied, not grabbed yet
    std::vector<IDirect3DQuery9*> m_slotDone;   // per slot: its copy is done on the card
    struct Queued {
        int slot;
        int64_t time;
    };
    std::deque<Queued> m_queued;                // grabbed, waiting for the copy
    std::deque<std::pair<int64_t, int64_t>> m_flight; // encoded: frame number, time
    int64_t m_nextFrame = 0;
    bool m_forceKey = true;
};

} // namespace clips
} // namespace tmshaders
