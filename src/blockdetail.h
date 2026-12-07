#pragma once
// BlockDetail on a mesh distance scale the game may write too (the 2006 engine's CPlugTreeVisualMip::s_ScaleZ,
// engine.cpp legacyBlockDetail): each frame the level's value from a fixed base. A value the game wrote in
// between (ESWC's TargetFps scales the current value) is overwritten, never taken as the base: scaling the
// game's rewrite of our value again made it smaller every time. Header only, for tools/blockdetailtest.cpp.
#include <algorithm>
#include <cmath>

namespace tmshaders {
namespace blockdetail {

// Game, 1.5x, 2x, 4x, Max: the distance scale times these (smaller draws the smooth mesh further).
inline constexpr float kScale[5] = {1.0f, 1.0f / 1.5f, 0.5f, 0.25f, 0.0f};

// The fixed base: Nations ESWC copies its display config's GeomLodScaleZ into the scale (ApplySystemConfig),
// so the value found before the mod's first write; Sunrise and Original have no such setting (1.0).
inline float legacyBase(bool eswc, float found) {
    return eswc && std::isfinite(found) && found > 0.0f && found <= 16.0f ? found : 1.0f;
}

struct State {
    int level = 0;         // the level applied (0: the game's value untouched)
    float written = 0.0f;  // what the mod wrote last
};

enum class Step { None, Write, Restore };

// One frame: `level` the setting (0 Game .. 4 Max), `current` the scale now. Write and Restore: write `out`.
// `rewritten`: the game had changed the mod's value since the last frame (same level).
inline Step step(State& state, int level, float base, float current, float& out, bool& rewritten) {
    level = std::clamp(level, 0, 4);
    rewritten = false;
    if (level == 0) {
        if (state.level == 0) return Step::None; // never written: the game's own, untouched
        state.level = 0;
        out = base;
        return Step::Restore;
    }
    out = kScale[level] * base;
    rewritten = state.level == level && current != state.written;
    state.level = level;
    state.written = out;
    return Step::Write;
}

} // namespace blockdetail
} // namespace tmshaders
