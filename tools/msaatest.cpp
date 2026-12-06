// MSAA test (src/msaa.h), on the real graphics card, without the game.
//
// The same scene is drawn twice: once as without MSAA (a float target and an INTZ depth texture, as
// GameHdr draws today) and once as the plugin draws it with AntiAliasing On (multisampled float target
// and depth; every draw that writes depth or stencil drawn again into a second INTZ texture through
// msaa::beginDepthCopy / endDepthCopy; a depth clear mirrored with msaa::mirrorClear). Checks:
//   - the INTZ depth of the MSAA run is bit for bit the one without MSAA, and so is its stencil
//     (the effects read the same numbers),
//   - the resolved image has soft edges (values between 0 and 1) where the single-sample one has none,
//     and about the same coverage,
//   - draws that write neither depth nor stencil are not copied; the copy puts back render target,
//     depth, viewport, scissor rect and colour writes,
//   - alpha to coverage (if the card has it) softens an alpha-tested quad,
//   - the targets' memory and, with --bench, the GPU and CPU cost at 2560x1440 for 4x and 8x.
//
//   - coverage mips (msaa::makeCoverageTexture): DXT1 decoding, every smaller level keeps the holes' share.
//
//   tmvs_msaatest [--bench]      exit code 0: all checks passed
//   tmvs_msaatest --grates <dir> [hole radius] a grate far away with 8x MSAA and alpha to coverage, 1-bit mips against
//                                the coverage copy, two frames a sub-pixel apart (shimmer), into <dir>
#include "gfx.h"
#include "log.h"
#include "msaa.h"
#include <windows.h>
#include <d3d9.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <cstdlib>
#include <vector>

using namespace tmshaders;

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok) g_failures++;
}

constexpr D3DFORMAT kINTZ = static_cast<D3DFORMAT>(MAKEFOURCC('I', 'N', 'T', 'Z'));

struct Device {
    IDirect3D9* d3d = nullptr;
    IDirect3DDevice9* device = nullptr;
    HWND window = nullptr;
};

bool createDevice(Device& d) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"TMVSMsaaTest";
    RegisterClassW(&wc);
    d.window = CreateWindowW(wc.lpszClassName, L"msaatest", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, nullptr, nullptr, wc.hInstance, nullptr);
    d.d3d = Direct3DCreate9(D3D_SDK_VERSION);
    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = d.window;
    pp.BackBufferWidth = 64;
    pp.BackBufferHeight = 64;
    pp.BackBufferFormat = D3DFMT_UNKNOWN;
    pp.EnableAutoDepthStencil = TRUE;
    pp.AutoDepthStencilFormat = D3DFMT_D24S8;
    // As the game: mixed vertex processing (its CreateDevice flags 0x80).
    return d.d3d && SUCCEEDED(d.d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, d.window,
                                                  D3DCREATE_MIXED_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, &d.device));
}

struct Vertex {
    float x, y, z, rhw;
    D3DCOLOR color;
    float u, v;
};
constexpr DWORD kFvf = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;

void quad(std::vector<Vertex>& v, float x0, float y0, float x1, float y1, float z, D3DCOLOR c) {
    const Vertex a = {x0, y0, z, 1, c, 0, 0}, b = {x1, y0, z, 1, c, 1, 0}, d = {x0, y1, z, 1, c, 0, 1}, e = {x1, y1, z, 1, c, 1, 1};
    v.insert(v.end(), {a, b, d, d, b, e});
}

// A line `width` pixels wide from (x0, y0) to (x1, y1), as two triangles.
void line(std::vector<Vertex>& v, float x0, float y0, float x1, float y1, float width, float z, D3DCOLOR c) {
    const float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
    const float nx = -dy / l * width * 0.5f, ny = dx / l * width * 0.5f;
    const Vertex a = {x0 + nx, y0 + ny, z, 1, c, 0, 0}, b = {x1 + nx, y1 + ny, z, 1, c, 1, 0};
    const Vertex d = {x0 - nx, y0 - ny, z, 1, c, 0, 1}, e = {x1 - nx, y1 - ny, z, 1, c, 1, 1};
    v.insert(v.end(), {a, b, d, d, b, e});
}

// One draw of the test scene and its states.
struct Draw {
    std::vector<Vertex> vertices;
    bool zwrite = true;
    bool ztest = true;
    bool blend = false;      // one-one, as the game's glows
    bool stencil = false;    // writes 8 (REPLACE), as the material tagging
    bool alphaTest = false;  // the gradient texture's alpha, ref 0x80
    // Opaque without depth writes (the player's car body in some frames, captures 276, 279-281): the copy
    // forces depth writes on, so the readable depth must hold it as if the draw had written depth.
    bool forceCopy = false;
};

std::vector<Draw> scene(UINT w, UINT h) {
    std::vector<Draw> draws;
    const float W = static_cast<float>(w), H = static_cast<float>(h);
    Draw ground;
    quad(ground.vertices, 0, H * 0.5f, W, H, 0.9f, 0xFF404040);
    draws.push_back(ground);
    Draw lines; // thin slanted lines: the road edges and cables far away
    for (int i = 0; i < 24; i++) {
        const float y = H * (0.05f + 0.035f * i);
        line(lines.vertices, W * 0.02f, y, W * 0.98f, y + H * 0.11f, 0.35f + 0.05f * (i % 3), 0.5f - 0.01f * i, 0xFFFFFFFF);
    }
    draws.push_back(lines);
    Draw boxes; // a few solid shapes with slanted edges in front of the lines
    for (int i = 0; i < 6; i++) {
        Vertex a = {W * (0.1f + 0.14f * i), H * 0.3f, 0.3f, 1, 0xFFFF8040, 0, 0};
        Vertex b = {W * (0.17f + 0.14f * i), H * 0.38f, 0.3f, 1, 0xFFFF8040, 1, 0};
        Vertex c = {W * (0.12f + 0.14f * i), H * 0.62f, 0.35f, 1, 0xFFFF8040, 0, 1};
        boxes.vertices.insert(boxes.vertices.end(), {a, b, c});
    }
    draws.push_back(boxes);
    Draw glow; // additive glow: no depth writes, stencil bit set (the added light's mark)
    glow.zwrite = false;
    glow.blend = true;
    glow.stencil = true;
    quad(glow.vertices, W * 0.4f, H * 0.2f, W * 0.7f, H * 0.7f, 0.4f, 0xFF202010);
    draws.push_back(glow);
    Draw glass; // blended, no depth, no stencil: must not be copied
    glass.zwrite = false;
    glass.blend = true;
    quad(glass.vertices, W * 0.05f, H * 0.05f, W * 0.3f, H * 0.4f, 0.2f, 0xFF102030);
    draws.push_back(glass);
    Draw fence; // alpha-tested
    fence.alphaTest = true;
    quad(fence.vertices, W * 0.6f, H * 0.55f, W * 0.95f, H * 0.95f, 0.25f, 0xFF80FF80);
    draws.push_back(fence);
    Draw body; // opaque, depth tested, its depth writes off: copied with them on
    body.zwrite = false;
    body.forceCopy = true;
    quad(body.vertices, W * 0.3f, H * 0.72f, W * 0.55f, H * 0.95f, 0.28f, 0xFFC0A0A0);
    draws.push_back(body);
    return draws;
}

