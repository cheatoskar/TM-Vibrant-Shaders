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

} // namespace minimap
} // namespace misc
} // namespace tmshaders
