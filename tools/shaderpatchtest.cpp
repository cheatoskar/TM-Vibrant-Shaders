// Shader patch test (src/shaderpatch.h), on the real graphics card, without the game.
//
// The Road highlight fix (LegacyHdrClamp) runs a copy of the older games' own block shaders whose colour output is
// cut at white. Its first version set _sat on the instruction that writes oC0, and the game's ps_2_x shaders came
// back from CreatePixelShader with D3DERR_INVALIDCALL (my log 2026-12-08 21:39). Checks here:
//   - Nations ESWC's road shader (TDiff_Spec_Nrm TOcc CSpecSoft PC3, ps_2_x, its disassembly from my dump
//     road_shader.txt, assembled with D3DX9 if d3dx9_43.dll is there), and shaders compiled here for ps_2_0,
//     ps_2_b and ps_3_0 (partial precision, oC0 written in two parts): the original and the patched copy are both
//     accepted by CreatePixelShader; the old patch (_sat on the oC0 write) is reported, not required;
//   - drawn into a float target, the patched copy gives the original's colour cut at 1 (2.0 -> 1, 0.5 stays,
//     alpha 2 -> 1).
//
//   tmvs_shaderpatchtest       exit code 0: all checks passed; 77: no Direct3D 9 device here (skipped)
#include "shaderpatch.h"
#include <windows.h>
#include <d3d9.h>
#include <d3dcompiler.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace tmshaders;

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok) g_failures++;
}

struct Device {
    IDirect3D9* d3d = nullptr;
    IDirect3DDevice9* device = nullptr;
    HWND window = nullptr;
};

bool createDevice(Device& d) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"TMVSShaderPatchTest";
    RegisterClassW(&wc);
    d.window = CreateWindowW(wc.lpszClassName, L"shaderpatchtest", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, nullptr, nullptr, wc.hInstance, nullptr);
    d.d3d = Direct3DCreate9(D3D_SDK_VERSION);
    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = d.window;
    pp.BackBufferWidth = 64;
    pp.BackBufferHeight = 64;
    pp.BackBufferFormat = D3DFMT_UNKNOWN;
    // As the game: mixed vertex processing (its CreateDevice flags 0x80).
    return d.d3d && SUCCEEDED(d.d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, d.window,
                                                  D3DCREATE_MIXED_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, &d.device));
}

// Nations ESWC's road pixel shader as the game has it (road_shader.txt, my dump 2026-11-30).
const char kRoadShader[] = R"(ps_2_x
def c4, 1, 2, -0.996078432, -1
def c5, 0.300000012, 4, 0.577350259, 0
dcl v0
dcl v1.xyz
dcl t0
dcl t1.xyz
dcl t2.xyz
dcl t3.xyz
dcl t4.xyz
dcl t5.xy
dcl t6
dcl_2d s0
dcl_2d s1
dcl_2d s2
dcl_2d s3
dcl_cube s4
dcl_cube s5
dcl_2d s6
dcl_2d s7
dcl_2d s8
texld_pp r1, t0, s1
texld_pp r0, t0, s2
mad_pp r0.xyz, c4.y, r0.wyzw, c4.z
dp3_pp r2.x, r0, t1
dp3_pp r2.y, r0, t2
dp3_pp r2.z, r0, t3
nrm_pp r0.xyz, r2
nrm_pp r3.xyz, t4
dp3_pp r0.w, r3, r0
add_pp r0.w, r0.w, r0.w
mad_pp r2.xyz, r0, -r0.w, r3
dp3_pp r4.x, -r3, r0
texld_pp r3, r2, s5
texld_pp r0, r0, s4
mad_pp r5.xyz, c4.y, v1, c4.w
dp3_pp r2.w, r2, r5
add_pp r2.w, r2.w, c5.x
mul_sat_pp r5.w, r2.w, c5.y
mov_pp r4.y, r1.w
texldp_pp r2, t6, s8
texld_pp r4, r4, s6
mul_pp r4.xyz, r5.w, r4
mul_pp r4.xyz, r3, r4
mul_pp r5.w, r3.w, v0.w
mov r2.w, c4.x
add_pp r3.xyz, r2.w, -c3
mul_pp r5.xyz, r1, r4
mad_sat_pp r3.xyz, r3, r2.x, c3
dp3_pp r2.w, r5, c5.z
mul_pp r3.xyz, r0.w, r3
mad_pp r4.w, r2.w, -c1.x, c1.w
mul r3.xyz, r3, c0
mad_pp r4.xyz, r3, v0.w, r0
mov r3.xy, t0.wzzw
texld_pp r0, t0, s0
texld_pp r3, r3, s3
mul_sat_pp r3.xyz, r4, r3.x
mul_pp r4.z, r2.x, r5.w
mul_pp r3.xyz, r0, r3
texld_pp r2, t5, s7
mul_pp r0.xyz, r3, r2
add_pp r0.xyz, r0, r0
mul_pp r1.w, r1.w, r4.z
mad_pp r0.xyz, r0, r4.w, r5
mul r2.xyz, r1.w, c0
mad_pp r1.w, r1.w, -c2.x, c2.w
mul_pp r1.xyz, r1, r2
mad_pp r0.xyz, r0, r1.w, r1
mov_pp oC0, r0
)";