// Alpha from 0 to 1 across, in steps of a texel: the alpha test cuts it at 0.5.
IDirect3DTexture9* gradientTexture(IDirect3DDevice9* device) {
    IDirect3DTexture9* t = nullptr;
    if (FAILED(device->CreateTexture(64, 4, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, nullptr))) return nullptr;
    D3DLOCKED_RECT r{};
    t->LockRect(0, &r, nullptr, 0);
    for (int y = 0; y < 4; y++) {
        DWORD* row = reinterpret_cast<DWORD*>(static_cast<unsigned char*>(r.pBits) + y * r.Pitch);
        for (int x = 0; x < 64; x++) row[x] = (static_cast<DWORD>((x % 16) * 17) << 24) | 0xFFFFFF;
    }
    t->UnlockRect(0);
    return t;
}

void setStates(IDirect3DDevice9* device, const Draw& d, IDirect3DTexture9* texture) {
    device->SetRenderState(D3DRS_ZENABLE, d.ztest ? D3DZB_TRUE : D3DZB_FALSE);
    device->SetRenderState(D3DRS_ZWRITEENABLE, d.zwrite);
    device->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, d.blend);
    device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
    device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
    device->SetRenderState(D3DRS_STENCILENABLE, d.stencil);
    device->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_ALWAYS);
    device->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE);
    device->SetRenderState(D3DRS_STENCILREF, 8);
    device->SetRenderState(D3DRS_STENCILWRITEMASK, 0xFF);
    device->SetRenderState(D3DRS_ALPHATESTENABLE, d.alphaTest);
    device->SetRenderState(D3DRS_ALPHAREF, 0x80);
    device->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL);
    device->SetTexture(0, d.alphaTest ? texture : nullptr);
    device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    device->SetTextureStageState(0, D3DTSS_ALPHAOP, d.alphaTest ? D3DTOP_SELECTARG1 : D3DTOP_SELECTARG2);
    device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    device->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
}

struct Run {
    gfx::Target colour;               // A16B16G16R16F: the image (resolved for the MSAA run)
    IDirect3DTexture9* depth = nullptr; // INTZ
    IDirect3DSurface9* depthSurface = nullptr;
    unsigned copies = 0, draws = 0;
    bool stateKept = true;
    bool depthTextureHandled = true; // the readable depth bound as a texture: off for the copy, back after it
    bool depthOnlyKept = true;       // without MSAA: the depth-only pass put colour and depth writes back
    void release() {
        colour.destroy();
        gfx::release(depthSurface);
        gfx::release(depth);
    }
};

bool makeDepth(IDirect3DDevice9* device, UINT w, UINT h, Run& r) {
    if (FAILED(device->CreateTexture(w, h, 1, D3DUSAGE_DEPTHSTENCIL, kINTZ, D3DPOOL_DEFAULT, &r.depth, nullptr)) || !r.depth) return false;
    r.depth->GetSurfaceLevel(0, &r.depthSurface);
    return r.colour.create(device, w, h, D3DFMT_A16B16G16R16F);
}

bool sameState(IDirect3DDevice9* device, IDirect3DSurface9* rt, IDirect3DSurface9* ds, const D3DVIEWPORT9& vp, const RECT& sc) {
    IDirect3DSurface9 *nowRt = nullptr, *nowDs = nullptr;
    device->GetRenderTarget(0, &nowRt);
    device->GetDepthStencilSurface(&nowDs);
    D3DVIEWPORT9 nowVp{};
    RECT nowSc{};
    DWORD write = 0;
    device->GetViewport(&nowVp);
    device->GetScissorRect(&nowSc);
    device->GetRenderState(D3DRS_COLORWRITEENABLE, &write);
    const bool same = nowRt == rt && nowDs == ds && !memcmp(&nowVp, &vp, sizeof(vp)) && !memcmp(&nowSc, &sc, sizeof(sc)) && write == 0xF;
    if (nowRt) nowRt->Release();
    if (nowDs) nowDs->Release();
    return same;
}

