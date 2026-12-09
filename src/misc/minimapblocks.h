#pragma once
// The minimap's rules that need no game (src/misc/mapview.cpp, engine.cpp's 2006-engine readers): what a block
// is for the picture, a block's name from its info's file, and when the minimap may show on the older games.
// Header only, for tools/minimaptest.cpp.
#include <cstdint>
#include <cwchar>
#include <string>

namespace tmshaders {
namespace misc {
namespace minimap {

enum Kind : uint8_t { kEmpty = 0, kOther = 1, kGround = 2, kTrack = 3 };

// Water from above: a blue-green sea (the Real look's water material without a colour map, the sea around
// Sunrise's blocks).
constexpr float kWaterColour[3] = {0.12f, 0.34f, 0.40f};

// Sunrise's environments by the sea (Island, Bay, Coast), from a block's name: the sea lies around and
// under their blocks (my Bay test 2026-12-09: the water showed grey, the window behind the map).
// Original's (Alpine, Rally, Speed) and Stadium have no sea.
inline bool seaEnvironment(const std::string& name) {
    return name.rfind("Island", 0) == 0 || name.rfind("Bay", 0) == 0 || name.rfind("Coast", 0) == 0;
}

// TrackMania Nations/United Forever and Nations ESWC (Stadium's block names): road, circuit, platform and
// the like are track, grass, dirt and water ground, everything else (stands, lights, decoration) other.
// A name that says checkpoint, start, finish or turbo is a road or platform like the rest: none of these
// words is looked for, so such a block is what the rest of its name says.
inline Kind kindOf(const std::string& name) {
    static const char* const kTrackWords[] = {"Road", "Circuit", "Platform", "Loop", "Tube", "Ramp", "Bump"};
    static const char* const kGroundWords[] = {"Grass", "Dirt", "Water", "Pool", "Terrain", "Hill"};
    for (const char* w : kTrackWords) {
        if (name.find(w) != std::string::npos) return kTrack;
    }
    for (const char* w : kGroundWords) {
        if (name.find(w) != std::string::npos) return kGround;
    }
    return kOther;
}

// TrackMania Sunrise (Island, Bay, Coast) and Original (Alpine, Rally, Speed): two kinds only, the ground
// (grass, dirt, water, snow, ice, sand, rock and the like: the terrain and what lies on it) and everything
// else as track. Their road families have many names (Rally's "RallyGT3", "RallyFlat", Speed's
// "SpeedClassic...") and a checkpoint of a family doesn't always carry the family's word ("RallyCheckPoint"
// beside "RallyGT1"): with a third kind such a block could stand out from the road around it. Here no
// waypoint word (checkpoint, start, finish, turbo, speed-up) is a ground word, so a checkpoint, start or
// finish is drawn as the rest of its name says, like its road (tools/minimaptest.cpp checks every one of
// their waypoint blocks).
inline Kind legacyKindOf(const std::string& name) {
    static const char* const kGroundWords[] = {"Grass", "Dirt", "Water", "Pool", "Terrain", "Hill", "Snow", "Ice",
                                               "Tundra", "Lake", "Desert", "Rock", "Canyon", "Beach", "Sand", "Forest"};
    for (const char* w : kGroundWords) {
        if (name.find(w) != std::string::npos) return kGround;
    }
    return kTrack;
}

// A block's name from its info's file name: "StadiumRoadMain.TMEDRoad.Gbx" -> "StadiumRoadMain" (ASCII; the
// 2006 engine's block infos have no name the minimap can read otherwise, their CMwId table differs from
// Forever's). "" for nothing usable.
inline std::string blockName(const wchar_t* fileName) {
    std::string out;
    if (!fileName) return out;
    for (const wchar_t* p = fileName; *p && *p != L'.'; p++) {
        if (*p == L'\\' || *p == L'/') {
            out.clear(); // a path: only its last part
            continue;
        }
        out += *p < 128 ? static_cast<char>(*p) : '?';
    }
    return out;
}

// The older games: the minimap shows on screen only while a replay shows (the replay editor, or a replay
// watched: Nations ESWC's clip viewer; Sunrise and Original: a ghost of the open replay replays) and no race's car
// is driven. TMX allows no minimap in the race: driving wins over everything, online and offline.
inline bool legacyShown(bool replayEditor, bool replayWatched, bool carDriven) {
    return !carDriven && (replayEditor || replayWatched);
}

// The 2006 engine's IsA code (a class's vtable slot 3) names `id` (engine.cpp legacyIsKind): mov eax, [esp+4];
// then per class up the chain cmp eax, id; jne +8; mov eax, 1; ret 4 (15 bytes each). Read, never run.
inline bool legacyIsaHas(const unsigned char* p, uint32_t id) {
    if (p[0] != 0x8b || p[1] != 0x44 || p[2] != 0x24 || p[3] != 0x04) return false;
    p += 4;
    for (int i = 0; i < 16 && p[0] == 0x3d; i++, p += 15) {
        const uint32_t v = static_cast<uint32_t>(p[1]) | static_cast<uint32_t>(p[2]) << 8 | static_cast<uint32_t>(p[3]) << 16 | static_cast<uint32_t>(p[4]) << 24;
        if (v == id) return true;
        if (p[5] != 0x75 || p[6] != 0x08 || p[7] != 0xb8 || p[12] != 0xc2) return false;
    }
    return false;
}

// A replay that plays under a race (Sunrise: a replay with inputs from My Replays, my test 2026-12-09: a race
// appears, no clip viewer; a ghost of the open replay replays). Watched only when that race's car is the replay
// ghost's own car or there is none, and no player's run is going without it; never online. A race of mine against a
// ghost has my car, another one: driven, no minimap (TMX). raceCar: the race's local car (0 none), replayCar: the
// replaying ghost's ReplayMobil (0: no ghost of the open replay replays).
inline bool legacyReplayUnderRace(uintptr_t replayCar, bool online, uintptr_t raceCar, bool runRunning) {
    if (!replayCar || online) return false;
    if (raceCar) return raceCar == replayCar;
    return !runRunning;
}

} // namespace minimap
} // namespace misc
} // namespace tmshaders