// D3DX9's assembler, loaded by hand (not linked: only for this test, and the DLL may be missing).
struct XBuffer : IUnknown {
    virtual void* STDMETHODCALLTYPE GetBufferPointer() = 0;
    virtual DWORD STDMETHODCALLTYPE GetBufferSize() = 0;
};
using AssembleFn = HRESULT(WINAPI*)(const char*, UINT, const void*, void*, DWORD, XBuffer**, XBuffer**);

bool assemble(const char* text, std::vector<DWORD>& code) {
    static HMODULE s_dll = LoadLibraryW(L"d3dx9_43.dll");
    if (!s_dll) return false;
    const auto fn = reinterpret_cast<AssembleFn>(GetProcAddress(s_dll, "D3DXAssembleShader"));
    if (!fn) return false;
    XBuffer* out = nullptr;
    XBuffer* errors = nullptr;
    const HRESULT hr = fn(text, static_cast<UINT>(strlen(text)), nullptr, nullptr, 0, &out, &errors);
    if (errors) {
        printf("    assembler: %s\n", static_cast<const char*>(errors->GetBufferPointer()));
        errors->Release();
    }
    if (FAILED(hr) || !out) return false;
    code.assign(static_cast<const DWORD*>(out->GetBufferPointer()),
                static_cast<const DWORD*>(out->GetBufferPointer()) + out->GetBufferSize() / 4);
    out->Release();
    return true;
}

bool compile(const char* source, const char* profile, std::vector<DWORD>& code) {
    ID3DBlob* blob = nullptr;
    ID3DBlob* errors = nullptr;
    const HRESULT hr = D3DCompile(source, strlen(source), nullptr, nullptr, nullptr, "main", profile, D3DCOMPILE_PARTIAL_PRECISION, 0, &blob, &errors);
    if (errors) {
        printf("    compiler: %s\n", static_cast<const char*>(errors->GetBufferPointer()));
        errors->Release();
    }
    if (FAILED(hr) || !blob) return false;
    code.assign(static_cast<const DWORD*>(blob->GetBufferPointer()), static_cast<const DWORD*>(blob->GetBufferPointer()) + blob->GetBufferSize() / 4);
    blob->Release();
    return true;
}

// The first version's patch: _sat on the instructions that write oC0.
void oldPatch(std::vector<DWORD>& code) {
    for (size_t i = 1; i < code.size();) {
        const DWORD token = code[i];
        if (token == 0x0000FFFFu) break;
        const DWORD opcode = token & 0xFFFF;
        if (opcode == 0xFFFE) {
            i += 1 + ((token >> 16) & 0x7FFF);
            continue;
        }
        const DWORD length = (token >> 24) & 0x0F;
        if (length >= 1 && opcode != 31 && opcode != 81 && opcode != 47 && opcode != 48) {
            DWORD& dst = code[i + 1];
            if ((((dst >> 28) & 0x7) | ((dst >> 8) & 0x18)) == 8) dst |= 1u << 20;
        }
        i += 1 + length;
    }
}

