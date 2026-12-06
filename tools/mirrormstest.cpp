// Sharp water mirror rules test (src/mirrorms.h), with the numbers of my log of 2026-12-05 (TMUF, "47 - Weooo",
// 2560x1369, the game's antialiasing on): the game's mirror camera draws into a 256x256 target with 4 samples and
// resolves it into SeaRenderReflection, which the mod made 1024x1024. Exit code 0 = all passed.
#include "mirrorms.h"
#include <cstdio>

using namespace tmshaders::mirrorms;

namespace {

int g_failed = 0;

#define CHECK(cond)                                                \
    do {                                                           \
        if (!(cond)) {                                             \
            std::printf("FAILED line %d: %s\n", __LINE__, #cond); \
            g_failed++;                                            \
        }                                                          \
    } while (0)

bool same(const D3DVIEWPORT9& v, DWORD x, DWORD y, DWORD w, DWORD h) {
    return v.X == x && v.Y == y && v.Width == w && v.Height == h;
}

} // namespace

int main() {
    // The game's resolve: multisampled, square, smaller than the bigger texture.
    CHECK(isGameMirrorResolve(256, 256, D3DMULTISAMPLE_4_SAMPLES, 1024));
    CHECK(isGameMirrorResolve(512, 512, D3DMULTISAMPLE_2_SAMPLES, 1024));
    // Not it: single-sampled (the game's own copies), the screen, already the bigger size.
    CHECK(!isGameMirrorResolve(256, 256, D3DMULTISAMPLE_NONE, 1024));
    CHECK(!isGameMirrorResolve(2560, 1369, D3DMULTISAMPLE_4_SAMPLES, 1024));
    CHECK(!isGameMirrorResolve(1024, 1024, D3DMULTISAMPLE_4_SAMPLES, 1024));
    CHECK(!isGameMirrorResolve(0, 0, D3DMULTISAMPLE_4_SAMPLES, 1024));

    // Its depth buffer: the game's 256x256 D24S8 with 4 samples; the screen's (single-sampled, 2560x1369) is not.
    CHECK(depthFitsMirrorResolve(256, 256, D3DMULTISAMPLE_4_SAMPLES, 256, 256, D3DMULTISAMPLE_4_SAMPLES));
    CHECK(!depthFitsMirrorResolve(256, 256, D3DMULTISAMPLE_4_SAMPLES, 2560, 1369, D3DMULTISAMPLE_NONE));
    CHECK(!depthFitsMirrorResolve(256, 256, D3DMULTISAMPLE_4_SAMPLES, 256, 256, D3DMULTISAMPLE_2_SAMPLES));

    // The viewport: the game's whole 256 target is our whole 1024 one (my trace: SetViewport 0,0 256x256).
    const D3DVIEWPORT9 whole = {0, 0, 256, 256, 0.0f, 1.0f};
    const D3DVIEWPORT9 scaled = scaleViewport(whole, 256, 1024);
    CHECK(same(scaled, 0, 0, 1024, 1024));
    CHECK(scaled.MinZ == 0.0f && scaled.MaxZ == 1.0f);
    CHECK(same(unscaleViewport(scaled, 256, 1024), 0, 0, 256, 256));
    // A part of it, edges to edges; never past the target, never empty.
    CHECK(same(scaleViewport({10, 20, 100, 50, 0.0f, 1.0f}, 256, 1024), 40, 80, 400, 200));
    CHECK(same(scaleViewport({200, 200, 100, 100, 0.0f, 1.0f}, 256, 1024), 800, 800, 224, 224));
    CHECK(same(scaleViewport({256, 0, 0, 0, 0.0f, 1.0f}, 256, 1024), 1024, 0, 1, 1));
    // 512 -> 1024 (the game's mirror without its antialiasing was 512, my log of 397/398).
    CHECK(same(scaleViewport({0, 0, 512, 512, 0.0f, 1.0f}, 512, 1024), 0, 0, 1024, 1024));

    // The mip chain: the game's own texture (made through the hooks) is not this rule's; one the mod put back
    // with an automatic chain reports 1 level and usage without the flag on some drivers: still automatic.
    {
        UINT levels = 1;
        DWORD usage = D3DUSAGE_RENDERTARGET;
        chainWithoutCreation(D3DUSAGE_RENDERTARGET, 256, D3DFMT_A8R8G8B8, 256, D3DFMT_A8R8G8B8, D3DUSAGE_RENDERTARGET | D3DUSAGE_AUTOGENMIPMAP,
                             &levels, &usage);
        CHECK(levels == 0 && (usage & D3DUSAGE_AUTOGENMIPMAP));
    }
    {
        UINT levels = 1;
        DWORD usage = D3DUSAGE_RENDERTARGET;
        chainWithoutCreation(D3DUSAGE_RENDERTARGET | D3DUSAGE_AUTOGENMIPMAP, 256, D3DFMT_A8R8G8B8, 0, D3DFMT_UNKNOWN, 0, &levels, &usage);
        CHECK(levels == 0 && (usage & D3DUSAGE_AUTOGENMIPMAP));
    }
    {
        // A plain render target before the hooks: as it reports itself.
        UINT levels = 1;
        DWORD usage = D3DUSAGE_RENDERTARGET;
        chainWithoutCreation(D3DUSAGE_RENDERTARGET, 256, D3DFMT_A8R8G8B8, 0, D3DFMT_UNKNOWN, 0, &levels, &usage);
        CHECK(levels == 1 && usage == D3DUSAGE_RENDERTARGET);
        // Another size or format than the one put back: not that one.
        chainWithoutCreation(D3DUSAGE_RENDERTARGET, 512, D3DFMT_A8R8G8B8, 256, D3DFMT_A8R8G8B8, D3DUSAGE_RENDERTARGET | D3DUSAGE_AUTOGENMIPMAP,
                             &levels, &usage);
        CHECK(levels == 1 && usage == D3DUSAGE_RENDERTARGET);
        chainWithoutCreation(D3DUSAGE_RENDERTARGET, 256, D3DFMT_X8R8G8B8, 256, D3DFMT_A8R8G8B8, D3DUSAGE_RENDERTARGET | D3DUSAGE_AUTOGENMIPMAP,
                             &levels, &usage);
        CHECK(levels == 1 && usage == D3DUSAGE_RENDERTARGET);
    }

    // Water calm's ripple share: 0.58 at 0.7 (the default), 0.435 with the sharp mirror; 1 at calm 0, clamped.
    {
        auto about = [](float a, float b) { return a > b - 1e-4f && a < b + 1e-4f; };
        CHECK(about(calmRippleShare(0.7f, false), 0.58f));
        CHECK(about(calmRippleShare(0.7f, true), 0.29f));
        CHECK(about(calmRippleShare(0.0f, false), 1.0f));
        CHECK(about(calmRippleShare(2.0f, false), 0.4f));
        CHECK(about(calmRippleShare(-1.0f, true), 0.5f));
    }
    {
        // The signed normal map: negative slopes stay negative (the GPU copy into A8R8G8B8 cut them to 0).
        unsigned bytes = 0;
        CHECK(signedNormalFormat(D3DFMT_Q8W8V8U8, &bytes) && bytes == 4);
        CHECK(signedNormalFormat(D3DFMT_V8U8, &bytes) && bytes == 2);
        CHECK(!signedNormalFormat(D3DFMT_A8R8G8B8, &bytes) && bytes == 0);
        CHECK(!signedNormalFormat(D3DFMT_DXT5, nullptr));
        const signed char mean[4] = {0, 0, 127, 0};
        const signed char src[8] = {-100, 100, 127, 0, -128, 127, 90, 10};
        signed char dst[8] = {};
        calmSignedTexels(src, dst, 8, 4, mean, 0.5f);
        CHECK(dst[0] == -50 && dst[1] == 50); // both ways, half
        CHECK(dst[2] == 127 && dst[3] == 0);  // at the mean: unchanged
        CHECK(dst[4] == -64 && dst[5] == 64); // -128 * 0.5, 127 * 0.5 rounded away from 0
        CHECK(dst[6] == 109 && dst[7] == 5);  // towards 127 from 90: 108.5 -> 109
        calmSignedTexels(src, dst, 8, 4, mean, 1.0f);
        for (int i = 0; i < 8; i++) CHECK(dst[i] == src[i]);
        calmSignedTexels(src, dst, 8, 4, mean, 0.0f);
        for (int i = 0; i < 8; i++) CHECK(dst[i] == mean[i % 4]);
    }

    // The record of the bigger texture (checkOurs): forgotten when the slot holds another texture (the game
    // made its own anew: the "4 times on this map" return and the map change left it set before), taken
    // back after a map change only when the slot still holds it at its side.
    {
        int a = 0, b = 0;
        const void* big = &a;
        const void* game = &b;
        CHECK(checkOurs(big, nullptr, big, 1024, 1024) == OursCheck::Keep);
        CHECK(checkOurs(big, nullptr, game, 512, 1024) == OursCheck::Forget);
        CHECK(checkOurs(big, nullptr, game, 1024, 1024) == OursCheck::Forget);
        CHECK(checkOurs(nullptr, big, big, 1024, 1024) == OursCheck::Readopt);
        CHECK(checkOurs(nullptr, big, big, 512, 1024) == OursCheck::Keep); // a new 512 at the old address: not ours
        CHECK(checkOurs(nullptr, big, game, 512, 1024) == OursCheck::Keep);
        CHECK(checkOurs(nullptr, nullptr, game, 512, 1024) == OursCheck::Keep);
    }

    if (g_failed) {
        std::printf("%d check(s) failed\n", g_failed);
        return 1;
    }
    std::printf("mirrorms: all passed\n");
    return 0;
}
