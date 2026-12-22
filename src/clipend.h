#pragma once
// The end of an endless clip for the game's video export. A track with "Keep playing" gives the replay editor's
// clip an infinite end (FLT_MAX, once Play was pressed or the clip opened again). The export turns the clip's end
// into milliseconds with an integer store that can't hold it: 0. So its first end check is already true and the
// video has one frame (a bug of the game, the same without the mod). The end picked here is where the last block
// of the player's own tracks ends. Header only, for tools/clipendtest.cpp. engine.cpp does the reads and the write.
#include <cmath>
#include <cstdint>

namespace tmshaders {
namespace clipend {

// From here on (a day, in seconds) a block has no end of its own.
inline constexpr float kEndless = 86400.0f;
// The replay editor's own time track runs from -1000 s to 1000 s. It only draws the time line.
inline constexpr float kHelperTime = 999.0f;

struct Block {
    float start = 0.0f, end = 0.0f; // s; start is only looked at for a time block
    bool time = false;              // a CGameCtnMediaBlockTime
};

// Whether the game's export would stop after its first step: its check is `now >= stop`, unsigned, and it
// starts at `start`.
inline bool endsAtOnce(uint32_t startMs, uint32_t stopMs) {
    return stopMs <= startMs;
}

// Adds up the blocks of the player's tracks.
struct Pick {
    float end = 0.0f;                         // the latest end so far (s), 0 = none
    int blocks = 0, endless = 0, helpers = 0; // seen, and left out of them

    void add(const Block& b) {
        blocks++;
        if (b.time && b.start <= -kHelperTime && b.end >= kHelperTime) helpers++;
        else if (!std::isfinite(b.end) || b.end >= kEndless) endless++;
        else if (b.end > end) end = b.end;
    }
};

// The export's end in ms, or `stopMs` unchanged: when the export has an end of its own, and when no block
// ends after the clip's start.
inline uint32_t stopFor(uint32_t startMs, uint32_t stopMs, const Pick& pick) {
    if (!endsAtOnce(startMs, stopMs) || !(pick.end > 0.0f)) return stopMs;
    const uint32_t end = static_cast<uint32_t>(std::lround(static_cast<double>(pick.end) * 1000.0));
    return end > startMs ? end : stopMs;
}

} // namespace clipend
} // namespace tmshaders