IDirect3DPixelShader9* create(IDirect3DDevice9* device, const std::vector<DWORD>& code, HRESULT& hr) {
    IDirect3DPixelShader9* shader = nullptr;
    hr = device->CreatePixelShader(code.data(), &shader);
    return SUCCEEDED(hr) ? shader : nullptr;
}

void testCreate(IDirect3DDevice9* device, const char* name, const std::vector<DWORD>& original) {
    char what[256];
    HRESULT hr = S_OK;
    IDirect3DPixelShader9* a = create(device, original, hr);
    sprintf_s(what, "%s: the original is accepted (0x%08lx)", name, static_cast<unsigned long>(hr));
    check(a != nullptr, what);
    if (a) a->Release();
    std::vector<DWORD> old = original;
    oldPatch(old);
    IDirect3DPixelShader9* b = create(device, old, hr);
    printf("  info %s: the old patch (_sat on the oC0 write) is %s (0x%08lx)\n", name, b ? "accepted" : "refused", static_cast<unsigned long>(hr));
    if (b) b->Release();
    std::vector<DWORD> patched = original;
    const bool ok = shaderpatch::saturateColourOutput(patched);
    sprintf_s(what, "%s: patched (%zu -> %zu tokens)", name, original.size(), patched.size());
    check(ok, what);
    IDirect3DPixelShader9* c = ok ? create(device, patched, hr) : nullptr;
    sprintf_s(what, "%s: the patched copy is accepted (0x%08lx)", name, static_cast<unsigned long>(hr));
    check(c != nullptr, what);
    if (c) c->Release();
}

float halfToFloat(unsigned short h) {
    const unsigned sign = (h >> 15) & 1, exponent = (h >> 10) & 0x1F, mantissa = h & 0x3FF;
    float v = exponent == 0 ? std::ldexp(static_cast<float>(mantissa), -24) : std::ldexp(static_cast<float>(mantissa | 0x400), static_cast<int>(exponent) - 25);
    return sign ? -v : v;
}

// Draws a full-target quad with the shader into a 4x4 float target and reads the centre pixel back.
bool drawColour(IDirect3DDevice9* device, IDirect3DPixelShader9* shader, float out[4]) {
    IDirect3DTexture9* target = nullptr;
    IDirect3DSurface9* surface = nullptr;
    IDirect3DSurface9* sysmem = nullptr;
    bool ok = SUCCEEDED(device->CreateTexture(4, 4, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A16B16G16R16F, D3DPOOL_DEFAULT, &target, nullptr)) &&
              SUCCEEDED(target->GetSurfaceLevel(0, &surface)) &&
              SUCCEEDED(device->CreateOffscreenPlainSurface(4, 4, D3DFMT_A16B16G16R16F, D3DPOOL_SYSTEMMEM, &sysmem, nullptr));
    if (ok) {
        device->SetRenderTarget(0, surface);
        device->SetDepthStencilSurface(nullptr);
        device->SetRenderState(D3DRS_ZENABLE, FALSE);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        device->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.0f, 0);
        device->BeginScene();
        struct V {
            float x, y, z, rhw;
        } quad[4] = {{-0.5f, -0.5f, 0, 1}, {3.5f, -0.5f, 0, 1}, {-0.5f, 3.5f, 0, 1}, {3.5f, 3.5f, 0, 1}};
        device->SetFVF(D3DFVF_XYZRHW);
        device->SetVertexShader(nullptr);
        device->SetPixelShader(shader);
        device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(V));
        device->EndScene();
        D3DLOCKED_RECT r{};
        ok = SUCCEEDED(device->GetRenderTargetData(surface, sysmem)) && SUCCEEDED(sysmem->LockRect(&r, nullptr, D3DLOCK_READONLY));
        if (ok) {
            const unsigned short* p = reinterpret_cast<const unsigned short*>(static_cast<const BYTE*>(r.pBits) + r.Pitch * 2) + 2 * 4;
            for (int c = 0; c < 4; c++) out[c] = halfToFloat(p[c]);
            sysmem->UnlockRect();
        }
    }
    if (sysmem) sysmem->Release();
    if (surface) surface->Release();
    if (target) target->Release();
    return ok;
}

