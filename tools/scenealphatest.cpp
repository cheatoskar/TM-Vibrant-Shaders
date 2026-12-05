// The game's image alpha after our copy back (src/scenealpha.h): the TMUF map editor's black 3D view (my trace_0 of
// 2026-12-06). Exit code 0 = all passed.
#include "scenealpha.h"
#include <cstdio>

using namespace tmshaders::scenealpha;

namespace {

int g_failed = 0;

#define CHECK(cond)                                                \
    do {                                                           \
        if (!(cond)) {                                             \
            std::printf("FAILED line %d: %s\n", __LINE__, #cond); \
            g_failed++;                                            \
        }                                                          \
    } while (0)

} // namespace

int main() {
    // The copy back of the main camera keeps the scene's alpha; added light and other copies stay as they were.
    const ResolveMode camera = resolveMode(false, true);
    CHECK(camera.asIs == 0.0f && camera.sourceAlpha == 1.0f);
    const ResolveMode added = resolveMode(true, true);
    CHECK(added.asIs == 1.0f && added.sourceAlpha == 0.0f);
    const ResolveMode plain = resolveMode(false, false);
    CHECK(plain.sourceAlpha == 0.0f);

    // The editor's 3D view: the game's draws left alpha 0 (the trace: the panel shadow pass covers only where it is
    // above 0, and without TMVS the view shows). Before the fix the copy wrote 1: every pixel black.
    CHECK(!editorShadowCovers(resolvedAlpha(camera, 0.0f)));
    CHECK(editorShadowCovers(resolvedAlpha(plain, 0.0f))); // the old copy: the whole view under the shadow
    // The panels' own edges keep their shadow (alpha above 0 there).
    CHECK(editorShadowCovers(resolvedAlpha(camera, 0.3f)));
    // A float scene's alpha above 1 (skies blending over by their alpha) is cut as the 8-bit target cuts it.
    CHECK(editorShadowCovers(resolvedAlpha(camera, 7.0f)));
    // Rounding: below half a step of 8 bits counts as 0.
    CHECK(!editorShadowCovers(0.001f));
    CHECK(editorShadowCovers(1.0f / 255.0f));

    // The effects' passes into the game's target write colour only; into their own targets all four channels.
    int gameTarget = 0, ownTarget = 0;
    CHECK(colourWrites(&gameTarget, &gameTarget) == 0x7ul);
    CHECK(colourWrites(&ownTarget, &gameTarget) == 0xFul);
    CHECK(colourWrites(&ownTarget, nullptr) == 0xFul);
    CHECK(colourWrites(nullptr, nullptr) == 0xFul);

    if (g_failed) {
        std::printf("%d check(s) failed\n", g_failed);
        return 1;
    }
    std::printf("scenealpha: all passed\n");
    return 0;
}