// Draws the scene. multisampled: into msaa::targets() with the copies into r.depth, else into r's own.
void drawScene(IDirect3DDevice9* device, const std::vector<Draw>& draws, IDirect3DTexture9* texture, Run& r, bool multisampled,
               bool alphaToCoverage, UINT w, UINT h) {
    const msaa::Targets& t = msaa::targets();
    // Last frame's depth in the readable buffer: the mirrored clear has to wipe it.
    device->SetRenderTarget(0, r.colour.surface);
    device->SetDepthStencilSurface(r.depthSurface);
    device->Clear(0, nullptr, D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0, 0.97f, 5);
    IDirect3DSurface9* rt = multisampled ? t.scene : r.colour.surface;
    IDirect3DSurface9* ds = multisampled ? t.depth : r.depthSurface;
    device->SetRenderTarget(0, rt);
    device->SetDepthStencilSurface(ds);
    const D3DVIEWPORT9 vp = {0, 0, w, h, 0.0f, 1.0f};
    device->SetViewport(&vp);
    const RECT sc = {0, 0, static_cast<LONG>(w), static_cast<LONG>(h)};
    device->SetScissorRect(&sc);
    device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    device->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    device->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0, 1.0f, 0);
    if (multisampled) msaa::mirrorClear(device, r.depthSurface, 0, nullptr, D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 1.0f, 0);
    device->SetVertexShader(nullptr);
    device->SetPixelShader(nullptr);
    device->SetFVF(kFvf);
    device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    device->SetRenderState(D3DRS_LIGHTING, FALSE);
    for (const Draw& d : draws) {
        setStates(device, d, texture);
        const bool atoc = multisampled && alphaToCoverage && d.alphaTest;
        if (atoc) device->SetRenderState(D3DRS_ADAPTIVETESS_Y, msaa::kAlphaToCoverage);
        const UINT prims = static_cast<UINT>(d.vertices.size() / 3);
        device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, prims, d.vertices.data(), sizeof(Vertex));
        r.draws++;
        if (atoc) device->SetRenderState(D3DRS_ADAPTIVETESS_Y, D3DFMT_UNKNOWN);
        // Without MSAA (the game's own depth is the readable one): the body once more, depth only, as the
        // plugin does (carDepthPassBegin): the image as drawn, the depth with the body.
        if (!multisampled && d.forceCopy) {
            DWORD cw0 = 0, zw0 = 0;
            device->GetRenderState(D3DRS_COLORWRITEENABLE, &cw0);
            device->GetRenderState(D3DRS_ZWRITEENABLE, &zw0);
            msaa::DepthOnlyPass pass;
            msaa::beginDepthOnly(device, pass);
            device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, prims, d.vertices.data(), sizeof(Vertex));
            msaa::endDepthOnly(device, pass);
            DWORD cw1 = 0, zw1 = 0;
            device->GetRenderState(D3DRS_COLORWRITEENABLE, &cw1);
            device->GetRenderState(D3DRS_ZWRITEENABLE, &zw1);
            r.depthOnlyKept = r.depthOnlyKept && cw1 == cw0 && zw1 == zw0 && zw0 == FALSE;
        }
        if (multisampled && (msaa::writesDepthOrStencil(device) || d.forceCopy)) {
            msaa::DepthCopy copy;
            // The readable depth left bound as a texture (stage 7, the scene doesn't sample it): the copy
            // must still write its depth (checked bit for bit below) and give the stage back.
            device->SetTexture(7, r.depth);
            if (msaa::beginDepthCopy(device, r.depthSurface, copy, d.forceCopy)) {
                IDirect3DBaseTexture9* during = nullptr;
                device->GetTexture(7, &during);
                r.depthTextureHandled = r.depthTextureHandled && !during && copy.unboundMask == (1u << 7);
                if (during) during->Release();
                device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, prims, d.vertices.data(), sizeof(Vertex));
                msaa::endDepthCopy(device, copy);
                IDirect3DBaseTexture9* after = nullptr;
                device->GetTexture(7, &after);
                r.depthTextureHandled = r.depthTextureHandled && after == r.depth;
                if (after) after->Release();
                r.copies++;
                DWORD zwrite = 2;
                device->GetRenderState(D3DRS_ZWRITEENABLE, &zwrite);
                r.stateKept = r.stateKept && sameState(device, rt, ds, vp, sc) && zwrite == static_cast<DWORD>(d.zwrite ? TRUE : FALSE);
            }
            device->SetTexture(7, nullptr);
        }
    }
    device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    if (multisampled) msaa::resolve(device, r.colour.surface, nullptr);
}

std::vector<float> readFloat(IDirect3DDevice9* device, IDirect3DSurface9* target, UINT w, UINT h) {
    std::vector<float> out;
    IDirect3DSurface9* sys = nullptr;
    if (FAILED(device->CreateOffscreenPlainSurface(w, h, D3DFMT_R32F, D3DPOOL_SYSTEMMEM, &sys, nullptr))) return out;
    if (SUCCEEDED(device->GetRenderTargetData(target, sys))) {
        D3DLOCKED_RECT r{};
        if (SUCCEEDED(sys->LockRect(&r, nullptr, D3DLOCK_READONLY))) {
            out.resize(static_cast<size_t>(w) * h);
            for (UINT y = 0; y < h; y++) memcpy(&out[y * w], static_cast<unsigned char*>(r.pBits) + y * r.Pitch, w * sizeof(float));
            sys->UnlockRect();
        }
    }
    sys->Release();
    return out;
}

// The depth (INTZ .r) into an R32F target, read back.
std::vector<float> readDepth(IDirect3DDevice9* device, gfx::Quad& quad, IDirect3DPixelShader9* ps, IDirect3DTexture9* depth, UINT w, UINT h) {
    gfx::Target out;
    std::vector<float> values;
    if (!out.create(device, w, h, D3DFMT_R32F)) return values;
    device->SetRenderTarget(0, out.surface);
    device->SetDepthStencilSurface(nullptr);
    device->SetRenderState(D3DRS_ZENABLE, FALSE);
    device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    device->SetPixelShader(ps);
    device->SetTexture(0, depth);
    device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    quad.draw(device, w, h);
    device->SetTexture(0, nullptr);
    device->SetPixelShader(nullptr);
    values = readFloat(device, out.surface, w, h);
    out.destroy();
    return values;
}

// 1 where the stencil holds 8, else 0 (a stencil-tested clear-colour quad), read back.
std::vector<float> readStencil(IDirect3DDevice9* device, gfx::Quad& quad, IDirect3DPixelShader9* one, IDirect3DSurface9* depth, UINT w, UINT h) {
    gfx::Target out;
    std::vector<float> values;
    if (!out.create(device, w, h, D3DFMT_R32F)) return values;
    device->SetRenderTarget(0, out.surface);
    device->SetDepthStencilSurface(depth);
    device->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.0f, 0);
    device->SetRenderState(D3DRS_ZENABLE, FALSE);
    device->SetRenderState(D3DRS_STENCILENABLE, TRUE);
    device->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_EQUAL);
    device->SetRenderState(D3DRS_STENCILREF, 8);
    device->SetRenderState(D3DRS_STENCILMASK, 0xFF);
    device->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_KEEP);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    device->SetPixelShader(one);
    quad.draw(device, w, h);
    device->SetPixelShader(nullptr);
    device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    device->SetDepthStencilSurface(nullptr);
    values = readFloat(device, out.surface, w, h);
    out.destroy();
    return values;
}

// The colour's red channel (half floats) read back.
std::vector<float> readRed(IDirect3DDevice9* device, gfx::Quad& quad, IDirect3DPixelShader9* red, IDirect3DTexture9* colour, UINT w, UINT h) {
    return readDepth(device, quad, red, colour, w, h); // the same pass: .r of a texture into R32F
}

const char* kReadPS = "sampler2D s : register(s0);\nfloat4 main(float2 uv : TEXCOORD0) : COLOR0 { return tex2D(s, uv).r; }\n";
const char* kOnePS = "float4 main(float2 uv : TEXCOORD0) : COLOR0 { return 1.0; }\n";

struct Bench {
    double gpuMs = 0.0, cpuMs = 0.0;
};

