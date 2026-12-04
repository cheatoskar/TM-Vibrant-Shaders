#include "watercalm11.h"
#include "log.h"
#include <algorithm>
#include <cstring>

namespace tmvs_mp {
namespace watercalm {
namespace {

ID3D11Resource* g_resource = nullptr; // the normal map while its minimum LOD is the mod's
float g_gameMinLod = 0.0f;            // what it was before
ID3D11Resource* g_logged = nullptr;   // identity only: the last normal map the log named
int g_lines = 0;

} // namespace

bool isSurfaceShader(const char* name) {
    return name && !strncmp(name, "Tech3/Sea", 9);
}

bool begin(ID3D11DeviceContext* ctx, uint8_t slot, float calm) {
    if (g_resource || calm <= 0.0f || slot >= D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT) return false;
    ID3D11ShaderResourceView* srv = nullptr;
    ctx->PSGetShaderResources(slot, 1, &srv);
    if (!srv) return false;
    ID3D11Resource* res = nullptr;
    srv->GetResource(&res);
    srv->Release();
    if (!res) return false;
    D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
    res->GetType(&dim);
    UINT mips = 0, w = 0, h = 0;
    if (dim == D3D11_RESOURCE_DIMENSION_TEXTURE2D) {
        D3D11_TEXTURE2D_DESC d;
        static_cast<ID3D11Texture2D*>(res)->GetDesc(&d);
        mips = d.MipLevels;
        w = d.Width;
        h = d.Height;
    }
    if (mips < 2) {
        if (res != g_logged && g_lines++ < 10)
            TMVS_LOG("water: calm: the water draw's normal map (t%u) has no smaller mip levels, left as it is", slot);
        g_logged = res;
        res->Release();
        return false;
    }
    const float lod = std::min(std::clamp(calm, 0.0f, 1.0f) * 4.0f, static_cast<float>(mips - 1));
    g_gameMinLod = ctx->GetResourceMinLOD(res);
    ctx->SetResourceMinLOD(res, std::max(lod, g_gameMinLod));
    if (res != g_logged && g_lines++ < 10)
        TMVS_LOG("water: calm: the water draw's normal map (t%u, %ux%u, %u mips) read from mip %.1f on", slot, w, h, mips, lod);
    g_logged = res;
    g_resource = res; // keeps the reference until end()
    return true;
}

void end(ID3D11DeviceContext* ctx) {
    if (!g_resource) return;
    ctx->SetResourceMinLOD(g_resource, g_gameMinLod);
    g_resource->Release();
    g_resource = nullptr;
}

} // namespace watercalm
} // namespace tmvs_mp
