// The clips without OpenTMF's recorder: tools/clipstest.cpp's cases for the runs, the last runs, the checkpoints and the
// names, then whole races (events and times as OpenTMF gives them) against a made-up recorder.
//   tmvs_clips_test <empty folder>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "clips.h"
#include "opentmf_plugin.h"
#include "plugin_log.h"
#include "race.h"
#include "tmvs_model.h"

using namespace tmvs;
using namespace tmvs::clips;

namespace {

int g_failed = 0;
void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) g_failed++;
}
bool near(double a, double b, double by = 1e-6) { return std::fabs(a - b) < by; }

void tracker() {
    RunTracker t;
    RaceSample s;
    s.valid = true;
    s.race = 1;
    check(t.update(100.0, s).kind == RunEvent::None, "countdown: no event");
    s.started = true;
    s.time = 16;
    RunEvent e = t.update(101.016, s);
    check(e.kind == RunEvent::Start && !e.restart && near(e.runStart, 101.0), "start seen, run start = now - time");
    s.time = 1000;
    e = t.update(102.010, s);
    check(e.kind == RunEvent::None && near(t.runStart(), 101.0), "the earliest start estimate is kept");
    s.time = 5000;
    check(t.update(106.0, s).kind == RunEvent::None, "respawn: the same run");
    s.started = false;
    s.time = 0;
    t.update(107.0, s);
    s.started = true;
    e = t.update(108.5, s);
    check(e.kind == RunEvent::Start && e.restart && near(e.runStart, 108.5), "restart: a new run, flagged as restart");
    s.time = 42370;
    s.finished = true;
    e = t.update(150.9, s);
    check(e.kind == RunEvent::Finish && e.raceTime == 42370 && near(e.runStart, 108.5) && near(e.finishAt, 150.9), "finish: final time and times");
    check(t.update(151.0, s).kind == RunEvent::None, "finish reported once");
    RunTracker p;
    RaceSample q = s;
    q.finished = false;
    q.time = 1000;
    p.update(10.0, q);
    p.update(20.0, q); // paused for 10 s
    q.time = 2000;
    p.update(21.0, q);
    check(near(p.runStart(), 9.0), "pause: run start unchanged");
    const RaceSample none;
    p.update(22.0, none);
    p.update(22.01, none);
    q.race = 2;
    q.time = 10;
    e = p.update(30.0, q);
    check(e.kind == RunEvent::Start && !e.restart, "new map: a new run, not a restart");
    RunTracker f;
    check(f.update(1.0, s).kind == RunEvent::None, "a run first seen finished gives no event");
    RunTracker g;
    RaceSample r = s;
    r.finished = false;
    r.time = 20;
    g.update(50.02, r);
    r.time = 30000;
    g.update(80.0, r);
    g.update(80.016, none);
    r.finished = true;
    r.time = 30020;
    e = g.update(80.033, r);
    check(e.kind == RunEvent::Finish && e.raceTime == 30020 && near(e.runStart, 50.0), "one invalid read doesn't lose the finish");
    RunTracker h;
    r.finished = false;
    r.time = 20;
    h.update(50.02, r);
    h.update(60.0, none);
    h.update(60.016, none);
    r.finished = true;
    r.time = 10000;
    check(h.update(60.033, r).kind == RunEvent::None, "two invalid reads end the run");
}