// 2560x1440: `meshes` draws of a dense grid across the screen (front to back, depth writes), the way
// without MSAA and the MSAA way with its copies and resolve. GPU time by timestamps, CPU time by the clock.
Bench bench(IDirect3DDevice9* device, D3DMULTISAMPLE_TYPE samples, int meshes, bool copies = true) {
    const UINT w = 2560, h = 1440;
    Bench result;
    Run r;
    if (!makeDepth(device, w, h, r)) return result;
    if (samples != D3DMULTISAMPLE_NONE && !msaa::ensure(device, w, h, samples, true)) {
        r.release();
        return result;
    }
    // A patch of a 40x24 grid of small quads (1920 triangles) an eighth of the screen wide and high; each
    // mesh is one at its own place and depth: about 4.7 times the screen covered, as a busy track view.
    const int cols = 40, rows = 24;
    const float pw = w / 8.0f, ph = h / 8.0f;
    std::vector<Vertex> grid;
    for (int y = 0; y < rows; y++) {
        for (int x = 0; x < cols; x++) {
            const float x0 = pw * x / cols, y0 = ph * y / rows, x1 = pw * (x + 1) / cols, y1 = ph * (y + 1) / rows;
            const Vertex a = {x0, y0, 0, 1, 0xFF808080, 0, 0}, b = {x1, y0 + 0.4f, 0, 1, 0xFF808080, 1, 0};
            const Vertex c = {x0 + 0.3f, y1, 0, 1, 0xFF808080, 0, 1}, d = {x1, y1, 0, 1, 0xFF808080, 1, 1};
            grid.insert(grid.end(), {a, b, c, c, b, d});
        }
    }
    IDirect3DVertexBuffer9* vb = nullptr;
    const UINT perMesh = static_cast<UINT>(grid.size());
    device->CreateVertexBuffer(perMesh * meshes * sizeof(Vertex), D3DUSAGE_WRITEONLY, kFvf, D3DPOOL_DEFAULT, &vb, nullptr);
    if (!vb) {
        r.release();
        return result;
    }
    Vertex* p = nullptr;
    vb->Lock(0, 0, reinterpret_cast<void**>(&p), 0);
    for (int m = 0; m < meshes; m++) {
        const float z = 0.1f + 0.8f * static_cast<float>((m * 37) % meshes) / meshes;
        const float ox = (w - pw) * static_cast<float>((m * 53) % 97) / 96.0f, oy = (h - ph) * static_cast<float>((m * 29) % 89) / 88.0f;
        for (UINT i = 0; i < perMesh; i++) {
            p[m * perMesh + i] = grid[i];
            p[m * perMesh + i].x += ox;
            p[m * perMesh + i].y += oy;
            p[m * perMesh + i].z = z;
        }
    }
    vb->Unlock();
    IDirect3DQuery9 *disjoint = nullptr, *begin = nullptr, *end = nullptr, *freq = nullptr;
    device->CreateQuery(D3DQUERYTYPE_TIMESTAMPDISJOINT, &disjoint);
    device->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &begin);
    device->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &end);
    device->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ, &freq);
    const msaa::Targets& t = msaa::targets();
    const bool ms = samples != D3DMULTISAMPLE_NONE;
    const int frames = 30;
    double gpu = 0.0, cpu = 0.0;
    int measured = 0;
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    for (int frame = 0; frame < frames + 3; frame++) {
        device->BeginScene();
        if (disjoint) disjoint->Issue(D3DISSUE_BEGIN);
        if (begin) begin->Issue(D3DISSUE_END);
        LARGE_INTEGER c0, c1;
        QueryPerformanceCounter(&c0);
        device->SetRenderTarget(0, ms ? t.scene : r.colour.surface);
        device->SetDepthStencilSurface(ms ? t.depth : r.depthSurface);
        device->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0, 1.0f, 0);
        if (ms) msaa::mirrorClear(device, r.depthSurface, 0, nullptr, D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 1.0f, 0);
        device->SetVertexShader(nullptr);
        device->SetPixelShader(nullptr);
        device->SetFVF(kFvf);
        device->SetStreamSource(0, vb, 0, sizeof(Vertex));
        Draw opaque;
        setStates(device, opaque, nullptr);
        for (int m = 0; m < meshes; m++) {
            device->DrawPrimitive(D3DPT_TRIANGLELIST, m * perMesh, perMesh / 3);
            if (ms && copies && msaa::writesDepthOrStencil(device)) {
                msaa::DepthCopy copy;
                if (msaa::beginDepthCopy(device, r.depthSurface, copy)) {
                    device->DrawPrimitive(D3DPT_TRIANGLELIST, m * perMesh, perMesh / 3);
                    msaa::endDepthCopy(device, copy);
                }
            }
        }
        if (ms) msaa::resolve(device, r.colour.surface, nullptr);
        QueryPerformanceCounter(&c1);
        if (end) end->Issue(D3DISSUE_END);
        if (disjoint) disjoint->Issue(D3DISSUE_END);
        if (freq) freq->Issue(D3DISSUE_END);
        device->EndScene();
        UINT64 b = 0, e = 0, fr = 0;
        BOOL dis = TRUE;
        if (disjoint && begin && end && freq) {
            while (disjoint->GetData(&dis, sizeof(dis), D3DGETDATA_FLUSH) == S_FALSE) {}
            while (begin->GetData(&b, sizeof(b), D3DGETDATA_FLUSH) == S_FALSE) {}
            while (end->GetData(&e, sizeof(e), D3DGETDATA_FLUSH) == S_FALSE) {}
            while (freq->GetData(&fr, sizeof(fr), D3DGETDATA_FLUSH) == S_FALSE) {}
        }
        if (frame >= 3 && !dis && fr) {
            gpu += static_cast<double>(e - b) * 1000.0 / static_cast<double>(fr);
            cpu += static_cast<double>(c1.QuadPart - c0.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart);
            measured++;
        }
    }
    if (measured) {
        result.gpuMs = gpu / measured;
        result.cpuMs = cpu / measured;
    }
    gfx::release(disjoint);
    gfx::release(begin);
    gfx::release(end);
    gfx::release(freq);
    vb->Release();
    r.release();
    return result;
}

} // namespace

