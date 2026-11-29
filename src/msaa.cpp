#include "msaa.h"
#include "gfx.h"
#include "log.h"

namespace tmshaders {
namespace msaa {
namespace {

Targets g_targets;

struct Caps {
    IDirect3DDevice9* device = nullptr;
    int wanted = 0;
    D3DMULTISAMPLE_TYPE samples = D3DMULTISAMPLE_NONE;
    const char* why = nullptr;
    int alphaToCoverage = -1; // -1 not asked yet
};
Caps g_caps;

struct Adapter {
    IDirect3D9* d3d = nullptr;
    UINT ordinal = 0;
    D3DDEVTYPE type = D3DDEVTYPE_HAL;
    D3DFORMAT display = D3DFMT_X8R8G8B8;
    BOOL windowed = TRUE;
};

bool adapterOf(IDirect3DDevice9* device, Adapter& a) {
    if (!device || FAILED(device->GetDirect3D(&a.d3d)) || !a.d3d) return false;
    D3DDEVICE_CREATION_PARAMETERS creation{};
    device->GetCreationParameters(&creation);
    a.ordinal = creation.AdapterOrdinal;
    a.type = creation.DeviceType;
    D3DDISPLAYMODE mode{};
    if (SUCCEEDED(a.d3d->GetAdapterDisplayMode(a.ordinal, &mode))) a.display = mode.Format;
    IDirect3DSwapChain9* chain = nullptr;
    if (SUCCEEDED(device->GetSwapChain(0, &chain)) && chain) {
        D3DPRESENT_PARAMETERS pp{};
        if (SUCCEEDED(chain->GetPresentParameters(&pp))) a.windowed = pp.Windowed;
        chain->Release();
    }
    return true;
}

bool sampleable(const Adapter& a, D3DFORMAT format, D3DMULTISAMPLE_TYPE samples) {
    DWORD levels = 0;
    // Both window modes: the game switches between them with a Reset, the targets stay chosen.
    return SUCCEEDED(a.d3d->CheckDeviceMultiSampleType(a.ordinal, a.type, format, a.windowed, samples, &levels)) &&
           SUCCEEDED(a.d3d->CheckDeviceMultiSampleType(a.ordinal, a.type, format, !a.windowed, samples, &levels));
}

void releaseTargets() {
    gfx::release(g_targets.scene);
    gfx::release(g_targets.added);
    gfx::release(g_targets.depth);
    gfx::release(g_targets.colourless);
    g_targets = Targets();
}

} // namespace

D3DMULTISAMPLE_TYPE samplesFor(IDirect3DDevice9* device, int wanted, const char** why) {
    if (wanted < 2) {
        if (why) *why = "MSAASamples is below 2";
        return D3DMULTISAMPLE_NONE;
    }
    wanted = wanted > 8 ? 8 : wanted;
    if (g_caps.device != device || g_caps.wanted != wanted) {
        g_caps.device = device;
        g_caps.wanted = wanted;
        g_caps.samples = D3DMULTISAMPLE_NONE;
        g_caps.why = "the graphics card can't multisample a float image and its depth buffer";
        Adapter a;
        if (!adapterOf(device, a)) {
            g_caps.why = "no Direct3D adapter to ask";
        } else {
            for (int n = wanted; n >= 2; n--) {
                const D3DMULTISAMPLE_TYPE type = static_cast<D3DMULTISAMPLE_TYPE>(n);
                if (sampleable(a, D3DFMT_A16B16G16R16F, type) && sampleable(a, D3DFMT_D24S8, type)) {
                    g_caps.samples = type;
                    g_caps.why = nullptr;
                    break;
                }
            }
            a.d3d->Release();
        }
    }
    if (why) *why = g_caps.why;
    return g_caps.samples;
}

namespace {
void countAlpha(unsigned a, DWORD ref, unsigned& visible, unsigned& soft) {
    if (a < ref || (a == ref && ref == 0)) return; // cut by the alpha test (GREATER and GREATEREQUAL alike, near enough)
    visible++;
    if (a < kOpaqueAlpha) soft++;
}

// One DXT5 alpha block (8 bytes) into 16 values.
void dxt5Alpha(const BYTE* b, unsigned out[16]) {
    unsigned a[8];
    a[0] = b[0];
    a[1] = b[1];
    if (a[0] > a[1]) {
        for (int i = 1; i < 7; i++) a[i + 1] = ((7 - i) * a[0] + i * a[1]) / 7;
    } else {
        for (int i = 1; i < 5; i++) a[i + 1] = ((5 - i) * a[0] + i * a[1]) / 5;
        a[6] = 0;
        a[7] = 255;
    }
    unsigned long long bits = 0;
    for (int i = 0; i < 6; i++) bits |= static_cast<unsigned long long>(b[2 + i]) << (8 * i);
    for (int i = 0; i < 16; i++) out[i] = a[(bits >> (3 * i)) & 7];
}
} // namespace

bool alphaCounts(D3DFORMAT format, const BYTE* data, UINT pitch, UINT width, UINT height, DWORD ref, unsigned& visible, unsigned& soft) {
    visible = soft = 0;
    if (!data || width == 0 || height == 0) return false;
    switch (format) {
    case D3DFMT_A8R8G8B8:
        for (UINT y = 0; y < height; y++)
            for (UINT x = 0; x < width; x++) countAlpha(data[y * pitch + x * 4 + 3], ref, visible, soft);
        return true;
    case D3DFMT_A8:
        for (UINT y = 0; y < height; y++)
            for (UINT x = 0; x < width; x++) countAlpha(data[y * pitch + x], ref, visible, soft);
        return true;
    case D3DFMT_A4R4G4B4:
        for (UINT y = 0; y < height; y++)
            for (UINT x = 0; x < width; x++) countAlpha((data[y * pitch + x * 2 + 1] >> 4) * 17u, ref, visible, soft);
        return true;
    case D3DFMT_A1R5G5B5:
    case D3DFMT_DXT1: // one bit of alpha: a cut-out by nature
        visible = 1;
        return true;
    case D3DFMT_DXT2:
    case D3DFMT_DXT3:
    case D3DFMT_DXT4:
    case D3DFMT_DXT5: {
        const bool explicitAlpha = format == D3DFMT_DXT2 || format == D3DFMT_DXT3;
        const UINT bw = (width + 3) / 4, bh = (height + 3) / 4;
        for (UINT by = 0; by < bh; by++) {
            for (UINT bx = 0; bx < bw; bx++) {
                const BYTE* b = data + by * pitch + bx * 16;
                unsigned a[16];
                if (explicitAlpha) {
                    for (int i = 0; i < 16; i++) a[i] = ((b[i / 2] >> ((i & 1) * 4)) & 15) * 17u;
                } else {
                    dxt5Alpha(b, a);
                }
                for (int i = 0; i < 16; i++) countAlpha(a[i], ref, visible, soft);
            }
        }
        return true;
    }
    default:
        return false;
    }
}

bool cutoutTexture(IDirect3DBaseTexture9* base, DWORD ref, double* softShare) {
    if (softShare) *softShare = -1.0;
    if (!base || base->GetType() != D3DRTYPE_TEXTURE) return false;
    IDirect3DTexture9* texture = static_cast<IDirect3DTexture9*>(base);
    const DWORD levels = texture->GetLevelCount();
    D3DSURFACE_DESC desc{};
    DWORD level = 0;
    for (; level < levels; level++) {
        if (FAILED(texture->GetLevelDesc(level, &desc))) return false;
        if (desc.Width <= 256 && desc.Height <= 256) break;
    }
    if (level >= levels || desc.Pool == D3DPOOL_DEFAULT) return false;
    D3DLOCKED_RECT lr{};
    if (FAILED(texture->LockRect(level, &lr, nullptr, D3DLOCK_READONLY | D3DLOCK_NOSYSLOCK))) return false;
    unsigned visible = 0, soft = 0;
    const bool read = alphaCounts(desc.Format, static_cast<const BYTE*>(lr.pBits), static_cast<UINT>(lr.Pitch), desc.Width, desc.Height, ref,
                                  visible, soft);
    texture->UnlockRect(level);
    if (!read || visible == 0) return false;
    const double share = static_cast<double>(soft) / visible;
    if (softShare) *softShare = share;
    return share <= kMaxSoftShare;
}

bool alphaToCoverageSupported(IDirect3DDevice9* device) {
    if (g_caps.device != device) g_caps.alphaToCoverage = -1;
    if (g_caps.alphaToCoverage < 0) {
        g_caps.alphaToCoverage = 0;
        Adapter a;
        if (adapterOf(device, a)) {
            g_caps.alphaToCoverage = SUCCEEDED(a.d3d->CheckDeviceFormat(a.ordinal, a.type, a.display, 0, D3DRTYPE_SURFACE,
                                                                        static_cast<D3DFORMAT>(kAlphaToCoverage)))
                                         ? 1
                                         : 0;
            a.d3d->Release();
        }
    }
    return g_caps.alphaToCoverage == 1;
}

bool ensure(IDirect3DDevice9* device, UINT width, UINT height, D3DMULTISAMPLE_TYPE samples, bool added, const char** why) {
    Targets& t = g_targets;
    if (t.scene && t.width == width && t.height == height && t.samples == samples && (!added || t.added)) return true;
    releaseTargets();
    const char* failed = nullptr;
    if (FAILED(device->CreateRenderTarget(width, height, D3DFMT_A16B16G16R16F, samples, 0, FALSE, &t.scene, nullptr)) || !t.scene) {
        failed = "the multisampled image could not be created (video memory?)";
    } else if (added && (FAILED(device->CreateRenderTarget(width, height, D3DFMT_A16B16G16R16F, samples, 0, FALSE, &t.added, nullptr)) || !t.added)) {
        failed = "the multisampled added light could not be created (video memory?)";
    } else if (FAILED(device->CreateDepthStencilSurface(width, height, D3DFMT_D24S8, samples, 0, FALSE, &t.depth, nullptr)) || !t.depth) {
        failed = "the multisampled depth buffer could not be created (video memory?)";
    } else {
        // The depth copies draw into the readable depth only. The NULL format takes no memory; where
        // there is none, an 8-bit target with colour writes off.
        t.colourlessIsNull = SUCCEEDED(device->CreateRenderTarget(width, height, kNullTarget, D3DMULTISAMPLE_NONE, 0, FALSE, &t.colourless, nullptr)) &&
                             t.colourless;
        if (!t.colourlessIsNull) {
            t.colourless = nullptr;
            if (FAILED(device->CreateRenderTarget(width, height, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &t.colourless, nullptr)) ||
                !t.colourless) {
                t.colourless = nullptr;
                failed = "the target for the depth copies could not be created (video memory?)";
            }
        }
    }
    if (failed) {
        releaseTargets();
        TMVS_LOG("msaa: %ux%u at %dx: %s", width, height, static_cast<int>(samples), failed);
        if (why) *why = failed;
        return false;
    }
    t.width = width;
    t.height = height;
    t.samples = samples;
    TMVS_LOG("msaa: %dx targets %ux%u made (%.0f MB of video memory%s)", static_cast<int>(samples), width, height, megabytes(),
             t.colourlessIsNull ? "" : "; no NULL format, an 8-bit target for the depth copies");
    return true;
}

const Targets& targets() {
    return g_targets;
}

double megabytesFor(UINT width, UINT height, D3DMULTISAMPLE_TYPE samples, bool added) {
    const double pixels = static_cast<double>(width) * height;
    const double n = samples > 1 ? static_cast<double>(samples) : 1.0;
    // 8 bytes a sample for each float target, 4 for the depth; drivers add a little for compression.
    return pixels * n * ((added ? 16.0 : 8.0) + 4.0) / (1024.0 * 1024.0);
}

double megabytes() {
    const Targets& t = g_targets;
    if (!t.scene) return 0.0;
    return megabytesFor(t.width, t.height, t.samples, t.added != nullptr) +
           (t.colourlessIsNull ? 0.0 : static_cast<double>(t.width) * t.height * 4.0 / (1024.0 * 1024.0));
}

void releaseDevice() {
    releaseTargets();
    g_caps = Caps();
}

bool writesDepthOrStencil(IDirect3DDevice9* device) {
    DWORD z = FALSE, zwrite = FALSE;
    device->GetRenderState(D3DRS_ZENABLE, &z);
    device->GetRenderState(D3DRS_ZWRITEENABLE, &zwrite);
    if (z != D3DZB_FALSE && zwrite) return true;
    DWORD stencil = FALSE, mask = 0;
    device->GetRenderState(D3DRS_STENCILENABLE, &stencil);
    if (!stencil) return false;
    device->GetRenderState(D3DRS_STENCILWRITEMASK, &mask);
    return (mask & 0xFF) != 0;
}

bool beginDepthCopy(IDirect3DDevice9* device, IDirect3DSurface9* readableDepth, DepthCopy& copy, bool forceDepthWrite) {
    copy = DepthCopy();
    const Targets& t = g_targets;
    if (!t.colourless || !readableDepth) return false;
    device->GetViewport(&copy.viewport);
    device->GetScissorRect(&copy.scissor);
    device->GetRenderTarget(0, &copy.target);
    // SetRenderTarget resets the viewport and the scissor rect: the draw's are set again.
    if (FAILED(device->SetRenderTarget(0, t.colourless))) {
        gfx::release(copy.target);
        return false;
    }
    device->SetDepthStencilSurface(readableDepth);
    device->SetViewport(&copy.viewport);
    device->SetScissorRect(&copy.scissor);
    // The NULL format takes no colour anyway; an 8-bit stand-in gets its colour writes off.
    copy.colourWrite = 0;
    if (!t.colourlessIsNull) {
        device->GetRenderState(D3DRS_COLORWRITEENABLE, &copy.colourWrite);
        if (copy.colourWrite) device->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
    }
    if (forceDepthWrite) {
        device->GetRenderState(D3DRS_ZWRITEENABLE, &copy.zwrite);
        if (!copy.zwrite) {
            device->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
            copy.zwriteForced = true;
        }
    }
    // The readable depth must not be bound as a texture while the copy writes it.
    for (DWORD stage = 0; stage < 16; stage++) {
        IDirect3DBaseTexture9* base = nullptr;
        if (FAILED(device->GetTexture(stage, &base)) || !base) continue;
        bool same = false;
        if (base->GetType() == D3DRTYPE_TEXTURE) {
            IDirect3DSurface9* level = nullptr;
            if (SUCCEEDED(static_cast<IDirect3DTexture9*>(base)->GetSurfaceLevel(0, &level)) && level) {
                same = level == readableDepth;
                level->Release();
            }
        }
        if (same) {
            copy.unbound[stage] = base; // keeps the reference until endDepthCopy
            copy.unboundMask |= 1u << stage;
            device->SetTexture(stage, nullptr);
        } else {
            base->Release();
        }
    }
    copy.active = true;
    return true;
}

void endDepthCopy(IDirect3DDevice9* device, DepthCopy& copy) {
    if (!copy.active) return;
    if (copy.colourWrite) device->SetRenderState(D3DRS_COLORWRITEENABLE, copy.colourWrite);
    if (copy.zwriteForced) device->SetRenderState(D3DRS_ZWRITEENABLE, copy.zwrite);
    for (DWORD stage = 0; stage < 16; stage++) {
        if (!copy.unbound[stage]) continue;
        device->SetTexture(stage, copy.unbound[stage]);
        copy.unbound[stage]->Release();
        copy.unbound[stage] = nullptr;
    }
    device->SetRenderTarget(0, copy.target);
    device->SetDepthStencilSurface(g_targets.depth);
    device->SetViewport(&copy.viewport);
    device->SetScissorRect(&copy.scissor);
    gfx::release(copy.target);
    copy.active = false;
}

void beginDepthOnly(IDirect3DDevice9* device, DepthOnlyPass& pass) {
    device->GetRenderState(D3DRS_COLORWRITEENABLE, &pass.colourWrite);
    device->GetRenderState(D3DRS_ZWRITEENABLE, &pass.zwrite);
    device->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
    device->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
    pass.active = true;
}

void endDepthOnly(IDirect3DDevice9* device, DepthOnlyPass& pass) {
    if (!pass.active) return;
    device->SetRenderState(D3DRS_COLORWRITEENABLE, pass.colourWrite);
    device->SetRenderState(D3DRS_ZWRITEENABLE, pass.zwrite);
    pass.active = false;
}

bool mirrorClear(IDirect3DDevice9* device, IDirect3DSurface9* readableDepth, DWORD count, const D3DRECT* rects, DWORD flags, float z,
                 DWORD stencil) {
    flags &= D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL;
    if (!flags) return true;
    DepthCopy copy;
    if (!beginDepthCopy(device, readableDepth, copy)) return false;
    const bool ok = SUCCEEDED(device->Clear(count, rects, flags, 0, z, stencil));
    endDepthCopy(device, copy);
    return ok;
}

bool resolve(IDirect3DDevice9* device, IDirect3DSurface9* scene, IDirect3DSurface9* added) {
    const Targets& t = g_targets;
    if (!t.scene || !scene) return false;
    bool ok = SUCCEEDED(device->StretchRect(t.scene, nullptr, scene, nullptr, D3DTEXF_NONE));
    if (added && t.added) ok = SUCCEEDED(device->StretchRect(t.added, nullptr, added, nullptr, D3DTEXF_NONE)) && ok;
    return ok;
}

} // namespace msaa
} // namespace tmshaders