void logic() {
    RunLog log;
    for (int i = 0; i < 7; i++) {
        RunMarker m;
        m.raceTime = i;
        log.add(m);
    }
    check(log.runs().size() == 5 && log.runs().front().raceTime == 2 && log.last()->raceTime == 6 && !log.find(1) && log.find(7), "the last five runs");
    check(spanInBuffer(10, 20, 5) == InBuffer::Whole && spanInBuffer(10, 20, 10.2) == InBuffer::Whole && spanInBuffer(10, 20, 11) == InBuffer::Part &&
              spanInBuffer(10, 20, 20) == InBuffer::Gone && spanInBuffer(10, 20, -1) == InBuffer::Gone,
          "what the buffer still has");
    CheckpointTracker c;
    SectorClip s;
    check(!c.update(1, 0, false, -1, s) && c.update(1, 1, false, 5000, s) && s.index == 1 && s.fromMs == -1 && s.toMs == 5000, "checkpoint 1: from the start");
    check(!c.update(1, 1, false, 5000, s) && c.update(1, 2, false, 9000, s) && s.index == 2 && s.fromMs == 5000 && s.toMs == 9000, "checkpoint 2: from the first");
    check(!c.update(1, 3, true, 12000, s), "the finish: no sector");
    check(!c.update(1, 0, false, -1, s) && c.update(1, 1, false, 4000, s) && s.fromMs == -1, "restarted: from the start again");
    check(!c.update(2, 1, false, 4000, s), "another race: starts over");
    check(formatTime(42370) == "0:42.37" && formatTime(3723450) == "1:02:03.45", "times");
    check(stripCodes("$o$fffA$0f0-01$z") == "A-01" && stripCodes("$l[http://x]Link$l") == "Link" && stripCodes("Cost $$5") == "Cost $5", "formatting codes out");
    check(fileSafe("a/b:c*?") == "a_b_c__" && fileSafe("") == "Clip" && fileSafe(std::string(80, 'x')).size() == 60, "file name characters");
    check(clipName("A01-Race", "2026-12-22_10-11-12", "0:42.37") == "A01-Race_2026-12-22_10-11-12_0-42.37", "a run's clip");
    check(clipName("", "2026-12-22_10-11-12", "") == "Clip_2026-12-22_10-11-12", "no map: Clip");
}

// ---- the made-up recorder and race
struct Saved {
    double from, to;
    std::string name;
    int id;
};
std::vector<Saved> g_saves;
State g_rec;
Support g_support = Support::Works;
bool g_refuse = false;
Support recState(State& out) {
    out = g_rec;
    return g_support;
}
bool recSave(double from, double to, const std::string& name, int id) {
    if (g_refuse) return false;
    g_saves.push_back({from, to, name, id});
    return true;
}

OtmfMapInfo g_map = {};
OtmfCarState g_car = {};
std::vector<int32_t> g_times;
int32_t gameState() { return OTMF_STATE_SOLO_RACE; }
const OtmfMapInfo* currentMap(OtmfPluginHandle) { return &g_map; }
OtmfResult carState(OtmfPluginHandle, int32_t, OtmfCarState* out) {
    const uint32_t size = out->size;
    *out = g_car;
    out->size = size;
    return OTMF_OK;
}
int32_t checkpointTimes(OtmfPluginHandle, int32_t, int32_t* out, int32_t capacity) {
    for (int32_t i = 0; i < capacity && i < static_cast<int32_t>(g_times.size()); i++) out[i] = g_times[static_cast<size_t>(i)];
    return static_cast<int32_t>(g_times.size());
}

struct MapStore : Store {
    std::map<std::string, std::string> values;
    std::string folder;
    bool get(const char* key, std::string& out) override {
        const auto it = values.find(key);
        if (it == values.end()) return false;
        out = it->second;
        return true;
    }
    void set(const char* key, const std::string& value) override { values[key] = value; }
    std::string dataFolder() override { return folder; }
};