// Alpha to coverage only for cut-out textures (msaa::alphaCounts): a fence-like mask passes, a pad whose
// alpha is half everywhere (TMUF's turbo pads, capture 237) does not.
void alphaChecks() {
    std::vector<BYTE> argb(16 * 16 * 4, 0);
    for (int i = 0; i < 16 * 16; i++) argb[i * 4 + 3] = (i % 16) < 8 ? 255 : 0; // half opaque, half cut
    argb[3] = 128;                                                                // one soft edge texel
    unsigned visible = 0, soft = 0;
    check(msaa::alphaCounts(D3DFMT_A8R8G8B8, argb.data(), 64, 16, 16, 64, visible, soft) && visible == 128 && soft == 1,
          "a cut-out mask: 128 visible texels, one soft");
    check(static_cast<double>(soft) / visible <= msaa::kMaxSoftShare, "the cut-out gets alpha to coverage");
    for (int i = 0; i < 16 * 16; i++) argb[i * 4 + 3] = 140; // the turbo pad: alpha well below 1 everywhere
    check(msaa::alphaCounts(D3DFMT_A8R8G8B8, argb.data(), 64, 16, 16, 64, visible, soft) && visible == 256 && soft == 256,
          "a pad with alpha 140 everywhere: all of it see-through");
    check(static_cast<double>(soft) / visible > msaa::kMaxSoftShare, "the pad gets no alpha to coverage");
    // DXT5: endpoints 255 and 0, every index 0 (255) in one block, every index 1 (0) in the other.
    const BYTE dxt5[32] = {255, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 255, 0, 0x49, 0x92, 0x24, 0x49, 0x92, 0x24, 0, 0, 0, 0, 0, 0, 0, 0};
    check(msaa::alphaCounts(D3DFMT_DXT5, dxt5, 32, 8, 4, 64, visible, soft) && visible == 16 && soft == 0, "DXT5: one opaque block, one cut");
    check(!msaa::alphaCounts(D3DFMT_R5G6B5, argb.data(), 32, 16, 16, 64, visible, soft), "a format without alpha: not judged");
}

// Coverage mips (msaa::decodeLevel, coverageDown, makeCoverageTexture): a 1-bit grate keeps its share
// of holes in every smaller level, where the game's own levels are masks of their own.
void coverageChecks(IDirect3DDevice9* device) {
    // DXT1, 3-colour mode (c0 <= c1): index 3 is transparent black. Texels 0-7 index 0 (c0 red), 8-15 index 3.
    const BYTE dxt1[8] = {0x00, 0xF8, 0xFF, 0xFF, 0x00, 0x00, 0xFF, 0xFF};
    DWORD texels[16] = {};
    check(msaa::decodeLevel(D3DFMT_DXT1, dxt1, 8, 4, 4, texels) && texels[0] == 0xFFFF0000u && texels[15] == 0u,
          "DXT1 decoded: an opaque red texel, a transparent black one");
    // A grate: 16 x 16 texels, a hole of 2 x 2 in every 4 x 4 (a quarter cut), alpha 0 or 1 only.
    const UINT n = 16;
    std::vector<float> level(n * n * 4, 0.0f);
    for (UINT y = 0; y < n; y++)
        for (UINT x = 0; x < n; x++) {
            const bool hole = (x % 4) < 2 && (y % 4) < 2;
            float* p = &level[(y * n + x) * 4];
            p[0] = p[1] = p[2] = hole ? 0.0f : 0.6f; // premultiplied: 0.6 grey where opaque
            p[3] = hole ? 0.0f : 1.0f;
        }
    bool kept = true;
    UINT size = n;
    while (size > 1) {
        std::vector<float> next((size / 2) * (size / 2) * 4, 0.0f);
        msaa::coverageDown(level.data(), size, size, next.data());
        level.swap(next);
        size /= 2;
        double alpha = 0.0, colour = 0.0;
        for (UINT i = 0; i < size * size; i++) {
            alpha += level[i * 4 + 3];
            colour += level[i * 4 + 3] > 0.0f ? level[i * 4] / level[i * 4 + 3] : 0.6;
        }
        alpha /= size * size;
        colour /= size * size;
        if (fabs(alpha - 0.75) > 1e-4 || fabs(colour - 0.6) > 1e-4) kept = false;
    }
    check(kept, "coverage mips: every level 3/4 covered, the colour of the opaque texels (0.6)");
    if (!device) return;
    IDirect3DTexture9* source = nullptr;
    if (FAILED(device->CreateTexture(n, n, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &source, nullptr)) || !source) {
        check(false, "a source texture for the coverage copy");
        return;
    }
    D3DLOCKED_RECT lr{};
    if (SUCCEEDED(source->LockRect(0, &lr, nullptr, 0))) {
        for (UINT y = 0; y < n; y++)
            for (UINT x = 0; x < n; x++)
                reinterpret_cast<DWORD*>(static_cast<BYTE*>(lr.pBits) + y * lr.Pitch)[x] = (x % 4) < 2 && (y % 4) < 2 ? 0u : 0xFF999999u;
        source->UnlockRect(0);
    }
    const char* why = nullptr;
    IDirect3DTexture9* copy = msaa::makeCoverageTexture(device, source, &why);
    check(copy && copy->GetLevelCount() == source->GetLevelCount() && !why, "the coverage copy made, with the source's levels");
    gfx::release(copy);
    source->Release();
    IDirect3DTexture9* single = nullptr;
    if (SUCCEEDED(device->CreateTexture(n, n, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &single, nullptr)) && single) {
        copy = msaa::makeCoverageTexture(device, single, &why);
        check(!copy && why, "no coverage copy for a texture without mip levels");
        gfx::release(copy);
        single->Release();
    }
}

// --grates <dir>: a perforated grate on a ground plane at a grazing angle, drawn on this card with 8x
// MSAA and its alpha to coverage, as the plugin draws Stadium's grates: once with 1-bit mips (every level
// a thresholded mask, as the game's DXT1 grates), once with the coverage copy and its bias. Two frames
// each, the second with the camera moved by a fraction of a pixel; and a reference (4x the size, boxed
// down). Writes <dir>\grate_<case>_<frame>.bmp and prints the shimmer (mean change between the frames)
// and the error against the reference in the far half.
bool writeBmp24(const char* path, const std::vector<DWORD>& px, UINT w, UINT h) {
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    const UINT row = (w * 3 + 3) & ~3u;
    const DWORD size = 54 + row * h;
    BYTE header[54] = {'B', 'M'};
    memcpy(header + 2, &size, 4);
    const DWORD offset = 54, info = 40, planesBits = 1 | (24 << 16), imageSize = row * h;
    const LONG width = static_cast<LONG>(w), height = static_cast<LONG>(h);
    memcpy(header + 10, &offset, 4);
    memcpy(header + 14, &info, 4);
    memcpy(header + 18, &width, 4);
    memcpy(header + 22, &height, 4);
    memcpy(header + 26, &planesBits, 4);
    memcpy(header + 34, &imageSize, 4);
    fwrite(header, 1, 54, f);
    std::vector<BYTE> line(row, 0);
    for (UINT y = 0; y < h; y++) {
        const DWORD* src = &px[(h - 1 - y) * w];
        for (UINT x = 0; x < w; x++) {
            line[x * 3] = src[x] & 255;
            line[x * 3 + 1] = (src[x] >> 8) & 255;
            line[x * 3 + 2] = (src[x] >> 16) & 255;
        }
        fwrite(line.data(), 1, row, f);
    }
    fclose(f);
    return true;
}

