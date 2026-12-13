#include "clips/grabber.h"
#include "clips/recorder.h"
#include "clips_shaders.h"
#include "nvenc.h"
#include <cstdio>
#include <memory>

namespace tmshaders {
namespace clips {
namespace {

void (*g_begin)() = nullptr;
void (*g_end)() = nullptr;
void (*g_gpuMark)(IDirect3DDevice9*, bool) = nullptr;

struct Internal {
    Internal() {
        if (g_begin) g_begin();
    }
    ~Internal() {
        if (g_end) g_end();
    }
};

// The device as it was: the state block (shaders, constants, states, viewport, textures, streams)
// and what it doesn't hold (the render target and the depth buffer). One block is kept and captured
// again each frame (made once, released before a reset: releaseDevice); making one every frame
// cost the game's thread.
struct SavedState {
    IDirect3DDevice9* device;
    IDirect3DStateBlock9* block = nullptr;
    IDirect3DSurface9* target = nullptr;
    IDirect3DSurface9* depth = nullptr;
    SavedState(IDirect3DDevice9* d, IDirect3DStateBlock9*& kept) : device(d) {
        if (kept) {
            if (SUCCEEDED(kept->Capture())) block = kept;
        } else if (SUCCEEDED(device->CreateStateBlock(D3DSBT_ALL, &kept)) && kept) {
            block = kept; // holds the state as it is now
        }
        device->GetRenderTarget(0, &target);
        device->GetDepthStencilSurface(&depth);
    }
    ~SavedState() {
        if (target) device->SetRenderTarget(0, target);
        device->SetDepthStencilSurface(depth);
        if (block) block->Apply(); // after the target: setting one resets the viewport
        gfx::release(target);
        gfx::release(depth);
    }
};

// A timestamp at the GPU work's begin and end (setGpuMarks).
struct GpuSpan {
    IDirect3DDevice9* device;
    explicit GpuSpan(IDirect3DDevice9* d) : device(d) {
        if (g_gpuMark) g_gpuMark(device, true);
    }
    ~GpuSpan() {
        if (g_gpuMark) g_gpuMark(device, false);
    }
};

double msSince(int64_t start) {
    return static_cast<double>(now100ns() - start) / 1e4;
}

} // namespace

void Grabber::setInternalCalls(void (*begin)(), void (*end)()) {
    g_begin = begin;
    g_end = end;
}

void Grabber::setGpuMarks(void (*mark)(IDirect3DDevice9*, bool)) {
    g_gpuMark = mark;
}

bool Grabber::ensure(IDirect3DDevice9* device, int width, int height, D3DFORMAT format) {
    // After a failure (video memory full, say) not again for 5 s: every frame would log the same.
    const int64_t now = now100ns();
    if (m_retryAt && now < m_retryAt) return false;
    bool ok = true;
    if (!m_psLuma && FAILED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(g_PS_ClipLuma), &m_psLuma))) ok = false;
    if (ok && !m_psChroma && FAILED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(g_PS_ClipChroma), &m_psChroma))) ok = false;
    if (ok && !m_quad.init(device)) ok = false;
    const D3DFORMAT scaledFormat = format == D3DFMT_X8R8G8B8 || format == D3DFMT_A8R8G8B8 ? format : D3DFMT_A8R8G8B8;
    if (ok && !m_scaled.create(device, static_cast<UINT>(width), static_cast<UINT>(height), scaledFormat)) ok = false;
    if (ok && !m_luma.create(device, static_cast<UINT>(width / 4), static_cast<UINT>(height), D3DFMT_A8R8G8B8)) ok = false;
    if (ok && !m_chroma.create(device, static_cast<UINT>(width / 4), static_cast<UINT>(height / 2), D3DFMT_A8R8G8B8)) ok = false;
    m_retryAt = ok ? 0 : now + 50000000;
    return ok;
}

bool Grabber::scale(IDirect3DDevice9* device, IDirect3DSurface9* source) {
    if (SUCCEEDED(device->StretchRect(source, nullptr, m_scaled.surface, nullptr, D3DTEXF_LINEAR))) return true;
    // A multisampled back buffer can't be stretched on every card: resolved at its own size first.
    D3DSURFACE_DESC desc{};
    source->GetDesc(&desc);
    if (!m_resolve || m_resolveW != desc.Width || m_resolveH != desc.Height || m_resolveFormat != desc.Format) {
        gfx::release(m_resolve);
        if (FAILED(device->CreateRenderTarget(desc.Width, desc.Height, desc.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &m_resolve, nullptr))) return false;
        m_resolveW = desc.Width;
        m_resolveH = desc.Height;
        m_resolveFormat = desc.Format;
    }
    return SUCCEEDED(device->StretchRect(source, nullptr, m_resolve, nullptr, D3DTEXF_NONE)) &&
           SUCCEEDED(device->StretchRect(m_resolve, nullptr, m_scaled.surface, nullptr, D3DTEXF_LINEAR));
}

