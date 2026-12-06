#include "engine_tweaks.h"
#include "game.h"
#include "log.h"
#include "settings.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace tmvs_mp {
namespace tweaks {
namespace {

// ---- the main camera (as gamecamera.cpp finds it) ----
constexpr uint32_t kGameCameraId = 0x03023000;  // CGameCamera
constexpr uint32_t kSceneCameraId = 0x0A00A000; // CSceneCamera
constexpr uint32_t kHmsCameraId = 0x06001000;   // CHmsCamera
constexpr size_t kGameCameraScene = 0xF0;
constexpr size_t kSceneCameraHms = 0x48;

uintptr_t mainCamera() {
    const uintptr_t a = game::app();
    if (!a) return 0;
    const uintptr_t gameCamera = game::readPointer(a + game::kAppGameCamera);
    if (game::classOf(gameCamera) != kGameCameraId) return 0;
    const uintptr_t scene = game::readPointer(gameCamera + kGameCameraScene);
    if (game::classOf(scene) != kSceneCameraId) return 0;
    const uintptr_t hms = game::readPointer(scene + kSceneCameraHms);
    return game::classOf(hms) == kHmsCameraId ? hms : 0;
}

// ---- View distance ----
constexpr size_t kZClipEnable = 0x254; // CHmsCamera::ZClipEnable (bool, 4 bytes)
constexpr size_t kZClipValue = 0x258;  // CHmsCamera::ZClipValue (m)
// The frustum code: cmp dword [rbx+254h], 0; mov r15, [rsp+0C0h] ... and at +0x2D: movss xmm1, [rbx+258h];
// mulss xmm0, [0.99]; minss xmm1, xmm0; movss [rbx+258h], xmm1.
constexpr uintptr_t kZClipCheck = 0x1CF292;
constexpr unsigned char kZClipCheckBytes[] = {0x83, 0xBB, 0x54, 0x02, 0x00, 0x00, 0x00};
constexpr uintptr_t kZClipMin = 0x1CF2BF;
constexpr unsigned char kZClipMinBytes[] = {0xF3, 0x0F, 0x10, 0x8B, 0x58, 0x02, 0x00, 0x00, 0xF3, 0x0F, 0x59, 0x05, 0x8D, 0xF0,
                                            0x61, 0x01, 0xF3, 0x0F, 0x5D, 0xC8, 0xF3, 0x0F, 0x11, 0x8B, 0x58, 0x02, 0x00, 0x00};

struct ViewDistance {
    bool checked = false, usable = false;
    bool active = false;
    uintptr_t camera = 0;      // the camera the game's values were saved from
    uint32_t gameEnable = 0;   // the game's own ZClip while the mod's is in
    float gameValue = 0.0f;
    float limit = 0.0f;        // what the mod writes
    int reportIn = -1;         // frames until the far plane the engine took is logged
    int lines = 0;
};
ViewDistance g_view;

bool viewUsable() {
    if (g_view.checked) return g_view.usable;
    g_view.checked = true;
    if (!game::attached()) return false;
    g_view.usable = game::codeIs(kZClipCheck, kZClipCheckBytes, sizeof(kZClipCheckBytes)) &&
                    game::codeIs(kZClipMin, kZClipMinBytes, sizeof(kZClipMinBytes));
    TMVS_LOG("engine: %s", g_view.usable ? "the camera's ZClip found (View distance)"
                                         : "the camera's ZClip code differs in this build: View distance hidden");
    return g_view.usable;
}

void viewRestore() {
    if (!g_view.active) return;
    g_view.active = false;
    const uintptr_t camera = mainCamera();
    if (camera && camera == g_view.camera) {
        game::writeBytes(camera + kZClipEnable, &g_view.gameEnable, sizeof(g_view.gameEnable));
        game::writeBytes(camera + kZClipValue, &g_view.gameValue, sizeof(g_view.gameValue));
        TMVS_LOG("engine: view distance Full: the game's own ZClip back (%s, %.0f m)", g_view.gameEnable ? "on" : "off", g_view.gameValue);
    }
    g_view.camera = 0;
}

void viewTick(int step, bool off) {
    static const float kMetres[] = {0.0f, 1500.0f, 1000.0f, 700.0f, 500.0f};
    const float limit = off || step < 1 || step > 4 ? 0.0f : kMetres[step];
    if (limit <= 0.0f || !viewUsable()) {
        viewRestore();
        return;
    }
    const uintptr_t camera = mainCamera();
    if (!camera) {
        if (g_view.active) TMVS_LOG("engine: view distance: the main camera went");
        g_view.active = false; // nothing to put back: the camera is gone
        g_view.camera = 0;
        return;
    }
    if (!g_view.active || camera != g_view.camera) {
        uint32_t enable = 0;
        float value = 0.0f;
        if (!game::readBytes(camera + kZClipEnable, &enable, sizeof(enable)) || !game::readBytes(camera + kZClipValue, &value, sizeof(value)))
            return;
        g_view.gameEnable = enable;
        g_view.gameValue = value;
        g_view.camera = camera;
        g_view.active = true;
        g_view.limit = 0.0f;
    }
    if (limit != g_view.limit) {
        g_view.limit = limit;
        g_view.reportIn = 3;
        if (g_view.lines++ < 20)
            TMVS_LOG("engine: view distance %.0f m (the game's own ZClip %s, %.0f m)", limit, g_view.gameEnable ? "on" : "off", g_view.gameValue);
    } else if (g_view.reportIn > 0 && --g_view.reportIn == 0) {
        // What the engine made of it: min(ZClipValue, its own far x 0.99), kept in ZClipValue.
        float now = 0.0f;
        if (game::readBytes(camera + kZClipValue, &now, sizeof(now)) && g_view.lines++ < 20)
            TMVS_LOG("engine: view distance: the main camera's far plane now %.0f m%s", now,
                     now < limit - 1.0f ? " (its own far plane is shorter: nothing to cut)" : "");
    }
    const uint32_t on = 1;
    game::writeBytes(camera + kZClipEnable, &on, sizeof(on));
    game::writeBytes(camera + kZClipValue, &limit, sizeof(limit));
}

// ---- Block detail ----
constexpr uintptr_t kScaleSetter = 0x2F86F0;
// movss xmm1, [B]; mulss xmm1, xmm0; movss [A], xmm0; movss [C], xmm1; ret
constexpr unsigned char kScaleSetterBytes[] = {0xF3, 0x0F, 0x10, 0x0D, 0x5C, 0x93, 0x84, 0x01, 0xF3, 0x0F, 0x59, 0xC8, 0xF3, 0x0F, 0x11,
                                               0x05, 0x4C, 0x93, 0x84, 0x01, 0xF3, 0x0F, 0x11, 0x0D, 0x4C, 0x93, 0x84, 0x01, 0xC3};
constexpr uintptr_t kScaleZ = 0x1B41A50;     // the display config's GeomLodScaleZ as the game applied it
constexpr uintptr_t kScaleFactor = 0x1B41A54; // a second factor (1)
constexpr uintptr_t kScaleUsed = 0x1B41A58;   // their product: what the level choice multiplies the distance by

struct BlockDetail {
    bool checked = false, usable = false;
    int level = 0;          // applied (0: the game's value untouched)
    float game = 1.0f;      // the game's own value
    float written = 0.0f;
    unsigned rewrites = 0;
};
BlockDetail g_block;

bool blockUsable() {
    if (g_block.checked) return g_block.usable;
    g_block.checked = true;
    if (!game::attached()) return false;
    g_block.usable = game::codeIs(kScaleSetter, kScaleSetterBytes, sizeof(kScaleSetterBytes));
    float a = 0.0f, b = 0.0f, c = 0.0f;
    const uintptr_t base = game::base();
    if (g_block.usable)
        g_block.usable = game::readBytes(base + kScaleZ, &a, 4) && game::readBytes(base + kScaleFactor, &b, 4) &&
                         game::readBytes(base + kScaleUsed, &c, 4) && std::isfinite(a) && std::isfinite(b) && std::isfinite(c);
    if (g_block.usable)
        TMVS_LOG("engine: block mesh distance scale found: %.3f (the display config's GeomLodScaleZ) x %.3f = %.3f", a, b, c);
    else
        TMVS_LOG("engine: block mesh distance scale not found in this build: Block detail hidden");
    return g_block.usable;
}

void writeScale(float value) {
    const uintptr_t base = game::base();
    float factor = 1.0f;
    if (!game::readBytes(base + kScaleFactor, &factor, 4) || !std::isfinite(factor)) factor = 1.0f;
    const float used = value * factor;
    if (!game::writeBytes(base + kScaleZ, &value, 4) || !game::writeBytes(base + kScaleUsed, &used, 4)) {
        g_block.usable = false;
        TMVS_LOG("engine: block mesh distance scale not writable, Block detail off");
    }
}

void blockTick(int level) {
    if (!blockUsable()) return;
    level = std::clamp(level, 0, 4);
    float now = 1.0f;
    if (!game::readBytes(game::base() + kScaleZ, &now, 4) || !std::isfinite(now)) return;
    static const char* kName[] = {"Game", "1.5x", "2x", "4x", "Max"};
    if (level == 0) {
        if (g_block.level != 0) {
            TMVS_LOG("engine: block detail Game: mesh distance scale %.3f -> %.3f (the game's)", now, g_block.game);
            writeScale(g_block.game);
            g_block.level = 0;
        }
        return;
    }
    if (g_block.level == 0) {
        g_block.game = now > 0.0f && now <= 16.0f ? now : 1.0f;
    } else if (now != g_block.written) {
        // The game set it again (its display settings applied): that is its own value from now on.
        g_block.game = now > 0.0f && now <= 16.0f ? now : g_block.game;
        if (g_block.rewrites++ < 8) TMVS_LOG("engine: block detail: the game set the mesh distance scale to %.3f", now);
    }
    static const float kScale[] = {1.0f, 1.0f / 1.5f, 0.5f, 0.25f, 0.0f}; // distance x1.5, x2, x4, always smooth
    const float want = kScale[level] * g_block.game;
    if (level != g_block.level) TMVS_LOG("engine: block detail %s: mesh distance scale %.3f -> %.3f", kName[level], g_block.game, want);
    g_block.level = level;
    if (now != want || g_block.written != want) writeScale(want);
    g_block.written = want;
}

} // namespace

bool supports(const char* key) {
    if (!strcmp(key, "ViewDistance")) return viewUsable();
    if (!strcmp(key, "BlockDetail")) return blockUsable();
    return false;
}

void tick(const tmshaders::Settings& s, bool photoOrVideo) {
    if (!game::attached()) return;
    viewTick(s.viewDistance, photoOrVideo);
    blockTick(s.blockDetail);
}

} // namespace tweaks
} // namespace tmvs_mp