double g_clock = 1000.0;
void frame(double step = 1.0 / 64.0) {
    g_clock += step;
    setTestClock(g_clock);
    g_rec.now = g_clock;
    update();
}
void event(uint32_t type, int32_t ms = -1) {
    race::onEvent(type, ms);
    if (type == OTMF_EVENT_CHECKPOINT) onCheckpoint(ms);
}
void countdown() {
    g_times.clear();
    g_car.race_time_ms = -1500;
    g_car.flags = OTMF_CAR_VALID;
    for (int i = 0; i < 10; i++) frame();
    event(OTMF_EVENT_RACE_START);
}
void driveTo(int ms) {
    while (g_car.race_time_ms < ms) {
        const int step = std::min(15, ms - static_cast<int>(g_car.race_time_ms));
        g_car.race_time_ms += step;
        frame(step / 1000.0);
    }
}
// A checkpoint: its time in the list, its event with the next frame.
void checkpoint(int ms) {
    driveTo(ms);
    g_times.push_back(ms);
    event(OTMF_EVENT_CHECKPOINT, ms);
    frame();
    g_car.race_time_ms += 15;
}
// The finish: its time in the list at once, its event 30 frames later.
void finish(int ms) {
    driveTo(ms);
    g_times.push_back(ms);
    for (int i = 0; i < 30; i++) {
        g_car.race_time_ms += 15;
        frame();
    }
    event(OTMF_EVENT_FINISH, ms);
    frame();
}

