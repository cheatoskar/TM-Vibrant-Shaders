// The race for the split times, from OpenTMF's events and state calls, in the shape of TMVS' engine::RaceTimes
// (src/engine.h:452). Read only: times, the car's speed, the ghosts' times. No positions (the API has none).
#pragma once

#include <string>
#include <vector>

#include "opentmf_plugin.h"

namespace tmvs {
namespace race {

void attach(const OtmfHostApi* host, OtmfPluginHandle plugin); // nullptr: the plugin ends
void onEvent(uint32_t type, int32_t timeMs);                   // OTMF_EVENT_*

struct Times {
    int time = 0;          // race time now (ms): 0 before the start, the final time once finished
    bool started = false;  // the clock runs or ran
    bool finished = false;
    int passed = 0;        // checkpoints passed in this run, the finish included
    std::vector<int> times; // race time at each of them (ms)
    float speed = -1.0f;   // the car's speed now (m/s), -1 unknown
    unsigned race = 0;     // identifies the race (a new one: a new map)
};
bool raceTimes(Times& out); // false: no race driven now (menus, a replay)
// The fastest ghost in the race: its race time and the race time at each of its checkpoints, the finish last.
bool ghostTimes(std::vector<int>& checkpoints, int& raceTime);
int respawns(); // counted since the plugin started

unsigned currentMap(); // a new number for each map loaded, 0: none
std::string currentMapUid();
std::string currentMapName(); // without its colour codes, "": none
int currentMapAuthorTime();   // ms, -1: none
bool shaded(); // a map is drawn (race, replay, editor), not the menus or a load
std::vector<std::string> replayFolders(); // your replays: TrackMania's folder and OpenTMF's own

} // namespace race
} // namespace tmvs
