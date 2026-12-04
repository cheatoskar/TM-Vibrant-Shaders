#include "smaa11.h"
#include "log.h"
#include "shaders/PS_SmaaBlend.h"
#include "shaders/PS_SmaaEdges.h"
#include "shaders/PS_SmaaWeights.h"
// SMAA's precomputed textures (Jimenez et al., MIT licence), the TMNF mod's (src/smaa).
#include "smaa/AreaTex.h"
#include "smaa/SearchTex.h"
#include <windows.h>
#include <cstring>

namespace tmvs_mp {
namespace {

template <typename T> void safeRelease(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

// The image's formats SMAA takes: as stored (gamma, for the edges) and as sRGB (the blend, in linear
// light). 8-bit formats have both; R10G10B10A2 only as stored. Float images (no interface yet, an
// HDR back buffer) are not smoothed: their luma isn't what SMAA's threshold means.
bool viewsOf(DXGI_FORMAT typeless, DXGI_FORMAT viewFormat, DXGI_FORMAT& gamma, DXGI_FORMAT& linear) {
    switch (typeless) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: gamma = DXGI_FORMAT_R8G8B8A8_UNORM; linear = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; return true;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: gamma = DXGI_FORMAT_B8G8R8A8_UNORM; linear = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB; return true;
    case DXGI_FORMAT_B8G8R8X8_TYPELESS: gamma = DXGI_FORMAT_B8G8R8X8_UNORM; linear = DXGI_FORMAT_B8G8R8X8_UNORM_SRGB; return true;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS:
    case DXGI_FORMAT_R10G10B10A2_UNORM: gamma = linear = viewFormat; return true;
    default: return false;
    }
}

struct Target {
    ID3D11Texture2D* tex = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    void release() {
        safeRelease(srv);
        safeRelease(rtv);
        safeRelease(tex);
    }
    bool create(ID3D11Device* device, UINT w, UINT h, DXGI_FORMAT format, DXGI_FORMAT rtvFormat, DXGI_FORMAT srvFormat) {
        release();
        D3D11_TEXTURE2D_DESC d = {};
        d.Width = w;
        d.Height = h;
        d.MipLevels = 1;
        d.ArraySize = 1;
        d.Format = format;
        d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        D3D11_RENDER_TARGET_VIEW_DESC rd = {};
        rd.Format = rtvFormat;
        rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
        sd.Format = srvFormat;
        sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sd.Texture2D.MipLevels = 1;
        if (FAILED(device->CreateTexture2D(&d, nullptr, &tex)) || FAILED(device->CreateRenderTargetView(tex, &rd, &rtv)) ||
            FAILED(device->CreateShaderResourceView(tex, &sd, &srv))) {
            release();
            return false;
        }
        return true;
    }
};

// SMAA's GPU time, measured over a few hundred frames once per image size (the log line).
struct Timer {
    static constexpr int kSlots = 4;
    ID3D11Query* disjoint[kSlots] = {};
    ID3D11Query* begin[kSlots] = {};
    ID3D11Query* end[kSlots] = {};
    bool pending[kSlots] = {};
    int next = 0;
    double sum = 0.0;
    int count = 0;
    bool reported = false;
    bool init(ID3D11Device* device) {
        D3D11_QUERY_DESC q = {};
        for (int i = 0; i < kSlots; i++) {
            q.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
            if (FAILED(device->CreateQuery(&q, &disjoint[i]))) return false;
            q.Query = D3D11_QUERY_TIMESTAMP;
            if (FAILED(device->CreateQuery(&q, &begin[i])) || FAILED(device->CreateQuery(&q, &end[i]))) return false;
        }
        return true;
    }
    void release() {
        for (int i = 0; i < kSlots; i++) {
            safeRelease(disjoint[i]);
            safeRelease(begin[i]);
            safeRelease(end[i]);
            pending[i] = false;
        }
    }
    void restart() {
        sum = 0.0;
        count = 0;
        reported = false;
    }
    // Collects what is ready (never waits); false: still measuring.
    void collect(ID3D11DeviceContext* ctx) {
        for (int i = 0; i < kSlots; i++) {
            if (!pending[i]) continue;
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj = {};
            UINT64 t0 = 0, t1 = 0;
            if (ctx->GetData(disjoint[i], &dj, sizeof(dj), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK ||
                ctx->GetData(begin[i], &t0, sizeof(t0), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK ||
                ctx->GetData(end[i], &t1, sizeof(t1), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK)
                continue;
            pending[i] = false;
            if (dj.Disjoint || !dj.Frequency || t1 < t0) continue;
            sum += static_cast<double>(t1 - t0) * 1000.0 / static_cast<double>(dj.Frequency);
            count++;
        }
    }
    int start(ID3D11DeviceContext* ctx) {
        if (reported || !disjoint[next] || pending[next]) return -1;
        const int slot = next;
        next = (next + 1) % kSlots;
        ctx->Begin(disjoint[slot]);
        ctx->End(begin[slot]);
        return slot;
    }
    void stop(ID3D11DeviceContext* ctx, int slot) {
        if (slot < 0) return;
        ctx->End(end[slot]);
        ctx->End(disjoint[slot]);
        pending[slot] = true;
    }
};

} // namespace

struct Smaa::Impl {
    ID3D11Device* device = nullptr;
    ID3D11PixelShader* edgesPs = nullptr;
    ID3D11PixelShader* weightsPs = nullptr;
    ID3D11PixelShader* blendPs = nullptr;
    ID3D11Buffer* cb = nullptr;
    ID3D11Texture2D* areaTex = nullptr;
    ID3D11ShaderResourceView* area = nullptr;
    ID3D11Texture2D* searchTex = nullptr;
    ID3D11ShaderResourceView* search = nullptr;

    // Size-dependent: edges (RG8), weights (RGBA8), the result (the image's own format).
    Target edges, weights, result;
    UINT w = 0, h = 0;
    DXGI_FORMAT typeless = DXGI_FORMAT_UNKNOWN, viewFormat = DXGI_FORMAT_UNKNOWN;
    // Views of the renderer's copy (they hold it: a new copy is told by its pointer).
    ID3D11Texture2D* copy = nullptr;
    ID3D11ShaderResourceView* copyGamma = nullptr;
    ID3D11ShaderResourceView* copyLinear = nullptr;
    int skippedFormat = -1; // the format the log last said SMAA can't take
    Timer timer;

    void releaseTargets() {
        edges.release();
        weights.release();
        result.release();
        safeRelease(copyGamma);
        safeRelease(copyLinear);
        safeRelease(copy);
        w = h = 0;
        typeless = viewFormat = DXGI_FORMAT_UNKNOWN;
    }

    bool ensure(ID3D11Texture2D* source, DXGI_FORMAT view) {
        D3D11_TEXTURE2D_DESC d;
        source->GetDesc(&d);
        DXGI_FORMAT gamma, linear;
        if (!viewsOf(d.Format, view, gamma, linear)) {
            if (skippedFormat != static_cast<int>(d.Format)) {
                skippedFormat = static_cast<int>(d.Format);
                TMVS_LOG("anti-aliasing: SMAA skipped, the image is format %d (not 8 or 10 bits)", d.Format);
            }
            return false;
        }
        if (copy == source && w == d.Width && h == d.Height && typeless == d.Format && viewFormat == view) return true;
        const bool sizeChanged = w != d.Width || h != d.Height || typeless != d.Format || viewFormat != view;
        if (sizeChanged) {
            releaseTargets();
            bool ok = edges.create(device, d.Width, d.Height, DXGI_FORMAT_R8G8_UNORM, DXGI_FORMAT_R8G8_UNORM, DXGI_FORMAT_R8G8_UNORM);
            ok = ok && weights.create(device, d.Width, d.Height, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM,
                                      DXGI_FORMAT_R8G8B8A8_UNORM);
            // Written as sRGB where the format has it (the blend is in linear light), read the way the
            // renderer reads its copy.
            ok = ok && result.create(device, d.Width, d.Height, d.Format, linear, view);
            if (!ok) {
                TMVS_LOG("anti-aliasing: SMAA's targets (%ux%u, format %d) failed", d.Width, d.Height, d.Format);
                releaseTargets();
                return false;
            }
            w = d.Width;
            h = d.Height;
            typeless = d.Format;
            viewFormat = view;
            timer.restart();
            TMVS_LOG("anti-aliasing: SMAA (ultra) on the finished image, %ux%u, format %d, blended %s", w, h, d.Format,
                     linear != gamma ? "in linear light" : "as stored");
        }
        safeRelease(copyGamma);
        safeRelease(copyLinear);
        safeRelease(copy);
        D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
        sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sd.Texture2D.MipLevels = 1;
        sd.Format = gamma;
        bool ok = SUCCEEDED(device->CreateShaderResourceView(source, &sd, &copyGamma));
        sd.Format = linear;
        ok = ok && SUCCEEDED(device->CreateShaderResourceView(source, &sd, &copyLinear));
        if (!ok) {
            TMVS_LOG("anti-aliasing: SMAA can't read the image (format %d as %d / %d)", d.Format, gamma, linear);
            releaseTargets();
            return false;
        }
        copy = source;
        copy->AddRef();
        return true;
    }
};

bool Smaa::init(ID3D11Device* device) {
    release();
    m_impl = new Impl;
    Impl& m = *m_impl;
    m.device = device;
    bool ok = SUCCEEDED(device->CreatePixelShader(g_PS_SmaaEdges, sizeof(g_PS_SmaaEdges), nullptr, &m.edgesPs));
    ok &= SUCCEEDED(device->CreatePixelShader(g_PS_SmaaWeights, sizeof(g_PS_SmaaWeights), nullptr, &m.weightsPs));
    ok &= SUCCEEDED(device->CreatePixelShader(g_PS_SmaaBlend, sizeof(g_PS_SmaaBlend), nullptr, &m.blendPs));
    D3D11_BUFFER_DESC cb = {};
    cb.Usage = D3D11_USAGE_DEFAULT;
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cb.ByteWidth = 32;
    ok &= SUCCEEDED(device->CreateBuffer(&cb, nullptr, &m.cb));
    // The area texture is RG8 (SMAA_AREATEX_SELECT: .rg), the search texture R8.
    auto upload = [device](UINT w, UINT h, DXGI_FORMAT format, const unsigned char* bytes, UINT pitch, ID3D11Texture2D** tex,
                           ID3D11ShaderResourceView** srv) {
        D3D11_TEXTURE2D_DESC d = {};
        d.Width = w;
        d.Height = h;
        d.MipLevels = 1;
        d.ArraySize = 1;
        d.Format = format;
        d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_IMMUTABLE;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data = {bytes, pitch, 0};
        return SUCCEEDED(device->CreateTexture2D(&d, &data, tex)) && SUCCEEDED(device->CreateShaderResourceView(*tex, nullptr, srv));
    };
    ok = ok && upload(AREATEX_WIDTH, AREATEX_HEIGHT, DXGI_FORMAT_R8G8_UNORM, areaTexBytes, AREATEX_PITCH, &m.areaTex, &m.area);
    ok = ok && upload(SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, DXGI_FORMAT_R8_UNORM, searchTexBytes, SEARCHTEX_PITCH, &m.searchTex, &m.search);
    m.timer.init(device); // without it, no cost in the log
    if (!ok) {
        TMVS_LOG("anti-aliasing: SMAA's shaders or textures can't be made, no anti-aliasing");
        release();
    }
    return ok;
}

void Smaa::release() {
    if (!m_impl) return;
    Impl& m = *m_impl;
    m.releaseTargets();
    m.timer.release();
    safeRelease(m.edgesPs);
    safeRelease(m.weightsPs);
    safeRelease(m.blendPs);
    safeRelease(m.cb);
    safeRelease(m.area);
    safeRelease(m.areaTex);
    safeRelease(m.search);
    safeRelease(m.searchTex);
    delete m_impl;
    m_impl = nullptr;
}

void Smaa::releaseTargets() {
    if (m_impl) m_impl->releaseTargets();
}

ID3D11ShaderResourceView* Smaa::run(ID3D11DeviceContext* ctx, ID3D11Texture2D* copy, DXGI_FORMAT viewFormat, float split) {
    if (!m_impl || !copy) return nullptr;
    Impl& m = *m_impl;
    if (!m.ensure(copy, viewFormat)) return nullptr;
    m.timer.collect(ctx);
    if (!m.timer.reported && m.timer.count >= 300) {
        m.timer.reported = true;
        TMVS_LOG("anti-aliasing: SMAA costs %.2f ms at %ux%u (GPU, %d frames)", m.timer.sum / m.timer.count, m.w, m.h, m.timer.count);
    }
    const int slot = m.timer.start(ctx);

    const float params[8] = {1.0f / m.w, 1.0f / m.h, static_cast<float>(m.w), static_cast<float>(m.h), split, 0.0f, 0.0f, 0.0f};
    ctx->UpdateSubresource(m.cb, 0, nullptr, params, 0, 0);
    ctx->PSSetConstantBuffers(0, 1, &m.cb);
    D3D11_VIEWPORT vp = {0, 0, static_cast<float>(m.w), static_cast<float>(m.h), 0, 1};
    ctx->RSSetViewports(1, &vp);
    ID3D11ShaderResourceView* none[3] = {};
    auto draw = [&](ID3D11PixelShader* ps, ID3D11RenderTargetView* rtv, ID3D11ShaderResourceView* a, ID3D11ShaderResourceView* b,
                    ID3D11ShaderResourceView* c) {
        ctx->PSSetShaderResources(0, 3, none);
        ctx->OMSetRenderTargets(1, &rtv, nullptr);
        ID3D11ShaderResourceView* srvs[3] = {a, b, c};
        ctx->PSSetShaderResources(0, 3, srvs);
        ctx->PSSetShader(ps, nullptr, 0);
        ctx->Draw(3, 0);
    };
    // Edges: no edge is discarded, so the target starts empty.
    const float clear[4] = {};
    ctx->ClearRenderTargetView(m.edges.rtv, clear);
    draw(m.edgesPs, m.edges.rtv, m.copyGamma, nullptr, nullptr);
    draw(m.weightsPs, m.weights.rtv, m.edges.srv, m.area, m.search);
    draw(m.blendPs, m.result.rtv, m.copyLinear, m.weights.srv, nullptr);
    ctx->PSSetShaderResources(0, 3, none);
    ID3D11RenderTargetView* noTarget = nullptr;
    ctx->OMSetRenderTargets(1, &noTarget, nullptr);

    m.timer.stop(ctx, slot);
    return m.result.srv;
}

} // namespace tmvs_mp