void races(const std::string& folder) {
    OtmfHostApi host = {};
    host.size = sizeof(host);
    host.get_game_state = &gameState;
    host.current_map = &currentMap;
    host.get_car_state = &carState;
    host.get_checkpoint_times = &checkpointTimes;
    g_map.size = sizeof(g_map);
    g_map.uid = "UID1";
    g_map.name = "A01: Race";
    g_map.author_time = 30000;
    MapStore store;
    store.folder = folder;
    Config config;
    config.load(store);
    race::attach(&host, nullptr);
    Bridge bridge;
    bridge.state = &recState;
    bridge.save = &recSave;
    g_rec.status = State::Running;
    g_rec.oldest = 900.0;
    setTestClock(g_clock);
    boot(config, bridge);
    check(support() == Support::Works, "the recorder is there");

    // off: nothing is saved, a key says so
    countdown();
    driveTo(2000);
    run(Action::SaveLast);
    check(g_saves.empty() && toast().text == "Instant replay is off", "off: " + toast().text);
    config.setValue("Clips.Enabled", 1.0f);

    // a run with two checkpoints, checkpoint clips off
    countdown();
    frame();
    const double start = g_clock; // the race clock is at 0 one frame on
    g_car.race_time_ms = 0;
    driveTo(100);
    checkpoint(5000);
    run(Action::SaveRunSoFar);
    check(g_saves.size() == 1 && near(g_saves[0].from, start - 3.0, 0.05) && near(g_saves[0].to, g_clock), "run so far: from 3 s before the start to now");
    check(running(), "a run is on");
    onSaved(g_saves[0].id, true, "", 8.0f);
    check(toast().ok && toast().text.rfind("Clip saved (run so far 0:0", 0) == 0, toast().text);
    onSaved(g_saves[0].id, true, "", 8.0f);
    g_saves.clear();
    finish(20000);
    check(g_saves.size() == 1, "the finish: one clip");
    if (g_saves.size() == 1) {
        const double from = g_saves[0].from, to = g_saves[0].to;
        check(near(from, start - 3.0, 0.05), "from 3 s before the start");
        check(to < g_clock + 3.0 - 0.4 && near(to - from, 26.0, 0.1), "to 3 s after the crossing, not after its late event (" + std::to_string(to - from) + " s)");
        check(g_saves[0].name.rfind("A01_ Race_", 0) == 0 && g_saves[0].name.find("_0-20.00") != std::string::npos, g_saves[0].name);
        onSaved(g_saves[0].id, true, "", 26.0f);
        check(toast().text == "Clip saved 0:20.00", toast().text);
    }
    check(runs().runs().size() == 1 && runs().runs()[0].pb && runs().runs()[0].saved && !running(), "in the list: PB, saved");
    run(Action::SaveLastRun);
    check(toast().text == "Run already saved", toast().text);

    // slower: not saved by itself, but by the key after a restart
    g_saves.clear();
    countdown();
    g_car.race_time_ms = 0;
    finish(21000);
    check(g_saves.empty() && !runs().runs().back().pb, "slower: no clip");
    countdown();
    g_car.race_time_ms = 0;
    driveTo(3000);
    run(Action::SaveLastRun);
    check(g_saves.size() == 1 && g_saves[0].name.find("_0-21.00") != std::string::npos, "last run: also in the next one");
    // refused
    g_refuse = true;
    run(Action::SaveLast);
    check(!toast().ok && toast().text == "Clip not saved", toast().text);
    g_refuse = false;
    // out of the buffer
    config.setValue("Clips.SaveOnFinish", 0.0f);
    finish(19000);
    check(runs().runs().back().pb && !runs().runs().back().saved, "Save best runs off: a PB is listed, not saved");
    g_rec.oldest = g_clock + 100.0;
    frame();
    run(Action::SaveLastRun);
    check(toast().text == "Run no longer in the buffer", toast().text);
    g_rec.oldest = 900.0;

    // checkpoint clips: each sector once, none for the finish
    config.setValue("Clips.CheckpointClips", 1.0f);
    g_saves.clear();
    countdown();
    frame();
    const double second = g_clock;
    g_car.race_time_ms = 0;
    checkpoint(4000);
    checkpoint(9000);
    finish(15000);
    for (int i = 0; i < 40; i++) frame();
    check(g_saves.size() == 2, "two sectors, none to the finish (" + std::to_string(g_saves.size()) + ")");
    if (g_saves.size() == 2) {
        check(near(g_saves[0].from, second - 3.0, 0.05) && near(g_saves[0].to, second + 5.0, 0.05), "the first: 3 s before the start to 1 s after it");
        check(near(g_saves[1].from, second + 4.0, 0.05) && near(g_saves[1].to, second + 10.0, 0.05), "the second: from the first");
        check(g_saves[1].name.find("_CP2_0-09.00") != std::string::npos, g_saves[1].name);
    }
    config.setValue("Clips.CheckpointClips", 0.0f);

    // not recording
    g_rec.status = State::Failed;
    g_rec.message = "no encoder";
    frame();
    check(statusText() == "Can't record: no encoder", statusText());
    run(Action::SaveLast);
    check(toast().text == "Not recording", toast().text);
    g_rec.status = State::Paused;
    frame();
    g_saves.clear();
    run(Action::SaveLast);
    check(g_saves.size() == 1 && near(g_saves[0].to - g_saves[0].from, 30.0), "paused: the last 30 s can still be saved");
    shutdown();

    // the best times stay over a restart
    config.setValue("Clips.SaveOnFinish", 1.0f);
    g_rec.status = State::Running;
    boot(config, bridge);
    g_saves.clear();
    countdown();
    g_car.race_time_ms = 0;
    finish(16000);
    check(g_saves.empty() && !runs().runs().back().pb, "after a restart: 16 s is no best (15 s was)");
    countdown();
    g_car.race_time_ms = 0;
    finish(14000);
    check(g_saves.size() == 1, "14 s is");

    // a system without the recorder, and an OpenTMF without it
    g_support = Support::NotHere;
    frame();
    g_saves.clear();
    run(Action::SaveLast);
    check(support() == Support::NotHere && g_saves.empty(), "not on this system: no save");
    boot(config, Bridge());
    frame();
    run(Action::SaveLast);
    check(support() == Support::Missing && g_saves.empty(), "an OpenTMF without clips: nothing is called");
    shutdown();
    race::attach(nullptr, nullptr);
}

} // namespace

int main(int argc, char** argv) {
    const std::string folder = argc > 1 ? argv[1] : "clips_test_data";
    std::error_code ec;
    std::filesystem::remove_all(folder, ec);
    std::filesystem::create_directories(folder, ec);
    tracker();
    logic();
    races(folder);
    std::printf("%s\n", g_failed ? "FAILED" : "passed");
    return g_failed ? 1 : 0;
}
