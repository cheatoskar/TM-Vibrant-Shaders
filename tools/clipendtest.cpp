// Tests which end the video export gets for an endless clip (src/clipend.h): the last block of the player's own
// tracks, never the replay editor's time track or an endless block, and nothing for a clip with an end of its own.
// Exit code 0 = all passed.
#include "clipend.h"
#include <cfloat>
#include <cstdio>
#include <initializer_list>
#include <limits>

using namespace tmshaders::clipend;

static int g_failed = 0;
#define CHECK(...) \
    do { \
        if (!(__VA_ARGS__)) { \
            printf("FAIL line %d: %s\n", __LINE__, #__VA_ARGS__); \
            g_failed++; \
        } \
    } while (0)

static Pick pick(std::initializer_list<Block> blocks) {
    Pick p;
    for (const Block& b : blocks) p.add(b);
    return p;
}

int main() {
    const Block helper{-1000.0f, 1000.0f, true};    // the editor's time track
    const Block autoCamera{-1.0f, FLT_MAX, false};  // the camera the game adds to a clip without one
    const float inf = std::numeric_limits<float>::infinity(), nan = std::numeric_limits<float>::quiet_NaN();

    // The bug: a camera and a shake, "Keep playing" on, so the clip's end came out as 0 ms.
    CHECK(stopFor(0, 0, pick({{0.0f, 10.0f}, {0.0f, 3.0f}})) == 10000);
    CHECK(stopFor(0, 0, pick({{0.0f, 3.0f}, {0.0f, 10.0f}})) == 10000);
    // The shake itself without an end: the camera's end.
    CHECK(stopFor(0, 0, pick({{0.0f, 12.345f}, {0.0f, FLT_MAX}})) == 12345);
    // A shake alone (the game adds the endless camera).
    CHECK(stopFor(0, 0, pick({{0.0f, 3.0f}, autoCamera, helper})) == 3000);

    // Only endless blocks: nothing to go by, left as it is.
    {
        const Pick p = pick({{0.0f, FLT_MAX}, {0.0f, inf}, {0.0f, nan}, {0.0f, kEndless}});
        CHECK(p.blocks == 4 && p.endless == 4 && p.helpers == 0);
        CHECK(stopFor(0, 0, p) == 0);
    }
    // The editor's own track: never the end, 1000 s of nothing.
    {
        const Pick p = pick({helper});
        CHECK(p.helpers == 1 && p.endless == 0);
        CHECK(stopFor(0, 0, p) == 0);
        CHECK(stopFor(0, 0, pick({helper, {0.0f, 5.0f}})) == 5000);
    }
    // The player's own time block (slow motion) counts, and so does a long block that is no time block.
    CHECK(stopFor(0, 0, pick({{2.0f, 8.0f, true}, {0.0f, 5.0f}})) == 8000);
    CHECK(stopFor(0, 0, pick({{-1000.0f, 1000.0f, false}})) == 1000000);
    // An empty clip, and blocks that end at or before 0.
    CHECK(stopFor(0, 0, pick({})) == 0);
    CHECK(stopFor(0, 0, pick({{0.0f, 0.0f}, {-3.0f, -1.0f}, {-FLT_MAX, -inf}})) == 0);

    // An end of its own stays, shorter or longer than the blocks.
    CHECK(stopFor(0, 5000, pick({{0.0f, 10.0f}})) == 5000);
    CHECK(stopFor(0, 214000, pick({{0.0f, 10.0f}, helper})) == 214000);
    CHECK(stopFor(0, 1000000, pick({{0.0f, 10.0f}, helper})) == 1000000); // the editor's 1000 s: runs, as in the game
    CHECK(stopFor(0, 1, pick({{0.0f, 10.0f}})) == 1);

    // A clip that starts later: only an end after the start.
    CHECK(stopFor(4000, 0, pick({{0.0f, 10.0f}})) == 10000);
    CHECK(stopFor(4000, 4000, pick({{0.0f, 10.0f}})) == 10000);
    CHECK(stopFor(4000, 0, pick({{0.0f, 4.0f}})) == 0);
    CHECK(stopFor(4000, 4001, pick({{0.0f, 10.0f}})) == 4001);

    printf(g_failed ? "%d checks failed\n" : "clip end: all checks passed\n", g_failed);
    return g_failed ? 1 : 0;
}