bool Grabber::copy(IDirect3DDevice9* device, IDirect3DSurface9* source, int width, int height) {
    if (!device || !source) return false;
    Internal internal;
    GpuSpan span(device);
    if (m_direct) {
        m_freshSlot = copyDirect(device, source);
        return m_freshSlot >= 0;
    }
    D3DSURFACE_DESC desc{};
    source->GetDesc(&desc);
    if (!ensure(device, width, height, desc.Format) || !scale(device, source)) return false;
    m_fresh = true;
    return true;
}

int Grabber::drawOnCopy(IDirect3DDevice9* device, int (*draw)(void*, IDirect3DSurface9*), void* user) {
    if (!device || !draw) return -1;
    Internal internal;
    if (m_direct) {
        if (m_freshSlot < 0 || !m_session) return -1;
        void* surface = m_session->slotSurface(m_freshSlot);
        if (!surface) return -1;
        const int r = draw(user, static_cast<IDirect3DSurface9*>(surface));
        if (m_freshSlot < static_cast<int>(m_slotDone.size()) && m_slotDone[m_freshSlot]) m_slotDone[m_freshSlot]->Issue(D3DISSUE_END);
        return r;
    }
    if (!m_fresh || !m_scaled.valid()) return -1;
    return draw(user, m_scaled.surface);
}

bool Grabber::grab(IDirect3DDevice9* device, IDirect3DSurface9* source, int width, int height, int64_t time) {
    const int64_t t0 = now100ns();
    if (!device || width < 8 || height < 2 || (width & 3) || (height & 1)) return false;
    Internal internal;
    if (m_direct) {
        // The copy (made now from `source`, or before) waits in the queue until the card has done
        // it (pump). No free surface: this frame is left out.
        GpuSpan span(device);
        const int slot = source ? copyDirect(device, source) : m_freshSlot;
        if (!source) m_freshSlot = -1;
        if (slot >= 0) m_queued.push_back({slot, time});
        lastGrabMs = msSince(t0);
        return slot >= 0;
    }
    if (!m_readback.canQueue()) {
        lastGrabMs = msSince(t0);
        return false; // every slot on its way back: this frame is left out
    }
    bool ok = true;
    GpuSpan span(device);
    {
        SavedState saved(device, m_state);
        if (source) {
            D3DSURFACE_DESC desc{};
            source->GetDesc(&desc);
            ok = ensure(device, width, height, desc.Format) && scale(device, source);
        } else {
            ok = m_fresh && m_scaled.valid() && m_luma.valid() && m_chroma.valid();
        }
        m_fresh = false;
        if (ok && SUCCEEDED(device->BeginScene())) {
            const float size[4] = {1.0f / width, 1.0f / height, 0.0f, 0.0f};
            device->SetDepthStencilSurface(nullptr);
            device->SetRenderState(D3DRS_ZENABLE, FALSE);
            device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
            device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
            device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
            device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
            device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
            device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
            device->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
            device->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
            device->SetRenderState(D3DRS_FOGENABLE, FALSE);
            device->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
            device->SetTexture(0, m_scaled.texture);
            device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
            device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
            device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
            device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
            device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
            device->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
            device->SetPixelShaderConstantF(0, size, 1);
            device->SetRenderTarget(0, m_luma.surface);
            device->SetPixelShader(m_psLuma);
            m_quad.draw(device, m_luma.width, m_luma.height);
            device->SetRenderTarget(0, m_chroma.surface);
            device->SetPixelShader(m_psChroma);
            m_quad.draw(device, m_chroma.width, m_chroma.height);
            device->SetTexture(0, nullptr);
            device->EndScene();
        } else {
            ok = false;
        }
    }
    if (ok) ok = m_readback.queue(device, m_luma, m_chroma, nullptr, false);
    if (ok) m_times.push_back(time);
    if (!ok && !m_failedOnce) {
        m_failedOnce = true;
        lastError = "the picture could not be copied (StretchRect or the passes failed)";
    }
    lastGrabMs = msSince(t0);
    return ok;
}