int gratesDemo(IDirect3DDevice9* device, const char* dir, float radius) {
    const UINT T = 512, period = 8;
    // radius: the holes' in texels, every 8 (3: 44% holes; 3.4: 57%, the grate less than half there)
    // The game's way: level 0 a mask, every smaller level boxed and cut at one half again (1-bit alpha);
    // the colour boxed with the holes' black in it (DXT1's transparent texels are black).
    IDirect3DTexture9* source = nullptr;
    if (FAILED(device->CreateTexture(T, T, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &source, nullptr))) return 2;
    std::vector<float> rgb(T * T), alpha(T * T);
    for (UINT y = 0; y < T; y++)
        for (UINT x = 0; x < T; x++) {
            const float cx = (x % period) + 0.5f - period / 2.0f, cy = (y % period) + 0.5f - period / 2.0f;
            const bool hole = cx * cx + cy * cy < radius * radius;
            alpha[y * T + x] = hole ? 0.0f : 1.0f;
            rgb[y * T + x] = hole ? 0.0f : 0.62f + 0.08f * (((x / 64) + (y / 64)) & 1); // a little plate pattern
        }
    UINT size = T;
    for (DWORD level = 0; level < source->GetLevelCount(); level++) {
        if (level > 0) {
            const UINT n = size / 2;
            std::vector<float> r2(n * n), a2(n * n);
            for (UINT y = 0; y < n; y++)
                for (UINT x = 0; x < n; x++) {
                    float r = 0, a = 0;
                    for (int k = 0; k < 4; k++) {
                        r += rgb[(2 * y + k / 2) * size + 2 * x + k % 2];
                        a += alpha[(2 * y + k / 2) * size + 2 * x + k % 2];
                    }
                    r2[y * n + x] = r / 4;
                    a2[y * n + x] = a / 4 >= 0.5f ? 1.0f : 0.0f;
                }
            rgb.swap(r2);
            alpha.swap(a2);
            size = n;
        }
        D3DLOCKED_RECT lr{};
        if (FAILED(source->LockRect(level, &lr, nullptr, 0))) return 2;
        for (UINT y = 0; y < size; y++)
            for (UINT x = 0; x < size; x++) {
                const DWORD c = static_cast<DWORD>(rgb[y * size + x] * 255.0f + 0.5f);
                reinterpret_cast<DWORD*>(static_cast<BYTE*>(lr.pBits) + y * lr.Pitch)[x] = (alpha[y * size + x] > 0.5f ? 0xFF000000u : 0u) | c << 16 | c << 8 | c;
            }
        source->UnlockRect(level);
    }
    IDirect3DTexture9* game = nullptr;
    if (FAILED(device->CreateTexture(T, T, source->GetLevelCount(), 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &game, nullptr)) ||
        FAILED(device->UpdateTexture(source, game)))
        return 2;
    const char* why = nullptr;
    IDirect3DTexture9* coverage = msaa::makeCoverageTexture(device, source, &why);
    if (!coverage) {
        printf("grates: no coverage copy: %s\n", why ? why : "?");
        return 2;
    }
    const UINT W = 960, H = 540;
    struct Case {
        const char* name;
        IDirect3DTexture9* texture;
        float bias;
        UINT scale;
    } cases[] = {{"today", game, 0.0f, 1}, {"fix", coverage, 0.5f, 1}, {"fix_nobias", coverage, 0.0f, 1}, {"reference", coverage, 0.0f, 4}};
    constexpr int kCases = 4, kReference = 3;
    std::vector<DWORD> images[kCases][2];
    for (int c = 0; c < kCases; c++) {
        const UINT w = W * cases[c].scale, h = H * cases[c].scale;
        IDirect3DSurface9 *ms = nullptr, *single = nullptr, *readback = nullptr;
        if (FAILED(device->CreateRenderTarget(w, h, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_8_SAMPLES, 0, FALSE, &ms, nullptr)) ||
            FAILED(device->CreateRenderTarget(w, h, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &single, nullptr)) ||
            FAILED(device->CreateOffscreenPlainSurface(w, h, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &readback, nullptr)))
            return 2;
        for (int frame = 0; frame < 2; frame++) {
            // Camera 1.2 m above the ground, looking down 8 degrees, 60 degrees wide; the grate repeats every 4 m.
            const float pitch = 8.0f * 3.14159265f / 180.0f, height = 1.2f, tile = 4.0f;
            const float focal = (w / 2.0f) / tanf(30.0f * 3.14159265f / 180.0f);
            const float shiftX = frame ? 0.37f * cases[c].scale : 0.0f, shiftY = frame ? 0.61f * cases[c].scale : 0.0f;
            auto vertex = [&](float X, float Z) {
                const float yc = -height * cosf(pitch) + Z * sinf(pitch), zc = height * sinf(pitch) + Z * cosf(pitch);
                Vertex v = {w / 2.0f + focal * X / zc - 0.5f + shiftX, h / 2.0f - focal * yc / zc - 0.5f + shiftY, 0.5f, 1.0f / zc, 0xFFFFFFFF,
                            X / tile, Z / tile};
                return v;
            };
            std::vector<Vertex> v;
            const float z0 = 1.5f, z1 = 400.0f, x0 = -14.0f, x1 = 14.0f;
            // In strips along the depth, so no vertex is far outside the screen.
            for (float za = z0; za < z1; za *= 1.5f) {
                const float zb = std::min(za * 1.5f, z1);
                const Vertex a = vertex(x0, za), b = vertex(x1, za), d = vertex(x0, zb), e = vertex(x1, zb);
                v.insert(v.end(), {a, b, d, d, b, e});
            }
            device->SetRenderTarget(0, ms);
            device->SetDepthStencilSurface(nullptr);
            device->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_XRGB(30, 46, 24), 1.0f, 0); // the grass below
            device->BeginScene();
            device->SetRenderState(D3DRS_ZENABLE, FALSE);
            device->SetRenderState(D3DRS_LIGHTING, FALSE);
            device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
            device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
            device->SetRenderState(D3DRS_ALPHATESTENABLE, TRUE);
            device->SetRenderState(D3DRS_ALPHAREF, 128);
            device->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL);
            device->SetRenderState(D3DRS_ADAPTIVETESS_Y, msaa::kAlphaToCoverage);
            device->SetPixelShader(nullptr);
            device->SetVertexShader(nullptr);
            device->SetFVF(kFvf);
            device->SetTexture(0, cases[c].texture);
            device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
            device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
            device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
            device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
            device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
            device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
            device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
            device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_ANISOTROPIC); // as with TextureFiltering 8x
            device->SetSamplerState(0, D3DSAMP_MAXANISOTROPY, 8);
            device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
            device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
            DWORD bias = 0;
            memcpy(&bias, &cases[c].bias, 4);
            device->SetSamplerState(0, D3DSAMP_MIPMAPLODBIAS, bias);
            device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(v.size() / 3), v.data(), sizeof(Vertex));
            device->EndScene();
            device->SetRenderState(D3DRS_ADAPTIVETESS_Y, D3DFMT_UNKNOWN);
            device->SetTexture(0, nullptr);
            device->StretchRect(ms, nullptr, single, nullptr, D3DTEXF_NONE);
            device->GetRenderTargetData(single, readback);
            D3DLOCKED_RECT lr{};
            readback->LockRect(&lr, nullptr, D3DLOCK_READONLY);
            std::vector<DWORD>& out = images[c][frame];
            out.assign(W * H, 0);
            const UINT s = std::max(1u, cases[c].scale);
            for (UINT y = 0; y < H; y++)
                for (UINT x = 0; x < W; x++) {
                    DWORD sum[3] = {};
                    for (UINT j = 0; j < s; j++)
                        for (UINT i = 0; i < s; i++) {
                            const DWORD p = reinterpret_cast<const DWORD*>(static_cast<const BYTE*>(lr.pBits) + (y * s + j) * lr.Pitch)[x * s + i];
                            for (int k = 0; k < 3; k++) sum[k] += (p >> (8 * k)) & 255;
                        }
                    out[y * W + x] = 0xFF000000u | (sum[2] / (s * s)) << 16 | (sum[1] / (s * s)) << 8 | (sum[0] / (s * s));
                }
            readback->UnlockRect();
            char path[MAX_PATH];
            sprintf_s(path, "%s\\grate_%s_%c.bmp", dir, cases[c].name, frame ? 'b' : 'a');
            writeBmp24(path, out, W, H);
        }
        ms->Release();
        single->Release();
        readback->Release();
    }
    // Far away: the rows from 4 to 80 px below the horizon (about 150 m to 12 m; the holes reach a pixel at 25 m).
    const UINT horizon = static_cast<UINT>(H / 2.0f - (W / 2.0f) / tanf(30.0f * 3.14159265f / 180.0f) * tanf(8.0f * 3.14159265f / 180.0f));
    auto band = [&](const std::vector<DWORD>& a, const std::vector<DWORD>& b) {
        double sum = 0;
        UINT count = 0;
        for (UINT y = horizon + 4; y < horizon + 80; y++)
            for (UINT x = 0; x < W; x++, count++)
                for (int k = 0; k < 3; k++) sum += abs(static_cast<int>((a[y * W + x] >> (8 * k)) & 255) - static_cast<int>((b[y * W + x] >> (8 * k)) & 255));
        return sum / (count * 3.0);
    };
    for (int c = 0; c < kCases; c++)
        printf("grates %-10s: change from frame to frame %.2f/255, against the reference %.2f/255 (far away, unfiltered)\n", cases[c].name,
               band(images[c][0], images[c][1]), band(images[c][0], images[kReference][0]));
    coverage->Release();
    game->Release();
    source->Release();
    return 0;
}

