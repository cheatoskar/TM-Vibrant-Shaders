// Tests BlockDetail on the older games' mesh distance scale (src/blockdetail.h): the levels come from a fixed
// base, a value the game writes in between (ESWC's TargetFps scales the current value every frame) is
// overwritten and never becomes the base, and Game puts the base back exactly. Exit code 0 = all passed.
#include "blockdetail.h"
#include <cstdio>

using namespace tmshaders::blockdetail;

static int g_failed = 0;
#define CHECK(...) \
    do { \
        if (!(__VA_ARGS__)) { \
            printf("FAIL line %d: %s\n", __LINE__, #__VA_ARGS__); \
            g_failed++; \
        } \
    } while (0)

int main() {
    // The base: ESWC's found value (its GeomLodScaleZ), Sunrise and Original 1.0 whatever was found.
    CHECK(legacyBase(true, 1.0f) == 1.0f);
    CHECK(legacyBase(true, 4.0f) == 4.0f);
    CHECK(legacyBase(true, 0.0f) == 1.0f);
    CHECK(legacyBase(true, 100.0f) == 1.0f);
    CHECK(legacyBase(false, 0.4f) == 1.0f);

    // Game while the mod never wrote: nothing written.
    {
        State state;
        float out = -1.0f;
        bool rewritten = true;
        CHECK(step(state, 0, 1.0f, 0.7f, out, rewritten) == Step::None);
        CHECK(out == -1.0f && !rewritten && state.level == 0);
    }

    // 2x with ESWC's TargetFps fighting it: the game multiplies the scale by 0.9 between two frames
    // (fmul at 0x0042eb72). The mod's value stays 0.5 x base; the old code took 0.45 as the game's and
    // went 0.225, 0.101, ... towards 0.
    {
        State state;
        const float base = legacyBase(true, 1.0f);
        float scale = base;
        float out = 0.0f;
        bool rewritten = false;
        CHECK(step(state, 2, base, scale, out, rewritten) == Step::Write && !rewritten);
        scale = out;
        CHECK(scale == 0.5f);
        for (int frame = 0; frame < 100; frame++) {
            scale *= 0.9f; // the game
            CHECK(step(state, 2, base, scale, out, rewritten) == Step::Write);
            CHECK(rewritten);
            scale = out;
        }
        CHECK(scale == 0.5f);
        // A frame without a rewrite says so.
        CHECK(step(state, 2, base, scale, out, rewritten) == Step::Write && !rewritten && out == 0.5f);
        // Game: the base back exactly, once.
        scale *= 0.9f;
        CHECK(step(state, 0, base, scale, out, rewritten) == Step::Restore && out == base);
        scale = out;
        CHECK(step(state, 0, base, scale, out, rewritten) == Step::None);
    }

    // Levels from the base, also switching between them, and Max.
    {
        State state;
        const float base = legacyBase(true, 2.0f);
        float out = 0.0f;
        bool rewritten = false;
        CHECK(step(state, 1, base, base, out, rewritten) == Step::Write && out == base / 1.5f);
        CHECK(step(state, 3, base, out, out, rewritten) == Step::Write && out == 0.5f && !rewritten);
        CHECK(step(state, 4, base, out, out, rewritten) == Step::Write && out == 0.0f);
        CHECK(step(state, 9, base, out, out, rewritten) == Step::Write && out == 0.0f); // clamped to Max
        CHECK(step(state, 0, base, out, out, rewritten) == Step::Restore && out == 2.0f);
    }

    // Sunrise / Original: the base is 1.0 even when the scale was found elsewhere; Game restores 1.0.
    {
        State state;
        const float base = legacyBase(false, 0.3f);
        float out = 0.0f;
        bool rewritten = false;
        CHECK(step(state, 2, base, 0.3f, out, rewritten) == Step::Write && out == 0.5f);
        CHECK(step(state, 0, base, out, out, rewritten) == Step::Restore && out == 1.0f);
    }

    printf(g_failed ? "blockdetailtest: %d check(s) failed\n" : "blockdetailtest: all passed\n", g_failed);
    return g_failed ? 1 : 0;
}
