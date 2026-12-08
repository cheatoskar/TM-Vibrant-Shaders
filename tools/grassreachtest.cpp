// Tests GrassReach (src/grassreach.h): a grass mip's far distances times the reach, the game's values back
// exactly at Game, a mip the game rewrote (or new memory at the same address) taken as the game's again,
// broken values left alone, and the packed cells' threshold. Exit code 0 = all passed.
#include "grassreach.h"
#include <cmath>
#include <cstdio>

using namespace tmshaders::grassreach;

static int g_failed = 0;
#define CHECK(...) \
    do { \
        if (!(__VA_ARGS__)) { \
            printf("FAIL line %d: %s\n", __LINE__, #__VA_ARGS__); \
            g_failed++; \
        } \
    } while (0)

int main() {
    CHECK(reach(0) == 1.0f && reach(1) == 1.5f && reach(2) == 2.0f && reach(3) == 3.0f);
    CHECK(reach(-1) == 1.0f && reach(9) == 3.0f);

    // A Forever grass mip: the blades, then nothing (far distance 1e5). 2x, then Game.
    {
        Mip mip;
        float farZ[2] = {36.0f, 100000.0f};
        float out[kMaxLevels] = {};
        CHECK(plan(mip, false, farZ, 2, 1.0f, out) == Plan::None); // Game: nothing written
        CHECK(plan(mip, true, farZ, 2, 2.0f, out) == Plan::Write);
        CHECK(out[0] == 72.0f && out[1] == 100000.0f);
        farZ[0] = out[0], farZ[1] = out[1];
        CHECK(plan(mip, true, farZ, 2, 2.0f, out) == Plan::None); // already there
        CHECK(plan(mip, true, farZ, 2, 3.0f, out) == Plan::Write && out[0] == 108.0f); // from the game's, not 72
        farZ[0] = out[0];
        CHECK(plan(mip, true, farZ, 2, 1.0f, out) == Plan::Write && out[0] == 36.0f && out[1] == 100000.0f);
        farZ[0] = out[0];
        CHECK(plan(mip, true, farZ, 2, 1.0f, out) == Plan::None);
    }

    // The game wrote its own values since (or the mip was freed and the memory is a new mip): those are the
    // game's, 1.5x of them.
    {
        Mip mip;
        float farZ[2] = {36.0f, 100000.0f};
        float out[kMaxLevels] = {};
        CHECK(plan(mip, false, farZ, 2, 2.0f, out) == Plan::Write && out[0] == 72.0f);
        farZ[0] = 40.0f; // not ours
        CHECK(!isOurs(mip, farZ, 2));
        CHECK(plan(mip, true, farZ, 2, 1.5f, out) == Plan::Write && out[0] == 60.0f);
        CHECK(mip.game[0] == 40.0f);
        // A different level count is a different mip.
        float three[3] = {20.0f, 60.0f, 100000.0f};
        CHECK(plan(mip, true, three, 3, 1.5f, out) == Plan::Write);
        CHECK(out[0] == 30.0f && out[1] == 90.0f && out[2] == 100000.0f);
    }

    // Nations ESWC: two levels, the second empty with a far distance the game never set (0): the lookup
    // only uses the first, the second is kept.
    {
        Mip mip;
        const float farZ[2] = {30.0f, 0.0f};
        float out[kMaxLevels] = {};
        CHECK(plan(mip, false, farZ, 2, 3.0f, out) == Plan::Write && out[0] == 90.0f && out[1] == 0.0f);
    }
    // A real last distance is scaled with the rest.
    {
        Mip mip;
        const float farZ[2] = {30.0f, 80.0f};
        float out[kMaxLevels] = {};
        CHECK(plan(mip, false, farZ, 2, 2.0f, out) == Plan::Write && out[0] == 60.0f && out[1] == 160.0f);
    }

    // Broken values: nothing written.
    {
        float out[kMaxLevels] = {};
        Mip a;
        const float nan[2] = {NAN, 100000.0f};
        CHECK(plan(a, false, nan, 2, 2.0f, out) == Plan::Refuse);
        Mip b;
        const float down[3] = {50.0f, 20.0f, 100000.0f};
        CHECK(plan(b, false, down, 3, 2.0f, out) == Plan::Refuse);
        Mip c;
        const float negative[2] = {-1.0f, 100000.0f};
        CHECK(plan(c, false, negative, 2, 2.0f, out) == Plan::Refuse);
        Mip d;
        float many[kMaxLevels + 1] = {};
        CHECK(plan(d, false, many, kMaxLevels + 1, 2.0f, out) == Plan::Refuse);
        CHECK(plan(d, false, many, 0, 2.0f, out) == Plan::Refuse);
    }

    // The packed cells: the larger of the two raises.
    CHECK(cellThreshold(40.0f, false, 2.0f, false, 3.0f) == 40.0f);
    CHECK(cellThreshold(40.0f, true, 2.0f, false, 3.0f) == 80.0f);
    CHECK(cellThreshold(40.0f, false, 2.0f, true, 3.0f) == 120.0f);
    CHECK(cellThreshold(40.0f, true, 2.0f, true, 1.5f) == 80.0f);
    CHECK(cellThreshold(40.0f, true, 1.0f, true, 1.0f) == 40.0f);

    if (g_failed) {
        printf("%d check(s) failed\n", g_failed);
        return 1;
    }
    printf("grass reach: all passed\n");
    return 0;
}
