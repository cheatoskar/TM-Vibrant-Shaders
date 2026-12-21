// The GPU cost of each effect (src/menu.cpp:85 kCostGroups, :114 groupTime, :147 drawPerformance), from OpenTMF's
// gpu_times: the host's TMVS passes ("tmvs/GI") have TMVS' names, the pack's own passes ("pack/tmvs-look/bloom-up-1")
// ours from plugin.json.
#pragma once

#include <cstdint>

namespace cost {

constexpr int kGroups = 20;
extern const char* const kLabels[kGroups];

struct Times {
    float total = 0.0f;           // ms a frame, everything the effects cost; 0: measuring has just begun
    float group[kGroups] = {};
};

// The group a pass counts to; -1: to the total only; -2: not an effect's (the game's own scene).
int groupOfPass(const char* hostName);
void add(Times& times, const char* hostName, float ms);

// The group a setting's cost is measured in (menu.cpp costGroupOf), -1: none of its own.
int groupOfSetting(const char* key);

} // namespace cost