void Grabber::collect(const std::function<void(const PlaneReadback::Frame&, int64_t)>& use, bool all) {
    Internal internal;
    while (m_readback.pending() > 0 && (all || m_readback.oldestDone())) {
        const int before = m_readback.pending();
        const int64_t time = m_times.empty() ? 0 : m_times.front();
        m_readback.pop([&](const PlaneReadback::Frame& f) { use(f, time); });
        if (m_readback.pending() == before) break; // nothing came off
        if (!m_times.empty()) m_times.pop_front();
    }
}

void Grabber::releaseQueries() {
    m_readback.releaseQueries();
}

void Grabber::releaseDevice() {
    releaseDirect(true); // the encoder's surfaces and queries are in the default pool
    m_readback.release();
    m_times.clear();
    m_scaled.destroy();
    m_luma.destroy();
    m_chroma.destroy();
    gfx::release(m_resolve);
    gfx::release(m_state); // state blocks go before a reset
    m_fresh = false;
    m_retryAt = 0;
    // The shaders and the quad live through a reset (managed by the device).
}

void Grabber::abandonDevice() {
    // The device may be gone: its objects are forgotten, not released (a few MB left behind, once).
    if (m_session) m_session->abandon();
    m_slotDone.clear();
    m_queued.clear();
    m_flight.clear();
    m_freshSlot = -1;
    m_direct = false;
    m_directW = m_directH = 0;
    m_readback = PlaneReadback();
    m_times.clear();
    m_scaled = gfx::Target();
    m_luma = gfx::Target();
    m_chroma = gfx::Target();
    m_resolve = nullptr;
    m_resolveW = m_resolveH = 0;
    m_resolveFormat = D3DFMT_UNKNOWN;
    m_psLuma = nullptr;
    m_psChroma = nullptr;
    m_quad = gfx::Quad();
    m_state = nullptr;
    m_fresh = false;
    m_retryAt = 0;
}


// --- Direct: NVENC on the game's device -------------------------------------------------------

Grabber::Grabber() = default;

Grabber::~Grabber() = default;

bool Grabber::openDirect(IDirect3DDevice9* device, int width, int height, double fps, double bitrate, std::string& why) {
    if (!device) return false;
    if (m_session && m_session->isOpen() && m_directW == width && m_directH == height && m_directFps == fps && m_directBitrate == bitrate) {
        m_direct = true;
        restartDirect();
        return true;
    }
    Internal internal;
    releaseDirect(true);
    if (!m_session) m_session = std::make_unique<venc::nvenc::D3D9Session>();
    // Six surfaces: a copy is done on the card two or three frames after it was made (the game runs
    // that far ahead), its picture one frame after the encode, and every frame may be taken.
    if (!m_session->open(device, width, height, fps, bitrate, 1.0, 6, why)) {
        m_direct = false;
        return false;
    }
    m_direct = true;
    m_directW = width;
    m_directH = height;
    m_directFps = fps;
    m_directBitrate = bitrate;
    m_forceKey = true;
    return true;
}

bool Grabber::directOpen() const {
    return m_session && m_session->isOpen();
}

std::string Grabber::directSummary() const {
    return m_session ? m_session->summary() : std::string();
}

void Grabber::restartDirect() {
    // The copies and frames on their way belong to the recording before: dropped (their slots go
    // back as they finish, pump()).
    if (m_session) {
        for (const Queued& q : m_queued) m_session->giveBack(q.slot);
        if (m_freshSlot >= 0) m_session->giveBack(m_freshSlot);
    }
    m_queued.clear();
    m_freshSlot = -1;
    // The pictures still on their way come out with numbers below the new ones: left out (pump).
    m_flight.clear();
    m_forceKey = true;
}

void Grabber::releaseDirect(bool close) {
    if (m_session && m_session->isOpen()) {
        for (const Queued& q : m_queued) m_session->giveBack(q.slot);
        if (m_freshSlot >= 0) m_session->giveBack(m_freshSlot);
        if (close) m_session->close();
    }
    m_queued.clear();
    m_freshSlot = -1;
    m_flight.clear();
    m_nextFrame = 0;
    m_forceKey = true;
    for (IDirect3DQuery9*& q : m_slotDone) gfx::release(q); // default pool: before a reset
    m_slotDone.clear();
    if (close) {
        m_directW = m_directH = 0;
        m_directFps = m_directBitrate = 0.0;
    }
}

