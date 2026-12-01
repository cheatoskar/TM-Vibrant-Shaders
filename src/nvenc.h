#pragma once
#include "videoencoder.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// NVIDIA's hardware encoder driven directly through the driver's nvEncodeAPI.dll, for the video
// export (src/videoencoder.cpp uses it before Media Foundation's NVENC MFT). The MFT takes no
// B-frames, no adaptive quantisation, no lookahead and no constant quality (its constant QP
// spends without measure); here each can be set. My measurement chose a constant quality with
// a cap, the slowest preset and none of the others (nvenc.cpp has the numbers).
//
// Nothing is linked: the DLL is loaded on first use (a 32-bit process gets the one in
// SysWOW64), the API version is checked against the driver's, and the encoder gets a D3D11
// device of its own on the NVIDIA adapter (nothing to do with the game's D3D9 device). Frames
// come from the CPU (NV12 / P010) into input buffers of the encoder's own.
//
// One thread at a time per Session (the encoder's worker).
namespace tmshaders {
namespace venc {
namespace nvenc {

// What the driver offers (looked up once, cached; any thread).
struct Support {
    bool ok = false;           // DLL, API version, an NVIDIA adapter and an encode session
    std::string why;           // !ok: why not
    unsigned driverApi = 0;    // the driver's newest API, major << 4 | minor
    unsigned builtApi = 0;     // the API the mod is built against, the same way
    std::string adapter;       // the card's name
    bool h264 = false, hevc = false, av1 = false;
    std::string caps;          // per codec, for the log
};
const Support& support();

// One encoded picture, in decode order. Valid during the callback only.
struct Packet {
    const uint8_t* data = nullptr;
    uint32_t size = 0;
    int64_t pts = 0;           // the frame's number
    bool key = false;          // IDR
};
using PacketSink = std::function<bool(const Packet&)>;

class Session {
public:
    Session();
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    // Codec, depth and size as `o` says (no fallback here: the caller walks its chain). The
    // rate control: Options::bitrate > 0 VBR at that average; RateControl::ConstantQP a QP of
    // `qp`; else constant quality `cq` with a cap of `maxRate` bits a second (0: none).
    bool open(const Options& o, double cq, int qp, double maxRate, std::string& error);
    // One frame, tightly packed NV12 (8-bit) or P010 (10-bit) as opened. Packets that became
    // ready go to `sink` (with B-frames and lookahead they come a few frames later).
    bool encode(const uint8_t* frame, const PacketSink& sink, std::string& error);
    // The end: every packet still in the encoder.
    bool flush(const PacketSink& sink, std::string& error);

    // SPS / PPS (HEVC: VPS too), Annex B, for the container.
    const std::vector<uint8_t>& sequenceHeader() const;
    // How many frames the decode order may run ahead of the display order (the B-frames).
    int reorderDelay() const;
    // e.g. "CQ 24.5, cap 137 Mbit/s, P7, 0 B-frames, lookahead 0, AQ off, one pass"
    const std::string& summary() const;

    struct Impl;

private:
    std::unique_ptr<Impl> m;
};

// The encoder on the game's own Direct3D 9 device, for Instant replay (src/clips): the picture
// goes in as a video memory surface (A8R8G8B8, the encoder converts it to NV12 itself), nothing is
// read back to the CPU and no second device shares the card. H.264, real time: VBR at `bitrate`,
// P4, no B-frames, no lookahead, no AQ, one pass (the clips' settings for the other encoders).
//
// Everything on the device's thread (collect() without waiting there). Frames come out in the
// order they went in, numbered as encode() was told.
class D3D9Session {
public:
    D3D9Session();
    ~D3D9Session(); // no device calls (close() first; else the session is left behind)
    D3D9Session(const D3D9Session&) = delete;
    D3D9Session& operator=(const D3D9Session&) = delete;

    // Device thread. `device`: an IDirect3DDevice9*. `slots`: surfaces in the pool.
    bool open(void* device, int width, int height, double fps, double bitrate, double gopSeconds, int slots, std::string& error);
    bool isOpen() const;
    // A free surface of the pool to draw the next frame into (`out`: an IDirect3DSurface9*, render
    // target): its slot, -1 when every one is on its way. Also takes back the surfaces collect() is
    // done with.
    int surface(void** out);
    // The surface of a slot surface() gave and encode() hasn't taken yet, else null.
    void* slotSurface(int slot);
    // A slot from surface() not used after all.
    void giveBack(int slot);
    // The slot's surface encoded as frame `frame` (asynchronously; `key`: an IDR with SPS / PPS).
    // Its drawing should be done on the card (an event query): the call waited for the card
    // otherwise, a whole frame in my test (tools/clipsbench).
    bool encode(int slot, int64_t frame, bool key, std::string& error);
    // Everything released (before a device reset, or when the recording stops); frames on their way
    // are dropped. Device thread.
    void close();
    // The device is gone: everything forgotten, nothing released.
    void abandon();

    // The oldest frame on its way, waited for up to `waitMs`, to `sink`. False only on an error;
    // nothing finished in time is not one. On the device's thread: from another thread the game's
    // device hung in my test (no D3DCREATE_MULTITHREADED there).
    bool collect(unsigned waitMs, const PacketSink& sink, std::string& error);
    int inFlight() const;

    const std::vector<uint8_t>& sequenceHeader() const; // SPS / PPS, Annex B
    const std::string& summary() const;                 // "VBR 12.0 Mbit/s, peak 18.0, P4, ..."

    struct Impl;

private:
    std::unique_ptr<Impl> m;
};

} // namespace nvenc
} // namespace venc
} // namespace tmshaders