int main(int argc, char** argv) {
    const bool doBench = argc > 1 && !strcmp(argv[1], "--bench");
    const char* gratesDir = argc > 2 && !strcmp(argv[1], "--grates") ? argv[2] : nullptr;
    {
        // Never the game's folder (any log line of the code under test goes here).
        wchar_t temp[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, temp);
        log::setDataDir(std::wstring(temp) + L"tmvs_msaatest");
        CreateDirectoryW((std::wstring(temp) + L"tmvs_msaatest").c_str(), nullptr);
    }
    alphaChecks();
    Device d;
    if (!createDevice(d)) {
        printf("SKIP: msaatest: no Direct3D 9 device (no graphics card here)\n");
        return 77; // CTest: skipped
    }
    IDirect3DDevice9* device = d.device;
    if (gratesDir) return gratesDemo(device, gratesDir, argc > 3 ? static_cast<float>(atof(argv[3])) : 3.0f);
    D3DADAPTER_IDENTIFIER9 id{};
    d.d3d->GetAdapterIdentifier(D3DADAPTER_DEFAULT, 0, &id);
    printf("msaatest on %s\n", id.Description);

    const char* why = nullptr;
    const D3DMULTISAMPLE_TYPE samples = msaa::samplesFor(device, 4, &why);
    printf("  samples for 4x: %d%s%s\n", static_cast<int>(samples), why ? ", " : "", why ? why : "");
    const D3DMULTISAMPLE_TYPE eight = msaa::samplesFor(device, 8, &why);
    printf("  samples for 8x: %d\n", static_cast<int>(eight));
    check(msaa::samplesFor(device, 1, &why) == D3DMULTISAMPLE_NONE && why, "MSAASamples below 2: none, with a reason (the SMAA fallback)");
    printf("  alpha to coverage: %s\n", msaa::alphaToCoverageSupported(device) ? "yes" : "no");
    coverageChecks(device);
    printf("  memory at 2560x1440: 4x %.0f MB, 8x %.0f MB (image, added light, depth)\n",
           msaa::megabytesFor(2560, 1440, D3DMULTISAMPLE_4_SAMPLES, true), msaa::megabytesFor(2560, 1440, D3DMULTISAMPLE_8_SAMPLES, true));
    if (samples == D3DMULTISAMPLE_NONE) {
        printf("msaatest: this card has no MSAA for the float image; the plugin uses SMAA\n");
        return 0;
    }

    const UINT w = 640, h = 360;
    gfx::Quad quad;
    IDirect3DPixelShader9* readPS = gfx::compilePixelShader(device, kReadPS, "main", "MsaaTestRead");
    IDirect3DPixelShader9* onePS = gfx::compilePixelShader(device, kOnePS, "main", "MsaaTestOne");
    IDirect3DTexture9* texture = gradientTexture(device);
    if (!quad.init(device) || !readPS || !onePS || !texture) {
        printf("msaatest: shaders or texture failed\n");
        return 2;
    }
    const std::vector<Draw> draws = scene(w, h);
    const bool atoc = msaa::alphaToCoverageSupported(device);
    for (int pass = 0; pass < 2; pass++) {
        const D3DMULTISAMPLE_TYPE n = pass == 0 ? samples : (eight != D3DMULTISAMPLE_NONE ? eight : samples);
        printf("%dx:\n", static_cast<int>(n));
        check(msaa::ensure(device, w, h, n, true), "targets made");
        const msaa::Targets& t = msaa::targets();
        printf("  depth copies through %s\n", t.colourlessIsNull ? "the NULL format" : "an 8-bit target");
        Run single, multi;
        if (!makeDepth(device, w, h, single) || !makeDepth(device, w, h, multi)) {
            printf("msaatest: targets failed\n");
            return 2;
        }
        device->BeginScene();
        drawScene(device, draws, texture, single, false, false, w, h);
        drawScene(device, draws, texture, multi, true, atoc, w, h);
        const std::vector<float> depthA = readDepth(device, quad, readPS, single.depth, w, h);
        const std::vector<float> depthB = readDepth(device, quad, readPS, multi.depth, w, h);
        const std::vector<float> stencilA = readStencil(device, quad, onePS, single.depthSurface, w, h);
        const std::vector<float> stencilB = readStencil(device, quad, onePS, multi.depthSurface, w, h);
        const std::vector<float> redA = readRed(device, quad, readPS, single.colour.texture, w, h);
        const std::vector<float> redB = readRed(device, quad, readPS, multi.colour.texture, w, h);
        device->EndScene();
        if (depthA.empty() || depthB.empty() || stencilA.empty() || stencilB.empty() || redA.empty() || redB.empty()) {
            printf("msaatest: read-back failed\n");
            return 2;
        }
        // The colours the single-sample image has (each draw's and their blends): a resolved pixel with a
        // value none of them has is a soft edge.
        std::vector<int> palette;
        for (float a : redA) {
            const int q = static_cast<int>(lroundf(a * 4096.0f));
            if (std::find(palette.begin(), palette.end(), q) == palette.end()) palette.push_back(q);
        }
        size_t depthDiff = 0, stencilDiff = 0, written = 0, marked = 0, soft = 0, cleared = 0;
        double sumA = 0.0, sumB = 0.0;
        for (size_t i = 0; i < depthA.size(); i++) {
            depthDiff += memcmp(&depthA[i], &depthB[i], sizeof(float)) != 0;
            stencilDiff += stencilA[i] != stencilB[i];
            written += depthB[i] < 1.0f;
            cleared += depthB[i] == 1.0f || depthB[i] <= 0.91f; // none of the 0.97 left from "last frame"
            marked += stencilB[i] > 0.5f;
            const int q = static_cast<int>(lroundf(redB[i] * 4096.0f));
            bool known = false;
            for (int p : palette) known = known || abs(p - q) <= 2;
            soft += !known;
            sumA += redA[i];
            sumB += redB[i];
        }
        printf("  %zu of %zu pixels with depth, %zu with the stencil mark; %u of %u draws copied\n", written, depthA.size(), marked, multi.copies,
               multi.draws);
        check(written > depthA.size() / 3 && marked > 1000, "the scene wrote depth and stencil");
        // The opaque body without depth writes (quad at 0.3..0.55 x 0.72..0.95, depth 0.28): in both depths.
        const size_t bodyAt = static_cast<size_t>(h * 0.83f) * w + static_cast<size_t>(w * 0.42f);
        printf("  the body's depth: %.4f without MSAA, %.4f with\n", depthA[bodyAt], depthB[bodyAt]);
        check(fabsf(depthA[bodyAt] - 0.28f) < 1e-3f && single.depthOnlyKept,
              "without MSAA the depth-only pass put the body into the game's depth, colour and depth writes put back");
        check(fabsf(depthB[bodyAt] - 0.28f) < 1e-3f, "with MSAA the forced copy put the body into the readable depth");
        check(depthDiff == 0, "readable depth bit for bit as without MSAA");
        check(stencilDiff == 0, "stencil as without MSAA");
        check(cleared == depthA.size(), "the mirrored clear wiped the readable depth");
        check(multi.depthTextureHandled, "the readable depth bound as a texture: unbound for each copy, bound again after it");
        check(multi.copies == 6, "6 of 7 draws copied (ground, lines, shapes, fence; the glow for its stencil; the opaque body without depth "
                                 "writes, with them on; not the glass)");
        check(multi.stateKept, "render target, depth, viewport, scissor rect, colour and depth writes kept after each copy");
        printf("  %zu colours without MSAA; %zu resolved pixels between them (soft edges); mean red %.4f without, %.4f with\n", palette.size(),
               soft, sumA / redA.size(), sumB / redB.size());
        check(soft > 2000, "the resolved image has soft edges");
        check(fabs(sumA - sumB) / sumA < 0.05, "about the same coverage (mean within 5%)");
        single.release();
        multi.release();
    }
    msaa::releaseDevice();
    check(msaa::targets().scene == nullptr && msaa::megabytes() == 0.0, "releaseDevice lets every target go");

    if (doBench) {
        printf("bench at 2560x1440, 300 draws of 1920 triangles, the screen covered 4.7 times (depth writes):\n");
        const Bench none = bench(device, D3DMULTISAMPLE_NONE, 300);
        printf("  without MSAA: GPU %.2f ms, CPU %.2f ms\n", none.gpuMs, none.cpuMs);
        for (D3DMULTISAMPLE_TYPE n : {samples, eight}) {
            if (n == D3DMULTISAMPLE_NONE) continue;
            const Bench plain = bench(device, n, 300, false);
            const Bench b = bench(device, n, 300);
            printf("  MSAA %dx with copies and resolve: GPU %.2f ms (+%.2f; without the copies %.2f), CPU %.2f ms (+%.3f ms, %.1f us a copy)\n",
                   static_cast<int>(n), b.gpuMs, b.gpuMs - none.gpuMs, plain.gpuMs, b.cpuMs, b.cpuMs - none.cpuMs,
                   (b.cpuMs - plain.cpuMs) * 1000.0 / 300.0);
            msaa::releaseDevice();
        }
    }

    gfx::release(texture);
    gfx::release(readPS);
    gfx::release(onePS);
    quad.destroy();
    device->Release();
    d.d3d->Release();
    printf(g_failures ? "msaatest: %d check(s) failed\n" : "msaatest: all checks passed\n", g_failures);
    return g_failures ? 1 : 0;
}