void testValues(IDirect3DDevice9* device, const char* name, const std::vector<DWORD>& original, const float expect[4], const float clamped[4]) {
    std::vector<DWORD> patched = original;
    HRESULT hr = S_OK;
    IDirect3DPixelShader9* a = create(device, original, hr);
    IDirect3DPixelShader9* b = shaderpatch::saturateColourOutput(patched) ? create(device, patched, hr) : nullptr;
    float va[4] = {}, vb[4] = {};
    const bool drawn = a && b && drawColour(device, a, va) && drawColour(device, b, vb);
    char what[256];
    sprintf_s(what, "%s: drawn (original %.2f %.2f %.2f %.2f, patched %.2f %.2f %.2f %.2f)", name, va[0], va[1], va[2], va[3], vb[0], vb[1], vb[2], vb[3]);
    check(drawn, what);
    bool same = drawn;
    for (int c = 0; c < 4; c++) same = same && std::fabs(va[c] - expect[c]) < 0.01f && std::fabs(vb[c] - clamped[c]) < 0.01f;
    sprintf_s(what, "%s: the original keeps its values above 1, the patched copy stops at 1", name);
    check(same, what);
    if (a) a->Release();
    if (b) b->Release();
}

} // namespace

int main() {
    Device d;
    if (!createDevice(d)) {
        printf("SKIP: shaderpatchtest: no Direct3D 9 device (no graphics card here)\n");
        return 77; // CTest: skipped
    }
    IDirect3DDevice9* device = d.device;

    std::vector<DWORD> road;
    if (assemble(kRoadShader, road)) {
        testCreate(device, "ESWC road shader (ps_2_x)", road);
        check(!shaderpatch::containsText(road, "ReflectSoft"), "assembled without a constant table: no names in it");
    } else {
        printf("  info ESWC road shader: d3dx9_43.dll or its assembler not found, not tested\n");
    }

    // Partial precision, oC0 written in two parts (colour and alpha), temps in use.
    const char kSplit[] = "sampler2D s0 : register(s0); float4 c0 : register(c0);\n"
                          "half4 main(half2 uv : TEXCOORD0) : COLOR { half4 t = tex2D(s0, uv); half3 c = t.rgb * c0.rgb * 2 + c0.w;\n"
                          "  return half4(c, t.a * 2); }\n";
    // Constant colour: 2.0, 0.5, 3.0, alpha 2.0 (from a constant register, not folded away).
    const char kConst[] = "float4 c0 : register(c0);\nfloat4 main() : COLOR { return c0 * float4(2, 0.5, 3, 2); }\n";
    const char* profiles[] = {"ps_2_0", "ps_2_b", "ps_3_0"};
    for (const char* profile : profiles) {
        std::vector<DWORD> code;
        char name[64];
        sprintf_s(name, "split output (%s)", profile);
        if (compile(kSplit, profile, code)) testCreate(device, name, code);
        else check(false, name);
        sprintf_s(name, "constant colour (%s)", profile);
        if (compile(kConst, profile, code)) {
            testCreate(device, name, code);
            const float one[4] = {1, 1, 1, 1};
            device->SetPixelShaderConstantF(0, one, 1);
            const float expect[4] = {2, 0.5f, 3, 2}, clamped[4] = {1, 0.5f, 1, 1};
            testValues(device, name, code, expect, clamped);
        } else {
            check(false, name);
        }
    }

    device->Release();
    d.d3d->Release();
    DestroyWindow(d.window);
    printf(g_failures ? "shaderpatchtest: %d FAILED\n" : "shaderpatchtest: all passed\n", g_failures);
    return g_failures ? 1 : 0;
}