bool Grabber::scaleInto(IDirect3DDevice9* device, IDirect3DSurface9* source, IDirect3DSurface9* target) {
    if (SUCCEEDED(device->StretchRect(source, nullptr, target, nullptr, D3DTEXF_LINEAR))) return true;
    // A multisampled back buffer can't be stretched on every card: resolved at its own size first.
    D3DSURFACE_DESC desc{};
    source->GetDesc(&desc);
    if (!m_resolve || m_resolveW != desc.Width || m_resolveH != desc.Height || m_resolveFormat != desc.Format) {
        gfx::release(m_resolve);
        if (FAILED(device->CreateRenderTarget(desc.Width, desc.Height, desc.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &m_resolve, nullptr))) return false;
        m_resolveW = desc.Width;
        m_resolveH = desc.Height;
        m_resolveFormat = desc.Format;
    }
    return SUCCEEDED(device->StretchRect(source, nullptr, m_resolve, nullptr, D3DTEXF_NONE)) &&
           SUCCEEDED(device->StretchRect(m_resolve, nullptr, target, nullptr, D3DTEXF_LINEAR));
}

int Grabber::copyDirect(IDirect3DDevice9* device, IDirect3DSurface9* source) {
    if (!directOpen()) return -1;
    // A copy not grabbed yet (the frame wasn't taken after all) is drawn over.
    int slot = m_freshSlot;
    m_freshSlot = -1;
    void* target = slot >= 0 ? m_session->slotSurface(slot) : nullptr;
    if (!target) slot = m_session->surface(&target);
    if (slot < 0 || !target) return -1;
    if (!scaleInto(device, source, static_cast<IDirect3DSurface9*>(target))) {
        m_session->giveBack(slot);
        return -1;
    }
    if (static_cast<int>(m_slotDone.size()) <= slot) m_slotDone.resize(static_cast<size_t>(slot) + 1, nullptr);
    if (!m_slotDone[slot]) device->CreateQuery(D3DQUERYTYPE_EVENT, &m_slotDone[slot]);
    if (m_slotDone[slot]) m_slotDone[slot]->Issue(D3DISSUE_END);
    return slot;
}

void Grabber::pump(IDirect3DDevice9* device, const std::function<void(const uint8_t*, size_t, bool, int64_t)>& use) {
    if (!m_direct || !directOpen()) return;
    Internal internal;
    // The copies the card has done, in order, to the encoder. Without D3DGETDATA_FLUSH (the game's
    // Present sends the commands every frame; with it the call waits for the card).
    // The encoder's colour conversion runs on the game's device: its state is put back as it was
    // afterwards, as the read-back path's passes do (only when a frame goes in).
    std::unique_ptr<SavedState> saved;
    while (!m_queued.empty()) {
        const Queued q = m_queued.front();
        IDirect3DQuery9* done = q.slot < static_cast<int>(m_slotDone.size()) ? m_slotDone[q.slot] : nullptr;
        if (done && done->GetData(nullptr, 0, 0) == S_FALSE) break;
        m_queued.pop_front();
        if (!saved) saved = std::make_unique<SavedState>(device, m_state);
        std::string error;
        GpuSpan span(device);
        if (m_session->encode(q.slot, m_nextFrame, m_forceKey, error)) {
            m_flight.emplace_back(m_nextFrame, q.time);
            m_nextFrame++;
            m_forceKey = false;
        } else {
            m_session->giveBack(q.slot);
            if (!m_failedOnce) {
                m_failedOnce = true;
                lastError = "the encoder on the game's device refused a frame: " + error;
            }
        }
    }
    saved.reset();
    // The finished pictures (a few KB each), without waiting.
    for (int left = m_session->inFlight(); left > 0; left--) {
        const int before = m_session->inFlight();
        std::string error;
        const bool ok = m_session->collect(0, [&](const venc::nvenc::Packet& p) {
            int64_t time = -1;
            while (!m_flight.empty() && m_flight.front().first <= p.pts) {
                if (m_flight.front().first == p.pts) time = m_flight.front().second;
                m_flight.pop_front();
            }
            if (time >= 0) use(p.data, p.size, p.key, time); // else a frame of the recording before (restartDirect)
            return true;
        }, error);
        if (!ok && !m_failedOnce) {
            m_failedOnce = true;
            lastError = "the encoder on the game's device: " + error;
        }
        if (m_session->inFlight() == before) break; // the oldest isn't finished yet
    }
}

} // namespace clips
} // namespace tmshaders
