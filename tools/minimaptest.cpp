// Tests the minimap's rules that need no game (src/misc/minimapblocks.h): what a block is for the picture on
// Forever / Nations ESWC and on Sunrise / Original, that no checkpoint, start, finish or booster block is told
// apart from its road, block names from their info's file, and that the older games never show the minimap
// while a car is driven. Exit code 0 = all passed.
#include "misc/minimapblocks.h"
#include <cstdio>
#include <string>

using namespace tmshaders::misc::minimap;

static int g_failed = 0;
#define CHECK(...) \
    do { \
        if (!(__VA_ARGS__)) { \
            printf("FAIL line %d: %s\n", __LINE__, #__VA_ARGS__); \
            g_failed++; \
        } \
    } while (0)

// The name without its waypoint words: what the block is apart from being a checkpoint, start, finish or booster.
static std::string withoutWaypoint(std::string name) {
    static const char* const kWords[] = {"StartFinishLine", "FinishLine", "StartLine", "CheckPoint", "Checkpoint", "Finish", "Start", "Turbo2",
                                         "Turbo", "SpeedUp"};
    for (const char* w : kWords) {
        for (size_t at; (at = name.find(w)) != std::string::npos;) name.erase(at, std::string(w).size());
    }
    return name;
}

int main() {
    // Forever and Nations ESWC (Stadium): as before 2.1.1.
    CHECK(kindOf("StadiumRoadMain") == kTrack);
    CHECK(kindOf("StadiumPlatformCheckpoint") == kTrack);
    CHECK(kindOf("StadiumRoadMainStartLine") == kTrack);
    CHECK(kindOf("StadiumRoadMainTurbo") == kTrack);
    CHECK(kindOf("StadiumRoadDirtHillSlope") == kTrack);
    CHECK(kindOf("StadiumGrass") == kGround);
    CHECK(kindOf("StadiumGrassCheckpoint") == kGround);
    CHECK(kindOf("StadiumDirtHill") == kGround);
    CHECK(kindOf("StadiumInflatableCactus") == kOther);
    CHECK(kindOf("StadiumControlLight") == kOther);

    // Every checkpoint, start, finish and booster block of the 2006 engine's environments (their names from
    // trackmania-internals data/blocks: ESWC Stadium, Sunrise Bay/Coast/Island, Original Alpine/Rally/Speed) is
    // what the rest of its name is: never a kind of its own next to its road.
    static const char* const kStadium[] = {"StadiumCheckpointRingHRoad", "StadiumCheckpointRingV", "StadiumGrassCheckpoint", "StadiumPlatformCheckpoint",
                                           "StadiumPlatformTurboUp", "StadiumRoadDirtCheckpoint", "StadiumRoadDirtHighCheckpoint", "StadiumRoadMainCheckpoint",
                                           "StadiumRoadMainFinishLine", "StadiumRoadMainStartFinishLine", "StadiumRoadMainStartLine", "StadiumRoadMainTurbo",
                                           "StadiumPlatformLoopStart", "StadiumSculptArchRingStart"};
    for (const char* n : kStadium) CHECK(kindOf(n) == kindOf(withoutWaypoint(n)));
    static const char* const kLegacy[] = {
        // Sunrise: Bay
        "BayBridgeCheckpoint", "BayBridgeFinish", "BayBridgeStartLine", "BayBridgeTurbo", "BayBridgeTurbo2", "BayParvisCheckpoint", "BayPlatformCheckpointBase",
        "BayPlatformCheckpointDown", "BayPlatformTurbo2Up", "BayRoadCheckpoint", "BayRoadFinish", "BayRoadStartLine", "BayRoadSupportTurbo", "BayTunnelCheckpoint",
        "BayTunnelTurbo2",
        // Coast
        "CoastCircuitBorderTurbo2Left", "CoastCircuitCheckpoint", "CoastCircuitFinishLine", "CoastCircuitHighCheckpoint", "CoastCircuitRoadStartLine",
        "CoastCircuitStartFinishLine", "CoastRoadCheckpoint", "CoastRoadCheckpointSupport", "CoastRoadFinish", "CoastRoadStartLine", "CoastRoadTurboSupport",
        "CoastRoadWaterCheckpoint", "CoastRoadWaterFinish", "CoastRoadWaterStartLine", "CoastRoadWaterTurbo", "CoastTunnelCheckpoint",
        // Island
        "IslandHighWayCheckpoint", "IslandHighWayFinish", "IslandHighWayStartLine", "IslandHighWayTurbo2", "IslandPlatformCheckpoint",
        "IslandPlatformCheckpointSlopeLeft", "IslandPlatformFinishLine", "IslandPlatformStartLine", "IslandPlatformSlope2Turbo2Down", "IslandSeaWayCheckpoint",
        "IslandSeaWayTurbo", "IslandTunnelCheckpoint", "IslandTunnelCircularCheckpoint", "IslandTunnelCircularTurbo",
        // Original: Alpine
        "AlpineIceCheckpoint", "AlpineMetalTubeCheckpoint", "AlpineRoadPlateformTurbo", "AlpineRoadWoodCheckPoint", "AlpineRoadWoodFinish",
        "AlpineRoadWoodStartLine", "AlpineRoadWoodTiltLeftCheckpointGround", "AlpineRoadWoodTurboRampCenter", "AlpineSnowCheckpoint", "AlpineTunnelCheckPoint",
        "AlpineTunnelTurbo",
        // Rally
        "RallyCastleCheckpointPillar", "RallyCastleDrawBridgeSpeedUp", "RallyCastleFinishPillar", "RallyCastleStartPillar", "RallyCastleTurbo",
        "RallyCheckPoint", "RallyFinish", "RallyGrassCheckPoint", "RallyHighCheckpoint", "RallyHighFinish", "RallyHighStartLine", "RallyHill1SpeedUp",
        "RallyMediumCheckpointSpeedUp", "RallyMediumStartLine", "RallyRoadMediumFinish", "RallyRoadSpeedUp", "RallyStartLine", "RallyTreeGround1SpeedUp",
        "RallyTunnelCheckpoint", "RallyTunnelTurbo",
        // Speed
        "SpeedClassicCheckpoint", "SpeedClassicFinish", "SpeedClassicStartLine", "SpeedClassicTurbo", "SpeedGarageCheckpoint", "SpeedGarageTurboSlopeUp",
        "SpeedSandCheckpoint", "SpeedTunnelRoadCheckpoint", "SpeedTunnelTurbo"};
    for (const char* n : kLegacy) {
        CHECK(legacyKindOf(n) == legacyKindOf(withoutWaypoint(n)));
        if (legacyKindOf(n) != legacyKindOf(withoutWaypoint(n))) printf("  %s\n", n);
    }
    // ... and next to its road: a family's checkpoint, start and finish are the kind of its plain road.
    CHECK(legacyKindOf("RallyCheckPoint") == legacyKindOf("RallyGT1"));
    CHECK(legacyKindOf("RallyStartLine") == legacyKindOf("RallyFlat"));
    CHECK(legacyKindOf("SpeedClassicCheckpoint") == legacyKindOf("SpeedClassicGtCurve"));
    CHECK(legacyKindOf("AlpineSnowCheckpoint") == legacyKindOf("AlpineSnowRoad"));
    CHECK(legacyKindOf("AlpineIceCheckpoint") == legacyKindOf("AlpineIceRoad"));
    CHECK(legacyKindOf("CoastRoadWaterCheckpoint") == legacyKindOf("CoastRoadWater"));
    CHECK(legacyKindOf("IslandSeaWayCheckpoint") == legacyKindOf("IslandSeaWay"));
    CHECK(legacyKindOf("BayRoadCheckpoint") == legacyKindOf("BayRoad"));
    // The two kinds: the terrain is ground, the roads track; nothing else.
    CHECK(legacyKindOf("IslandGrass") == kGround);
    CHECK(legacyKindOf("TundraHills") == kGround);
    CHECK(legacyKindOf("SnowToIce") == kGround);
    CHECK(legacyKindOf("DesertToRock") == kGround);
    CHECK(legacyKindOf("Lake") == kGround);
    CHECK(legacyKindOf("IslandHighWay") == kTrack);
    CHECK(legacyKindOf("AlpineRoadWood") == kTrack);
    CHECK(legacyKindOf("SpeedRoad") == kTrack);
    CHECK(legacyKindOf("") == kTrack);

    // Names from the info's file name (the 2006 engine's census: "ConstructionBlockInfoRoad\StadiumRoadMain.TMEDRoad.Gbx").
    CHECK(blockName(L"StadiumRoadMain.TMEDRoad.Gbx") == "StadiumRoadMain");
    CHECK(blockName(L"ConstructionBlockInfoClassic\\StadiumRoadMainStart.TMEDClassic.Gbx") == "StadiumRoadMainStart");
    CHECK(blockName(L"Ice.TMEDFlat.Gbx") == "Ice");
    CHECK(blockName(L"") == "");
    CHECK(blockName(nullptr) == "");
    // The directory never counts: every road info sits in "ConstructionBlockInfoRoad" (it would make all of them "Road").
    CHECK(kindOf(blockName(L"ConstructionBlockInfoRoad\\StadiumGrass.TMEDRoad.Gbx")) == kGround);

    // The older games: on screen only in a replay, never while a car is driven (TMX: no minimap in the race).
    for (int editor = 0; editor < 2; editor++) {
        for (int watched = 0; watched < 2; watched++) {
            CHECK(!legacyShown(editor != 0, watched != 0, true));
            CHECK(legacyShown(editor != 0, watched != 0, false) == (editor || watched));
        }
    }

    if (g_failed) {
        printf("%d check(s) failed\n", g_failed);
        return 1;
    }
    printf("minimaptest: all passed\n");
    return 0;
}
