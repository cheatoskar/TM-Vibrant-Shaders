#include "race.h"

#include <algorithm>

#include "misc_internal.h"

namespace tmvs {
namespace race {
namespace {

constexpr int kMax = 128; // entries at most (engine.h RaceTimes::kMax)

const OtmfHostApi* g_o = nullptr;
OtmfPluginHandle g_p = nullptr;
unsigned g_map = 1;
int g_respawns = 0;
// OpenTMF lists the finish among the checkpoint times at once and says that it was the finish with the event, up to 30
// frames later.
int g_finishTime = -1;
size_t g_count = 0;

} // namespace

void attach(const OtmfHostApi* host, OtmfPluginHandle plugin) {
    g_o = host;
    g_p = plugin;
    g_map++;
    g_finishTime = -1;
    g_count = 0;
}

void onEvent(uint32_t type, int32_t timeMs) {
    switch (type) {
        case OTMF_EVENT_MAP_LOADED:
            g_map++;
            g_finishTime = -1;
            break;
        case OTMF_EVENT_RACE_START: g_finishTime = -1; break;
        case OTMF_EVENT_RESPAWN: g_respawns++; break;
        case OTMF_EVENT_FINISH: g_finishTime = timeMs; break;
        default: break;
    }
}

bool raceTimes(Times& out) {
    out = Times();
    if (!g_o || !g_o->get_car_state || !g_o->get_checkpoint_times) return false;
    if (g_o->get_game_state && g_o->get_game_state() == OTMF_STATE_REPLAY) return false;
    OtmfCarState car = {};
    car.size = sizeof(car);
    if (g_o->get_car_state(g_p, 0, &car) != OTMF_OK || !(car.flags & OTMF_CAR_VALID) || (car.flags & OTMF_CAR_REPLAY)) return false;
    int32_t times[kMax] = {};
    const int32_t n = g_o->get_checkpoint_times(g_p, 0, times, kMax);
    if (n < 0 || n > kMax) return false;
    const size_t count = static_cast<size_t>(n);
    if (count < g_count || !count) g_finishTime = -1; // restarted
    g_count = count;
    out.times.assign(times, times + count);
    out.passed = n;
    out.finished = g_finishTime >= 0;
    out.time = out.finished ? g_finishTime : std::max(static_cast<int>(car.race_time_ms), count ? out.times.back() : 0);
    out.started = out.time > 0 || out.finished;
    out.speed = car.speed_kmh >= 0.0f ? car.speed_kmh / 3.6f : -1.0f;
    out.race = g_map;
    return out.time <= 24 * 3600 * 1000;
}

bool ghostTimes(std::vector<int>& checkpoints, int& raceTime) {
    checkpoints.clear();
    raceTime = -1;
    if (!g_o || !g_o->ghost_count || !g_o->get_ghost || !g_o->get_ghost_checkpoints) return false;
    const int32_t n = g_o->ghost_count(g_p);
    if (n > 64) return false;
    int32_t best = -1;
    for (int32_t i = 0; i < n; i++) {
        OtmfGhostInfo g = {};
        g.size = sizeof(g);
        if (g_o->get_ghost(g_p, i, &g) != OTMF_OK || g.finish_ms <= 0 || g.finish_ms > 24 * 3600 * 1000) continue;
        if (best >= 0 && g.finish_ms >= best) continue;
        int32_t times[kMax] = {};
        const int32_t cps = g_o->get_ghost_checkpoints(g_p, i, times, kMax);
        if (cps <= 0 || cps > kMax) continue;
        best = g.finish_ms;
        checkpoints.assign(times, times + cps);
    }
    raceTime = best;
    return best >= 0;
}

int respawns() { return g_respawns; }

unsigned currentMap() { return g_o && g_o->current_map && g_o->current_map(g_p) ? g_map : 0; }

std::string currentMapUid() {
    const OtmfMapInfo* map = g_o && g_o->current_map ? g_o->current_map(g_p) : nullptr;
    return map && map->uid ? map->uid : "";
}

std::string currentMapName() {
    const OtmfMapInfo* map = g_o && g_o->current_map ? g_o->current_map(g_p) : nullptr;
    return map && map->name ? map->name : "";
}

int currentMapAuthorTime() {
    const OtmfMapInfo* map = g_o && g_o->current_map ? g_o->current_map(g_p) : nullptr;
    return map && map->author_time > 0 ? map->author_time : -1;
}

bool shaded() {
    const int32_t s = g_o && g_o->get_game_state ? g_o->get_game_state() : OTMF_STATE_UNKNOWN;
    return s == OTMF_STATE_SOLO_RACE || s == OTMF_STATE_END_RACE || s == OTMF_STATE_NET_RACE || s == OTMF_STATE_EDITOR || s == OTMF_STATE_REPLAY;
}

std::vector<std::string> replayFolders() {
    std::vector<std::string> out;
    const OtmfGameInfo* game = g_o && g_o->game_info ? g_o->game_info() : nullptr;
    if (game && game->user_folder && *game->user_folder) out.push_back(std::string(game->user_folder) + "/Tracks/Replays");
    // OpenTMF's own replays and autosaves: <data>/replays, next to <data>/plugins.
    if (game && OTMF_HAS(OtmfGameInfo, game, plugins_folder) && game->plugins_folder && *game->plugins_folder) {
        out.push_back(std::string(game->plugins_folder) + "/../replays");
    }
    out.push_back(misc::dataFolder("Replays")); // splits.cpp:170: TMVS' own folder
    return out;
}

} // namespace race
} // namespace tmvs
