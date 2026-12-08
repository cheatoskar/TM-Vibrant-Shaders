#pragma once
// GrassReach: how far Stadium's detail grass (the blades around the camera, "VDep Fence" with
// StadiumGrassFence) is drawn. The blades are one level of a CPlugTreeVisualMip: drawn while the
// mip's distance is below that level's far distance (LevelsFarZ), and the fence shader collapses every
// blade beyond the same far distance (the TreeMip_MinMaxZ constant, read from LevelsFarZ without the
// block detail scale). So the reach is the mip's own far distances: the mod multiplies them, the game's
// SetDistributionFromFarZs rebuilds the level lookup from them. The mips live as long as their blocks
// (several maps), so each one keeps the game's values and what the mod wrote: a mip whose values are
// not the ones written is new (or the memory was reused) and its values are the game's.
// Header only, for tools/grassreachtest.cpp. engine.cpp does the reads and writes.
#include <algorithm>
#include <cmath>

namespace tmshaders {
namespace grassreach {

// Game, 1.5x, 2x, 3x.
inline constexpr int kLevels = 4;
inline constexpr float kReach[kLevels] = {1.0f, 1.5f, 2.0f, 3.0f};
inline constexpr const char* kName[kLevels] = {"Game", "1.5x", "2x", "3x"};

inline float reach(int level) {
    return kReach[std::clamp(level, 0, kLevels - 1)];
}

// Far distances at or above this are "everything beyond" (the last level's), never scaled.
inline constexpr float kOpenEnd = 10000.0f;
// A mip with more levels than this is no grass mip the mod knows (the grass's have two).
inline constexpr int kMaxLevels = 8;

struct Mip {
    int count = 0;
    float game[kMaxLevels] = {};    // the game's far distances
    float written[kMaxLevels] = {}; // what the mod wrote last (== game while at reach 1)
    float reach = 1.0f;             // the reach written
};

// Whether `current` (the mip's far distances now) is what the mod wrote into `mip`.
inline bool isOurs(const Mip& mip, const float* current, int count) {
    if (count != mip.count) return false;
    for (int i = 0; i < count; i++) {
        if (current[i] != mip.written[i]) return false;
    }
    return true;
}

enum class Plan { None, Write, Refuse };

// One look at a grass mip: `known` false the first time (then `mip` is filled from `current`).
// Write: `out` holds the far distances for `want` (and `mip` is updated to them). None: already there.
// Refuse: not scalable (no levels, too many, a level's far distance not finite, negative or below the one
// before): nothing written, the mip stays as the game made it.
// The last level's far distance only counts where that level is drawn (the level lookup uses all the others):
// scaled when it is a real distance after the one before, else (the open end, or a value the game left
// unset in an empty last level) kept as it is.
inline Plan plan(Mip& mip, bool known, const float* current, int count, float want, float* out) {
    if (count < 1 || count > kMaxLevels) return Plan::Refuse;
    for (int i = 0; i + 1 < count; i++) {
        if (!std::isfinite(current[i]) || current[i] < 0.0f || (i > 0 && current[i] < current[i - 1])) return Plan::Refuse;
    }
    if (!known || !isOurs(mip, current, count)) {
        // New, or the game wrote its own values since: those are the game's.
        mip.count = count;
        for (int i = 0; i < count; i++) mip.game[i] = mip.written[i] = current[i];
        mip.reach = 1.0f;
    }
    if (want == mip.reach) return Plan::None;
    for (int i = 0; i + 1 < count; i++) out[i] = mip.game[i] * want;
    const float last = mip.game[count - 1];
    const bool scaleLast = std::isfinite(last) && last >= 0.0f && last < kOpenEnd && (count == 1 || last >= mip.game[count - 2]);
    out[count - 1] = scaleLast ? last * want : last;
    for (int i = 0; i < count; i++) mip.written[i] = out[i];
    mip.reach = want;
    return Plan::Write;
}

// The packed far cells: a cell is drawn coarse (none of its trees asked) once its distance reaches its
// threshold, the largest of its trees' last-but-one far distances when it was packed. For a cell with a
// grass mip that threshold is raised by the reach for the check, as the road cells' by theirs.
inline float cellThreshold(float threshold, bool road, float roadDistance, bool grass, float grassReach) {
    float scale = 1.0f;
    if (road) scale = std::max(scale, roadDistance);
    if (grass) scale = std::max(scale, grassReach);
    return threshold * scale;
}

} // namespace grassreach
} // namespace tmshaders
